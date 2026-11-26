#include "standard_http3.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_HTTP3
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <deque>
#include <limits>
#include <map>
#include <string_view>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#endif

#include <openssl/err.h>
#include <openssl/quic.h>
#include <openssl/ssl.h>
#include <nghttp3/nghttp3.h>
#endif

namespace
{
	[[maybe_unused, noreturn]] void unavailable()
	{
		throw std::runtime_error("HTTP/3 server support is disabled");
	}

#ifdef XLANG_ENABLE_HTTP3
	constexpr std::size_t max_body = 1024 * 1024;
	constexpr std::size_t max_headers = 64 * 1024;
	constexpr std::size_t max_fields = 256;
	constexpr std::size_t max_streams = 32;
	constexpr std::size_t max_connections = 32;
	constexpr std::size_t io_chunk = 16 * 1024;
	constexpr unsigned char alpn[] = {2, 'h', '3'};

	using ssl_handle = std::unique_ptr<SSL, decltype(&SSL_free)>;

	void check(nghttp3_ssize result)
	{
		if (result < 0)
			throw std::runtime_error(std::string("HTTP/3 session error: ") + nghttp3_strerror(static_cast<int>(result)));
	}

	[[noreturn]] void ssl_error(std::string operation)
	{
		std::array<char, 256> error{};
		if (const auto code = ERR_get_error())
		{
			ERR_error_string_n(code, error.data(), error.size());
			operation += ": ";
			operation += error.data();
		}
		throw std::runtime_error(operation);
	}

	std::int32_t next_handle(std::uint32_t &counter)
	{
		if (counter > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
			throw std::runtime_error("HTTP/3 handle limit reached");
		return static_cast<std::int32_t>(counter++);
	}

	int select_alpn(SSL *, const unsigned char **selected, unsigned char *size,
		const unsigned char *offered, unsigned int length, void *)
	{
		unsigned char *chosen = nullptr;
		if (SSL_select_next_proto(&chosen, size, alpn, sizeof(alpn), offered, length) != OPENSSL_NPN_NEGOTIATED)
			return SSL_TLSEXT_ERR_ALERT_FATAL;
		*selected = chosen;
		return SSL_TLSEXT_ERR_OK;
	}

	struct udp_socket
	{
		int fd = -1;
		~udp_socket() { if (fd != -1) BIO_closesocket(fd); }

		int bind(const std::string &address, std::int32_t port)
		{
			if (port < 0 || port > 65535 || address.find('\0') != std::string::npos)
				throw std::runtime_error("invalid HTTP/3 listen address or port");
			const auto service = std::to_string(port);
			BIO_ADDRINFO *raw = nullptr;
			if (BIO_lookup_ex(address.empty() ? nullptr : address.c_str(), service.c_str(),
				BIO_LOOKUP_SERVER, AF_UNSPEC, SOCK_DGRAM, IPPROTO_UDP, &raw) != 1)
				ssl_error("cannot resolve HTTP/3 listener");
			const std::unique_ptr<BIO_ADDRINFO, decltype(&BIO_ADDRINFO_free)> results(raw, BIO_ADDRINFO_free);
			for (const auto *entry = raw; entry; entry = BIO_ADDRINFO_next(entry))
			{
				fd = BIO_socket(BIO_ADDRINFO_family(entry), SOCK_DGRAM, IPPROTO_UDP, 0);
				if (fd == -1)
					continue;
				if (BIO_socket_nbio(fd, 1) && BIO_bind(fd, BIO_ADDRINFO_address(entry), 0))
				{
					const std::unique_ptr<BIO_ADDR, decltype(&BIO_ADDR_free)> local(BIO_ADDR_new(), BIO_ADDR_free);
					BIO_sock_info_u info{};
					info.addr = local.get();
					if (!local || !BIO_sock_info(fd, BIO_SOCK_INFO_ADDRESS, &info))
						ssl_error("cannot inspect HTTP/3 listener");
					return ntohs(BIO_ADDR_rawport(local.get()));
				}
				BIO_closesocket(std::exchange(fd, -1));
			}
			ssl_error("cannot bind HTTP/3 listener");
		}
	};

	struct stream
	{
		ssl_handle ssl{nullptr, SSL_free};
		std::vector<std::string> headers;
		std::string method;
		std::vector<std::byte> body;
		std::vector<std::byte> response;
		std::size_t header_bytes = 0;
		std::uint64_t reset_code = 0;
		bool read_done = false;
		bool write_done = false;
		bool delivered = false;
		bool responding = false;
		bool blocked = false;
	};

	class connection
	{
	public:
		explicit connection(ssl_handle ssl) : _ssl(std::move(ssl))
		{
			if (!SSL_set_default_stream_mode(_ssl.get(), SSL_DEFAULT_STREAM_MODE_NONE) ||
				!SSL_set_blocking_mode(_ssl.get(), 0))
				ssl_error("cannot configure HTTP/3 connection");
		}

		bool start()
		{
			ERR_clear_error();
			const auto result = SSL_accept(_ssl.get());
			if (result != 1)
			{
				const auto error = SSL_get_error(_ssl.get(), result);
				if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
					return false;
				ssl_error("HTTP/3 TLS handshake failed");
			}
			nghttp3_callbacks callbacks{};
			callbacks.recv_header = receive_header;
			callbacks.recv_data = receive_data;
			callbacks.end_stream = end_request;
			callbacks.reset_stream = request_reset;
			callbacks.stop_sending = request_reset;
			nghttp3_settings settings{};
			nghttp3_settings_default(&settings);
			settings.max_field_section_size = max_headers;
			nghttp3_conn *raw = nullptr;
			check(nghttp3_conn_server_new(&raw, &callbacks, &settings, nullptr, this));
			_http.reset(raw);
			nghttp3_conn_set_max_concurrent_streams(raw, max_streams);
			const auto control = open_stream();
			const auto encoder = open_stream();
			const auto decoder = open_stream();
			check(nghttp3_conn_bind_control_stream(raw, control));
			check(nghttp3_conn_bind_qpack_streams(raw, encoder, decoder));
			return true;
		}

		void shutdown(std::uint64_t code)
		{
			const SSL_SHUTDOWN_EX_ARGS args{code, nullptr};
			SSL_shutdown_ex(_ssl.get(), SSL_SHUTDOWN_FLAG_NO_BLOCK, &args, sizeof(args));
		}

		bool poll()
		{
			SSL_CONN_CLOSE_INFO closed{};
			if (SSL_get_conn_close_info(_ssl.get(), &closed, sizeof(closed)) == 1)
				return false;
			if (!_http && !start())
				return true;
			for (std::size_t i = 0; i < max_streams; ++i)
			{
				ssl_handle incoming(SSL_accept_stream(_ssl.get(), SSL_ACCEPT_STREAM_NO_BLOCK), SSL_free);
				if (!incoming)
					break;
				const auto id = static_cast<std::int64_t>(SSL_get_stream_id(incoming.get()));
				if (_streams.size() >= max_streams)
				{
					reset(incoming.get(), NGHTTP3_H3_EXCESSIVE_LOAD);
					continue;
				}
				_streams.try_emplace(id).first->second.ssl = std::move(incoming);
			}
			for (auto it = _streams.begin(); it != _streams.end();)
			{
				const auto id = it->first;
				auto &entry = it++->second;
				if (entry.blocked)
				{
					check(nghttp3_conn_unblock_stream(_http.get(), id));
					entry.blocked = false;
				}
				if (!entry.reset_code && !entry.read_done && (id & 3) != 3)
					read(id, entry);
				if (entry.reset_code)
					drop(id, entry.reset_code);
			}
			for (std::size_t i = 0; i < max_streams * 2 && write(); ++i) {}
			return true;
		}

		bool ready() const { return _http != nullptr; }

		std::int64_t take_request()
		{
			if (_ready.empty())
				return -1;
			const auto id = _ready.front();
			_ready.pop_front();
			_streams.at(id).delivered = true;
			return id;
		}

		stream &request(std::int64_t id)
		{
			const auto found = _streams.find(id);
			if (found == _streams.end() || !found->second.delivered)
				throw std::runtime_error("HTTP/3 request stream is closed or invalid");
			return found->second;
		}

		void respond(std::int64_t id, std::int32_t status, std::vector<std::string> headers, std::vector<std::byte> body)
		{
			auto &entry = request(id);
			if (entry.responding)
				throw std::runtime_error("HTTP/3 response was already submitted");
			if (status < 200 || status > 599 || (entry.method == "CONNECT" && status < 300))
				throw std::runtime_error("invalid HTTP/3 response status");
			if (body.size() > max_body || (!body.empty() && (entry.method == "HEAD" ||
				status == 204 || status == 205 || status == 304)))
				throw std::runtime_error("invalid HTTP/3 response body");
			if (headers.size() % 2 || headers.size() > max_fields * 2)
				throw std::runtime_error("invalid HTTP/3 response headers");
			std::string status_key = ":status";
			auto status_value = std::to_string(status);
			std::vector<nghttp3_nv> fields{field(status_key, status_value)};
			std::size_t bytes = 0;
			bool length_seen = false;
			for (std::size_t i = 0; i < headers.size(); i += 2)
			{
				auto &key = headers[i];
				auto &value = headers[i + 1];
				for (auto &ch : key)
					if (ch >= 'A' && ch <= 'Z')
						ch = static_cast<char>(ch + ('a' - 'A'));
				if (key.empty() || key.front() == ':' || key == "connection" || key == "upgrade" || key == "keep-alive" ||
					key == "proxy-connection" || key == "transfer-encoding" || key == "te" ||
					!nghttp3_check_header_name(reinterpret_cast<const std::uint8_t *>(key.data()), key.size()) ||
					!nghttp3_check_header_value(reinterpret_cast<const std::uint8_t *>(value.data()), value.size()))
					throw std::runtime_error("invalid HTTP/3 response header");
				if (key == "content-length")
				{
					std::uint64_t length = 0;
					const auto parsed = std::from_chars(value.data(), value.data() + value.size(), length);
					if (length_seen || status == 204 || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
						(entry.method != "HEAD" && status != 304 && length != body.size()))
						throw std::runtime_error("invalid HTTP/3 response content-length");
					length_seen = true;
				}
				bytes += key.size() + value.size() + 32;
				if (bytes > max_headers)
					throw std::runtime_error("HTTP/3 response headers exceed 64 KiB");
				fields.push_back(field(key, value));
			}
			const nghttp3_data_reader provider{response_data};
			check(nghttp3_conn_submit_response(_http.get(), id, fields.data(), fields.size(), body.empty() ? nullptr : &provider));
			entry.response = std::move(body);
			entry.responding = true;
		}

		bool response_pending(std::int64_t id)
		{
			auto &entry = request(id);
			if (!entry.write_done)
				return true;
			std::uint64_t in_flight = 0;
			if (!SSL_get_stream_write_buf_used(entry.ssl.get(), &in_flight))
				ssl_error("cannot inspect HTTP/3 stream write buffer");
			if (in_flight)
				return true;
			drop(id, NGHTTP3_H3_NO_ERROR);
			return false;
		}

		void cancel_response(std::int64_t id)
		{
			const auto found = _streams.find(id);
			if (found != _streams.end() && found->second.responding)
				drop(id, NGHTTP3_H3_REQUEST_CANCELLED);
		}

	private:
		std::int64_t open_stream()
		{
			ssl_handle ssl(SSL_new_stream(_ssl.get(), SSL_STREAM_FLAG_UNI | SSL_STREAM_FLAG_NO_BLOCK), SSL_free);
			if (!ssl)
				ssl_error("cannot open HTTP/3 control stream");
			const auto id = static_cast<std::int64_t>(SSL_get_stream_id(ssl.get()));
			_streams.try_emplace(id).first->second.ssl = std::move(ssl);
			return id;
		}

		static void reset(SSL *ssl, std::uint64_t code)
		{
			if (SSL_get_stream_write_state(ssl) != SSL_STREAM_STATE_WRONG_DIR)
			{
				const SSL_STREAM_RESET_ARGS args{code};
				SSL_stream_reset(ssl, &args, sizeof(args));
			}
		}

		void drop(std::int64_t id, std::uint64_t code)
		{
			if (code != NGHTTP3_H3_NO_ERROR)
				reset(_streams.at(id).ssl.get(), code);
			const auto result = nghttp3_conn_close_stream(_http.get(), id, code);
			if (result != NGHTTP3_ERR_STREAM_NOT_FOUND)
				check(result);
			std::erase(_ready, id);
			_streams.erase(id);
		}

		void read(std::int64_t id, stream &entry)
		{
			std::array<std::uint8_t, io_chunk> bytes;
			std::size_t count = 0;
			ERR_clear_error();
			const auto result = SSL_read_ex(entry.ssl.get(), bytes.data(), bytes.size(), &count);
			if (result != 1)
			{
				const auto error = SSL_get_error(entry.ssl.get(), result);
				if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
					return;
				if (error != SSL_ERROR_ZERO_RETURN)
				{
					if ((id & 3) != 0)
						ssl_error("HTTP/3 control stream read failed");
					entry.reset_code = NGHTTP3_H3_REQUEST_CANCELLED;
					return;
				}
				entry.read_done = true;
			}
			const auto now = std::chrono::steady_clock::now().time_since_epoch();
			const auto timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
			check(nghttp3_conn_read_stream2(_http.get(), id, bytes.data(), count, entry.read_done,
				static_cast<nghttp3_tstamp>(timestamp)));
		}

		bool write()
		{
			std::array<nghttp3_vec, 8> vectors{};
			std::int64_t id = -1;
			int fin = 0;
			const auto count = nghttp3_conn_writev_stream(_http.get(), &id, &fin, vectors.data(), vectors.size());
			check(count);
			if (id == -1)
				return false;
			auto &entry = _streams.at(id);
			std::size_t accepted = 0;
			bool complete = true;
			for (nghttp3_ssize i = 0; i < count; ++i)
			{
				const auto &vector = vectors[static_cast<std::size_t>(i)];
				if (vector.len == 0)
					continue;
				const auto size = std::min(vector.len, io_chunk);
				std::size_t written = 0;
				ERR_clear_error();
				const auto result = SSL_write_ex(entry.ssl.get(), vector.base, size, &written);
				if (result != 1)
				{
					const auto error = SSL_get_error(entry.ssl.get(), result);
					if (error != SSL_ERROR_WANT_WRITE && error != SSL_ERROR_WANT_READ)
					{
						if ((id & 3) != 0)
							ssl_error("HTTP/3 control stream write failed");
						drop(id, NGHTTP3_H3_REQUEST_CANCELLED);
						return true;
					}
					entry.blocked = true;
				}
				accepted += written;
				if (written != vector.len)
				{
					complete = false;
					break;
				}
			}
			if (fin && complete)
			{
				if (!SSL_stream_conclude(entry.ssl.get(), 0))
					ssl_error("cannot finish HTTP/3 response");
				entry.write_done = true;
			}
			if (accepted || (fin && complete))
			{
				check(nghttp3_conn_add_write_offset(_http.get(), id, accepted));
				// SSL_write_ex copies accepted bytes into its own retransmission buffer.
				check(nghttp3_conn_add_ack_offset(_http.get(), id, accepted));
			}
			if (entry.blocked)
				nghttp3_conn_block_stream(_http.get(), id);
			return true;
		}

		static nghttp3_nv field(std::string &name, std::string &value)
		{
			return {reinterpret_cast<std::uint8_t *>(name.data()), reinterpret_cast<std::uint8_t *>(value.data()),
				name.size(), value.size(), NGHTTP3_NV_FLAG_NONE};
		}

		static int receive_header(nghttp3_conn *, std::int64_t id, std::int32_t, nghttp3_rcbuf *name,
			nghttp3_rcbuf *value, std::uint8_t, void *user, void *) noexcept
		{
			try
			{
				auto &entry = static_cast<connection *>(user)->_streams.at(id);
				if (entry.reset_code)
					return 0;
				const auto key = nghttp3_rcbuf_get_buf(name);
				const auto text = nghttp3_rcbuf_get_buf(value);
				const auto remaining = max_headers - entry.header_bytes;
				if (entry.headers.size() >= max_fields * 2 || remaining < 32 ||
					key.len > remaining - 32 || text.len > remaining - 32 - key.len)
				{
					entry.reset_code = NGHTTP3_H3_EXCESSIVE_LOAD;
					return 0;
				}
				entry.header_bytes += key.len + text.len + 32;
				entry.headers.emplace_back(reinterpret_cast<const char *>(key.base), key.len);
				entry.headers.emplace_back(reinterpret_cast<const char *>(text.base), text.len);
				if (entry.headers[entry.headers.size() - 2] == ":method")
					entry.method = entry.headers.back();
				return 0;
			}
			catch (...) { return NGHTTP3_ERR_CALLBACK_FAILURE; }
		}

		static int receive_data(nghttp3_conn *, std::int64_t id, const std::uint8_t *bytes,
			std::size_t size, void *user, void *) noexcept
		{
			try
			{
				auto &entry = static_cast<connection *>(user)->_streams.at(id);
				if (size > max_body - entry.body.size())
					entry.reset_code = NGHTTP3_H3_EXCESSIVE_LOAD;
				if (size && !entry.reset_code)
				{
					const auto *first = reinterpret_cast<const std::byte *>(bytes);
					entry.body.insert(entry.body.end(), first, first + size);
				}
				return 0;
			}
			catch (...) { return NGHTTP3_ERR_CALLBACK_FAILURE; }
		}

		static int end_request(nghttp3_conn *, std::int64_t id, void *user, void *) noexcept
		{
			try
			{
				auto &self = *static_cast<connection *>(user);
				if (!self._streams.at(id).reset_code)
					self._ready.push_back(id);
				return 0;
			}
			catch (...) { return NGHTTP3_ERR_CALLBACK_FAILURE; }
		}

		static int request_reset(nghttp3_conn *, std::int64_t id, std::uint64_t code, void *user, void *) noexcept
		{
			auto &streams = static_cast<connection *>(user)->_streams;
			if (auto found = streams.find(id); found != streams.end())
				found->second.reset_code = code;
			return 0;
		}

		static nghttp3_ssize response_data(nghttp3_conn *, std::int64_t id, nghttp3_vec *vector,
			std::size_t, std::uint32_t *flags, void *user, void *) noexcept
		{
			try
			{
				auto &bytes = static_cast<connection *>(user)->_streams.at(id).response;
				*vector = {reinterpret_cast<std::uint8_t *>(bytes.data()), bytes.size()};
				*flags |= NGHTTP3_DATA_FLAG_EOF;
				return 1;
			}
			catch (...) { return NGHTTP3_ERR_CALLBACK_FAILURE; }
		}

		ssl_handle _ssl;
		std::map<std::int64_t, stream> _streams;
		std::deque<std::int64_t> _ready;
		std::unique_ptr<nghttp3_conn, decltype(&nghttp3_conn_del)> _http{nullptr, nghttp3_conn_del};
	};

	class listener
	{
	public:
		listener(const std::string &address, std::int32_t port, const std::string &certificate, const std::string &key)
		{
			ERR_clear_error();
			_ctx.reset(SSL_CTX_new(OSSL_QUIC_server_method()));
			if (!_ctx)
				ssl_error("cannot initialize HTTP/3 TLS");
			if (certificate.empty() || key.empty() || certificate.find('\0') != std::string::npos ||
				key.find('\0') != std::string::npos ||
				SSL_CTX_use_certificate_chain_file(_ctx.get(), certificate.c_str()) != 1 ||
				SSL_CTX_use_PrivateKey_file(_ctx.get(), key.c_str(), SSL_FILETYPE_PEM) != 1 ||
				SSL_CTX_check_private_key(_ctx.get()) != 1)
				ssl_error("cannot load HTTP/3 TLS credentials");
			SSL_CTX_set_alpn_select_cb(_ctx.get(), select_alpn, nullptr);
			_port = _socket.bind(address, port);
			_ssl.reset(SSL_new_listener(_ctx.get(), 0));
			if (!_ssl || SSL_set_fd(_ssl.get(), _socket.fd) != 1 ||
				!SSL_set_blocking_mode(_ssl.get(), 0) || SSL_listen(_ssl.get()) != 1)
				ssl_error("cannot start QUIC listener");
		}

		~listener()
		{
			for (auto &[id, conn] : _connections)
				conn.shutdown(NGHTTP3_H3_NO_ERROR);
			SSL_handle_events(_ssl.get());
		}

		std::int32_t port() const { return _port; }

		void poll()
		{
			if (!SSL_handle_events(_ssl.get()))
				ssl_error("HTTP/3 listener failed");
			while (_connections.size() < max_connections)
			{
				ssl_handle incoming(SSL_accept_connection(_ssl.get(), SSL_ACCEPT_CONNECTION_NO_BLOCK), SSL_free);
				if (!incoming)
					break;
				_connections.try_emplace(next_handle(_next_connection), std::move(incoming));
			}
			for (auto it = _connections.begin(); it != _connections.end();)
			{
				const auto was_ready = it->second.ready();
				bool active = false;
				try { active = it->second.poll(); }
				catch (const std::runtime_error &) { it->second.shutdown(NGHTTP3_H3_GENERAL_PROTOCOL_ERROR); }
				if (active)
				{
					if (!was_ready && it->second.ready())
						_ready.push_back(it->first);
					++it;
				}
				else
				{
					std::erase(_ready, it->first);
					it = _connections.erase(it);
				}
			}
			if (!SSL_handle_events(_ssl.get()))
				ssl_error("HTTP/3 listener failed");
		}

		std::int32_t accept()
		{
			if (_ready.empty())
				return 0;
			const auto id = _ready.front();
			_ready.pop_front();
			return id;
		}

		bool connected(std::int32_t id) const { return _connections.contains(id); }
		connection &get(std::int32_t id)
		{
			const auto found = _connections.find(id);
			if (found == _connections.end())
				throw std::runtime_error("HTTP/3 connection is closed or invalid");
			return found->second;
		}

		void disconnect(std::int32_t id)
		{
			if (const auto found = _connections.find(id); found != _connections.end())
			{
				found->second.shutdown(NGHTTP3_H3_NO_ERROR);
				_connections.erase(found);
			}
		}

	private:
		udp_socket _socket;
		std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> _ctx{nullptr, SSL_CTX_free};
		ssl_handle _ssl{nullptr, SSL_free};
		std::map<std::int32_t, connection> _connections;
		std::deque<std::int32_t> _ready;
		std::uint32_t _next_connection = 1;
		std::int32_t _port = 0;
	};
#endif
}

struct x::http3_servers::state
{
#ifdef XLANG_ENABLE_HTTP3
	std::map<std::int32_t, listener> listeners;
	std::uint32_t next_server = 1;

	listener &get(std::int32_t id)
	{
		const auto found = listeners.find(id);
		if (found == listeners.end())
			throw std::runtime_error("HTTP/3 server is closed or invalid");
		return found->second;
	}
#endif
};

x::http3_servers::http3_servers() = default;
x::http3_servers::~http3_servers() = default;

x::http3_servers::state &x::http3_servers::table()
{
	if (!_state)
		_state = std::make_unique<state>();
	return *_state;
}

bool x::http3_servers::available()
{
#ifdef XLANG_ENABLE_HTTP3
	return true;
#else
	return false;
#endif
}

std::int32_t x::http3_servers::listen(const std::string &address, std::int32_t port,
	const std::string &certificate, const std::string &key)
{
#ifdef XLANG_ENABLE_HTTP3
	auto &servers = table();
	const auto id = next_handle(servers.next_server);
	servers.listeners.try_emplace(id, address, port, certificate, key);
	return id;
#else
	unavailable();
#endif
}

std::int32_t x::http3_servers::local_port(std::int32_t server)
{
#ifdef XLANG_ENABLE_HTTP3
	return table().get(server).port();
#else
	unavailable();
#endif
}

void x::http3_servers::close(std::int32_t server)
{
#ifdef XLANG_ENABLE_HTTP3
	table().listeners.erase(server);
#else
	unavailable();
#endif
}

void x::http3_servers::poll(std::int32_t server)
{
#ifdef XLANG_ENABLE_HTTP3
	table().get(server).poll();
#else
	unavailable();
#endif
}

std::int32_t x::http3_servers::accept(std::int32_t server)
{
#ifdef XLANG_ENABLE_HTTP3
	return table().get(server).accept();
#else
	unavailable();
#endif
}

bool x::http3_servers::connected(std::int32_t server, std::int32_t connection)
{
#ifdef XLANG_ENABLE_HTTP3
	return table().get(server).connected(connection);
#else
	unavailable();
#endif
}

void x::http3_servers::disconnect(std::int32_t server, std::int32_t connection)
{
#ifdef XLANG_ENABLE_HTTP3
	table().get(server).disconnect(connection);
#else
	unavailable();
#endif
}

std::int64_t x::http3_servers::take_request(std::int32_t server, std::int32_t connection)
{
#ifdef XLANG_ENABLE_HTTP3
	return table().get(server).get(connection).take_request();
#else
	unavailable();
#endif
}

std::vector<std::string> x::http3_servers::take_headers(std::int32_t server, std::int32_t connection, std::int64_t stream)
{
#ifdef XLANG_ENABLE_HTTP3
	return std::move(table().get(server).get(connection).request(stream).headers);
#else
	unavailable();
#endif
}

std::vector<std::byte> x::http3_servers::take_body(std::int32_t server, std::int32_t connection, std::int64_t stream)
{
#ifdef XLANG_ENABLE_HTTP3
	return std::move(table().get(server).get(connection).request(stream).body);
#else
	unavailable();
#endif
}

void x::http3_servers::respond(std::int32_t server, std::int32_t connection, std::int64_t stream,
	std::int32_t status, std::vector<std::string> headers, std::vector<std::byte> body)
{
#ifdef XLANG_ENABLE_HTTP3
	table().get(server).get(connection).respond(stream, status, std::move(headers), std::move(body));
#else
	unavailable();
#endif
}

bool x::http3_servers::response_pending(std::int32_t server, std::int32_t connection, std::int64_t stream)
{
#ifdef XLANG_ENABLE_HTTP3
	return table().get(server).get(connection).response_pending(stream);
#else
	unavailable();
#endif
}

void x::http3_servers::cancel_response(std::int32_t server, std::int32_t connection, std::int64_t stream)
{
#ifdef XLANG_ENABLE_HTTP3
	table().get(server).get(connection).cancel_response(stream);
#else
	unavailable();
#endif
}
