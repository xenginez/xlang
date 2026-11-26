#include "standard_socket.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#ifdef XLANG_ENABLE_TLS_SERVER
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

namespace
{
	using namespace std::chrono;
#ifdef _WIN32
	using socket_id = SOCKET;
	using addr_length = int;
	constexpr socket_id invalid_socket = INVALID_SOCKET;
	int socket_error() { return WSAGetLastError(); }
	bool interrupted(int error) { return error == WSAEINTR; }
	bool waiting(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
	void close_socket(socket_id handle) { closesocket(handle); }
#else
	using socket_id = int;
	using addr_length = socklen_t;
	constexpr socket_id invalid_socket = -1;
	int socket_error() { return errno; }
	bool interrupted(int error) { return error == EINTR; }
	bool waiting(int error) { return error == EWOULDBLOCK || error == EAGAIN || error == EINPROGRESS; }
	void close_socket(socket_id handle) { ::close(handle); }
#endif

#ifdef MSG_NOSIGNAL
	constexpr int send_flags = MSG_NOSIGNAL;
#else
	constexpr int send_flags = 0;
#endif

	[[noreturn]] void fail(const char *message, int error = socket_error())
	{
		throw std::system_error(error, std::system_category(), message);
	}

	class socket_handle
	{
	public:
		explicit socket_handle(socket_id handle) : _handle(handle) {}
		socket_handle(const socket_handle &) = delete;
		socket_handle &operator=(const socket_handle &) = delete;
		socket_handle(socket_handle &&other) noexcept : _handle(std::exchange(other._handle, invalid_socket)) {}
		~socket_handle() { if (_handle != invalid_socket) close_socket(_handle); }
		socket_id get() const { return _handle; }

	private:
		socket_id _handle;
	};

	void configure(socket_id socket)
	{
#ifdef _WIN32
		u_long nonblocking = 1;
		if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0)
			fail("cannot configure socket");
#else
		const auto status = fcntl(socket, F_GETFL);
		if (status < 0 || fcntl(socket, F_SETFL, status | O_NONBLOCK) < 0 ||
			fcntl(socket, F_SETFD, FD_CLOEXEC) < 0)
			fail("cannot configure socket");
#ifdef SO_NOSIGPIPE
		const int enabled = 1;
		if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0)
			fail("cannot configure TCP signal behavior");
#endif
#endif
	}

	socket_handle open_socket(int family, int type)
	{
		socket_handle socket(::socket(family, type, type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP));
		if (socket.get() == invalid_socket)
			fail("cannot create socket");
		configure(socket.get());
		return socket;
	}

	struct endpoint
	{
		sockaddr_storage address{};
		addr_length length = 0;
		int family = 0;

		const sockaddr *data() const { return reinterpret_cast<const sockaddr *>(&address); }
	};

	void validate_host(const std::string &host, std::int32_t port)
	{
		if (port < 0 || port > 65535 || host.empty() || host.size() > 255 ||
			host.find_first_of("\r\n\t ") != std::string::npos || host.find('\0') != std::string::npos)
			throw std::runtime_error("invalid network address or port");
	}

	std::vector<endpoint> addresses(const std::string &host, std::int32_t port, int type, bool numeric)
	{
		validate_host(host, port);
		addrinfo hints{};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = type;
		hints.ai_flags = AI_NUMERICSERV | (numeric ? AI_NUMERICHOST : 0);
		addrinfo *raw = nullptr;
		const auto service = std::to_string(port);
		if (getaddrinfo(host.c_str(), service.c_str(), &hints, &raw) != 0)
			throw std::runtime_error(numeric ? "expected a numeric IPv4 or IPv6 address" : "cannot resolve network host");
		const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> list(raw, freeaddrinfo);
		std::vector<endpoint> result;
		for (auto *entry = list.get(); entry && result.size() < 64; entry = entry->ai_next)
		{
			if ((entry->ai_family != AF_INET && entry->ai_family != AF_INET6) ||
				entry->ai_addrlen > sizeof(sockaddr_storage) || !entry->ai_addr)
				continue;
			auto &address = result.emplace_back();
			address.length = static_cast<addr_length>(entry->ai_addrlen);
			address.family = entry->ai_family;
			std::memcpy(&address.address, entry->ai_addr, entry->ai_addrlen);
		}
		if (result.empty())
			throw std::runtime_error("host has no IPv4 or IPv6 address");
		return result;
	}

	std::string address_text(const sockaddr *address, addr_length length)
	{
		char text[NI_MAXHOST];
		if (getnameinfo(address, length, text, sizeof(text), nullptr, 0, NI_NUMERICHOST) != 0)
			throw std::runtime_error("cannot format network address");
		return text;
	}

	std::vector<std::string> address_list(std::span<const endpoint> endpoints)
	{
		std::vector<std::string> result;
		for (const auto &address : endpoints)
		{
			auto text = address_text(address.data(), address.length);
			if (std::ranges::find(result, text) == result.end())
				result.push_back(std::move(text));
		}
		return result;
	}

	struct dns_job
	{
		std::string host;
		std::int32_t port;
		std::variant<std::monostate, std::vector<endpoint>, std::exception_ptr> result;
	};

	class dns_resolver : public std::enable_shared_from_this<dns_resolver>
	{
	public:
		static dns_resolver &shared()
		{
			static const auto instance = std::make_shared<dns_resolver>();
			return *instance;
		}

		std::shared_ptr<dns_job> submit(std::string host, std::int32_t port)
		{
			auto job = std::make_shared<dns_job>(dns_job{std::move(host), port, {}});
			{
				const std::lock_guard lock(_mutex);
				std::erase_if(_queue, [](const auto &job) { return job.expired(); });
				if (_queue.size() >= 256)
					throw std::runtime_error("too many pending DNS lookups");
				_queue.push_back(job);
				if (_workers < 2)
				{
					try
					{
						// The system resolver may keep running after the submitting VM exits.
						std::thread([owner = shared_from_this()] { owner->work(); }).detach();
						++_workers;
					}
					catch (const std::system_error &)
					{
						if (_workers == 0)
						{
							_queue.pop_back();
							throw;
						}
					}
				}
			}
			_changed.notify_all();
			return job;
		}

		std::optional<std::vector<endpoint>> take(dns_job &job)
		{
			const std::lock_guard lock(_mutex);
			if (const auto *error = std::get_if<std::exception_ptr>(&job.result))
				std::rethrow_exception(*error);
			if (auto *endpoints = std::get_if<std::vector<endpoint>>(&job.result))
				return std::move(*endpoints);
			return {};
		}

		void wait(steady_clock::time_point deadline, const auto &ready)
		{
			std::unique_lock lock(_mutex);
			_changed.wait_until(lock, deadline, ready);
		}

	private:
		void work()
		{
#ifdef _WIN32
			WSADATA data;
			const auto startup = WSAStartup(MAKEWORD(2, 2), &data);
#endif
			for (;;)
			{
				std::unique_lock lock(_mutex);
				if (!_changed.wait_for(lock, milliseconds(250), [&] { return !_queue.empty(); }))
				{
					--_workers;
					break;
				}
				auto job = _queue.front().lock();
				_queue.pop_front();
				lock.unlock();
				if (!job)
					continue;
				decltype(job->result) result;
				try
				{
#ifdef _WIN32
					if (startup != 0)
						fail("cannot initialize Windows sockets", startup);
#endif
					result = addresses(job->host, job->port, SOCK_STREAM, false);
				}
				catch (...) { result = std::current_exception(); }
				lock.lock();
				job->result = std::move(result);
				lock.unlock();
				_changed.notify_all();
			}
#ifdef _WIN32
			if (startup == 0)
				WSACleanup();
#endif
		}

		std::mutex _mutex;
		std::condition_variable _changed;
		std::deque<std::weak_ptr<dns_job>> _queue;
		unsigned _workers = 0;
	};

	std::int32_t address_port(const sockaddr_storage &address)
	{
		return ntohs(address.ss_family == AF_INET
			? reinterpret_cast<const sockaddr_in &>(address).sin_port
			: reinterpret_cast<const sockaddr_in6 &>(address).sin6_port);
	}

	milliseconds checked_timeout(std::int32_t timeout)
	{
		if (timeout < 1 || timeout > 60000)
			throw std::runtime_error("socket timeout must be 1 to 60000 milliseconds");
		return milliseconds(timeout);
	}

	struct socket_interest
	{
		socket_id socket;
		bool write;
	};

	int wait_ready(std::span<const socket_interest> interests, milliseconds remaining)
	{
#ifdef _WIN32
		fd_set readable, writable, failure;
		FD_ZERO(&readable);
		FD_ZERO(&writable);
		FD_ZERO(&failure);
		for (const auto [socket, write] : interests)
		{
			FD_SET(socket, write ? &writable : &readable);
			FD_SET(socket, &failure);
		}
		const timeval timeout{static_cast<long>(remaining.count() / 1000), static_cast<long>(remaining.count() % 1000 * 1000)};
		return select(0, &readable, &writable, &failure, &timeout);
#else
		std::vector<pollfd> descriptors;
		descriptors.reserve(interests.size());
		for (const auto [socket, write] : interests)
			descriptors.push_back({socket, static_cast<short>(write ? POLLOUT : POLLIN), 0});
		return poll(descriptors.data(), descriptors.size(), static_cast<int>(remaining.count()));
#endif
	}

	void wait_socket(socket_id socket, bool write, steady_clock::time_point deadline, const char *timeout_error)
	{
		const socket_interest interest{socket, write};
		for (;;)
		{
			const auto remaining = ceil<milliseconds>(deadline - steady_clock::now());
			if (remaining.count() <= 0)
				throw std::runtime_error(timeout_error);
			const auto count = wait_ready(std::span(&interest, 1), remaining);
			if (count > 0) return;
			if (count == 0 || steady_clock::now() >= deadline)
				throw std::runtime_error(timeout_error);
			const auto error = socket_error();
			if (!interrupted(error))
				fail("cannot wait for socket", error);
		}
	}

	enum class socket_kind { listener, stream, datagram, tls_listener, tls_stream };

#ifdef XLANG_ENABLE_TLS_SERVER
	using tls_context = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;
	using tls_socket = std::unique_ptr<SSL, decltype(&SSL_free)>;
	using alpn_wire_list = std::vector<unsigned char>;

	std::runtime_error tls_failure(std::string message)
	{
		if (const auto code = ERR_get_error())
		{
			char buffer[256];
			ERR_error_string_n(code, buffer, sizeof(buffer));
			message += ": ";
			message += buffer;
		}
		return std::runtime_error(std::move(message));
	}

	void configure_alpn(SSL_CTX *context, std::span<const std::string> protocols)
	{
		if (protocols.empty())
			return;
		auto wire = std::make_unique<alpn_wire_list>();
		for (const auto &protocol : protocols)
		{
			if (protocol.empty() || protocol.size() > 255 || protocol.size() + 1 > 65535 - wire->size())
				throw std::runtime_error("invalid TLS application protocol list");
			wire->push_back(static_cast<unsigned char>(protocol.size()));
			wire->insert(wire->end(), protocol.begin(), protocol.end());
		}
		static const int data_index = SSL_CTX_get_ex_new_index(0, nullptr, nullptr, nullptr,
			[](void *, void *data, CRYPTO_EX_DATA *, int, long, void *) {
				delete static_cast<alpn_wire_list *>(data);
			});
		if (data_index < 0 || SSL_CTX_set_ex_data(context, data_index, wire.get()) != 1)
			throw tls_failure("cannot configure TLS application protocols");
		SSL_CTX_set_alpn_select_cb(context, [](SSL *, const unsigned char **selected, unsigned char *length,
			const unsigned char *offered, unsigned int offered_size, void *data) {
			const auto &preferred = *static_cast<const alpn_wire_list *>(data);
			unsigned char *result = nullptr;
			if (SSL_select_next_proto(&result, length, preferred.data(), static_cast<unsigned int>(preferred.size()),
				offered, offered_size) != OPENSSL_NPN_NEGOTIATED)
				return SSL_TLSEXT_ERR_ALERT_FATAL;
			*selected = result;
			return SSL_TLSEXT_ERR_OK;
		}, wire.release());
	}

	// Winsock handles are pointer-sized. The BIO borrows the socket owned by the network table.
	BIO *make_socket_bio(socket_id socket)
	{
		using bio_method = std::unique_ptr<BIO_METHOD, decltype(&BIO_meth_free)>;
		static const auto methods = [] {
			bio_method method(BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "xlang TCP socket"), BIO_meth_free);
			if (!method || BIO_meth_set_read(method.get(), [](BIO *bio, char *buffer, int length) {
				BIO_clear_retry_flags(bio);
				const auto handle = static_cast<socket_id>(reinterpret_cast<std::uintptr_t>(BIO_get_data(bio)));
				const auto count = ::recv(handle, buffer, length, 0);
				if (count < 0)
				{
					const auto error = socket_error();
					if (waiting(error) || interrupted(error)) BIO_set_retry_read(bio);
				}
				return static_cast<int>(count);
			}) != 1 || BIO_meth_set_write(method.get(), [](BIO *bio, const char *buffer, int length) {
				BIO_clear_retry_flags(bio);
				const auto handle = static_cast<socket_id>(reinterpret_cast<std::uintptr_t>(BIO_get_data(bio)));
				const auto count = ::send(handle, buffer, length, send_flags);
				if (count < 0)
				{
					const auto error = socket_error();
					if (waiting(error) || interrupted(error)) BIO_set_retry_write(bio);
				}
				return static_cast<int>(count);
			}) != 1 || BIO_meth_set_ctrl(method.get(), [](BIO *, int command, long, void *) -> long {
				return command == BIO_CTRL_FLUSH ? 1 : 0;
			}) != 1)
				throw tls_failure("cannot configure TLS socket BIO");
			return method;
		}();
		auto *bio = BIO_new(methods.get());
		if (!bio) throw tls_failure("cannot create TLS socket BIO");
		BIO_set_data(bio, reinterpret_cast<void *>(static_cast<std::uintptr_t>(socket)));
		BIO_set_init(bio, 1);
		return bio;
	}

	struct tls_session
	{
		tls_socket ssl{nullptr, SSL_free};
		std::weak_ptr<bool> read;
		std::weak_ptr<bool> write;
		std::weak_ptr<bool> retry;
	};
#endif

	struct connection
	{
		socket_handle socket;
		socket_kind kind;
		int family;
		milliseconds timeout;
		bool write_closed = false;
#ifdef XLANG_ENABLE_TLS_SERVER
		tls_context tls{nullptr, SSL_CTX_free};
		std::unique_ptr<tls_session> session;
#endif
	};

	constexpr auto tcp_timeout_error = "TCP operation timed out";
	constexpr auto udp_timeout_error = "UDP operation timed out";
	constexpr std::size_t max_datagram = 65507;

	bool writes(x::socket_action action)
	{
		return action == x::socket_action::send || action == x::socket_action::send_datagram;
	}

	const char *timeout_message(x::socket_action action)
	{
		if (action == x::socket_action::accept_tls) return "TLS accept timed out";
		if (action == x::socket_action::send_tls) return "TLS send timed out";
		if (action == x::socket_action::receive_tls) return "TLS receive timed out";
		return action == x::socket_action::receive_datagram || action == x::socket_action::send_datagram
			? udp_timeout_error : tcp_timeout_error;
	}

	std::pair<socket_handle, bool> begin_connect(const endpoint &address)
	{
		auto socket = open_socket(address.family, SOCK_STREAM);
		if (::connect(socket.get(), address.data(), address.length) == 0)
			return {std::move(socket), true};
		const auto error = socket_error();
		if (!waiting(error) && !interrupted(error))
			fail("cannot connect TCP socket", error);
		return {std::move(socket), false};
	}

	void check_connect(socket_id socket)
	{
		int status = 0;
		addr_length size = sizeof(status);
		if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&status), &size) != 0)
			fail("cannot inspect TCP connection");
		if (status != 0)
			fail("cannot connect TCP socket", status);
	}

	socket_handle connect_socket(const endpoint &address, steady_clock::time_point deadline)
	{
		auto [socket, connected] = begin_connect(address);
		if (!connected)
		{
			wait_socket(socket.get(), true, deadline, tcp_timeout_error);
			check_connect(socket.get());
		}
		return std::move(socket);
	}
}

struct x::socket_destination
{
	endpoint target;
};

struct x::socket_lookup
{
	std::shared_ptr<dns_job> job;
	milliseconds timeout;
	std::vector<endpoint> addresses;
	std::size_t next = 0;
	std::optional<socket_handle> pending;
};

#ifdef XLANG_ENABLE_TLS_SERVER
struct x::socket_tls_handshake
{
	socket_handle socket;
	tls_socket ssl;
};
#endif

struct x::socket_network::state
{
	std::map<std::int32_t, connection> sockets;
	std::int64_t next = 1;

	state()
	{
#ifdef _WIN32
		WSADATA data;
		if (const auto error = WSAStartup(MAKEWORD(2, 2), &data))
			fail("cannot initialize Windows sockets", error);
#endif
	}
	~state()
	{
		sockets.clear();
#ifdef _WIN32
		WSACleanup();
#endif
	}

	std::int32_t store(socket_handle socket, socket_kind kind, int family, milliseconds timeout)
	{
		if (sockets.size() >= 128 || next > std::numeric_limits<std::int32_t>::max())
			throw std::runtime_error("socket limit exceeded");
		const auto handle = static_cast<std::int32_t>(next++);
		sockets.emplace(handle, connection{std::move(socket), kind, family, timeout});
		return handle;
	}
	connection &get(std::int32_t handle)
	{
		const auto socket = sockets.find(handle);
		if (socket == sockets.end())
			throw std::runtime_error("socket is closed or invalid");
		return socket->second;
	}
};

x::socket_network::socket_network() = default;
x::socket_network::~socket_network() = default;

x::socket_network::state &x::socket_network::network()
{
	if (!_state)
		_state = std::make_unique<state>();
	return *_state;
}

std::vector<std::string> x::socket_network::resolve(const std::string &host)
{
	network();
	return address_list(addresses(host, 0, SOCK_STREAM, false));
}

std::int32_t x::socket_network::listen(const std::string &address, std::int32_t port)
{
	auto &context = network();
	const auto endpoint = addresses(address, port, SOCK_STREAM, true).front();
	auto socket = open_socket(endpoint.family, SOCK_STREAM);
	if (bind(socket.get(), endpoint.data(), endpoint.length) != 0)
		fail("cannot bind TCP listener");
	if (::listen(socket.get(), 32) != 0)
		fail("cannot listen on TCP socket");
	return context.store(std::move(socket), socket_kind::listener, endpoint.family, milliseconds{5000});
}

bool x::socket_network::tls_server_available()
{
#ifdef XLANG_ENABLE_TLS_SERVER
	return true;
#else
	return false;
#endif
}

std::int32_t x::socket_network::listen_tls(const std::string &address, std::int32_t port,
	const std::string &certificate, const std::string &key, std::span<const std::string> protocols)
{
#ifdef XLANG_ENABLE_TLS_SERVER
	if (certificate.empty() || key.empty() || certificate.find('\0') != std::string::npos || key.find('\0') != std::string::npos)
		throw std::runtime_error("invalid TLS certificate or key path");
	ERR_clear_error();
	tls_context context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
	if (!context || SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION) != 1)
		throw tls_failure("cannot configure TLS server");
	SSL_CTX_set_options(context.get(), SSL_OP_NO_RENEGOTIATION);
	SSL_CTX_set_mode(context.get(), SSL_MODE_ENABLE_PARTIAL_WRITE);
	configure_alpn(context.get(), protocols);
	SSL_CTX_set_default_passwd_cb(context.get(), [](char *, int, int, void *) { return 0; });
	if (SSL_CTX_use_certificate_chain_file(context.get(), certificate.c_str()) != 1)
		throw tls_failure("cannot load TLS server certificate");
	if (SSL_CTX_use_PrivateKey_file(context.get(), key.c_str(), SSL_FILETYPE_PEM) != 1 ||
		SSL_CTX_check_private_key(context.get()) != 1)
		throw tls_failure("cannot load matching TLS server private key");
	auto handle = listen(address, port);
	auto &listener = network().get(handle);
	listener.kind = socket_kind::tls_listener;
	listener.tls = std::move(context);
	return handle;
#else
	throw std::runtime_error("TLS server support is disabled");
#endif
}

std::string x::socket_network::tls_application_protocol(std::int32_t handle)
{
#ifdef XLANG_ENABLE_TLS_SERVER
	const auto &connection = network().get(handle);
	if (!connection.session)
		throw std::runtime_error("socket is not an accepted TLS stream");
	const unsigned char *selected = nullptr;
	unsigned int length = 0;
	SSL_get0_alpn_selected(connection.session->ssl.get(), &selected, &length);
	return length == 0 ? std::string{} : std::string(reinterpret_cast<const char *>(selected), length);
#else
	throw std::runtime_error("TLS server support is disabled");
#endif
}

x::socket_operation x::socket_network::start_tls_accept(std::int32_t handle, std::int32_t timeout_ms)
{
	if (network().get(handle).kind != socket_kind::tls_listener)
		throw std::runtime_error("socket is not a TLS listener");
	return {socket_action::accept_tls, handle, steady_clock::now() + checked_timeout(timeout_ms)};
}

bool x::socket_network::is_open(std::int32_t handle) const
{
	return _state && _state->sockets.contains(handle);
}

void x::socket_network::cancel(const socket_operation &operation)
{
	if (operation.tls_operation && _state)
		_state->sockets.erase(operation.handle);
}

std::int32_t x::socket_network::connect(const std::string &address, std::int32_t port, std::int32_t timeout_value)
{
	auto &context = network();
	if (port == 0)
		throw std::runtime_error("cannot connect to TCP port zero");
	const auto timeout = checked_timeout(timeout_value);
	const auto candidates = addresses(address, port, SOCK_STREAM, false);
	const auto deadline = steady_clock::now() + timeout;
	for (std::size_t i = 0; i < candidates.size(); ++i)
	{
		const auto &candidate = candidates[i];
		std::optional<socket_handle> socket;
		try
		{
			socket.emplace(connect_socket(candidate, deadline));
		}
		catch (const std::runtime_error &)
		{
			if (i + 1 == candidates.size() || steady_clock::now() >= deadline)
				throw;
		}
		if (socket)
			return context.store(std::move(*socket), socket_kind::stream, candidate.family, timeout);
	}
	throw std::logic_error("network resolver returned no addresses");
}

std::int32_t x::socket_network::accept(std::int32_t handle)
{
	return std::get<std::int32_t>(run(start(socket_action::accept, handle)));
}

std::int32_t x::socket_network::local_port(std::int32_t handle)
{
	const auto &connection = network().get(handle);
	sockaddr_storage address{};
	addr_length size = sizeof(address);
	if (getsockname(connection.socket.get(), reinterpret_cast<sockaddr *>(&address), &size) != 0)
		fail("cannot read socket local port");
	return address_port(address);
}

void x::socket_network::timeout(std::int32_t handle, std::int32_t milliseconds)
{
	network().get(handle).timeout = checked_timeout(milliseconds);
}

void x::socket_network::send(std::int32_t handle, std::vector<std::byte> data)
{
	run(start(socket_action::send, handle, 0, std::move(data)));
}

void x::socket_network::shutdown_write(std::int32_t handle)
{
	auto &connection = network().get(handle);
	if (connection.kind != socket_kind::stream)
		throw std::runtime_error("shutdown requires a connected TCP socket");
	if (connection.write_closed)
		return;
#ifdef _WIN32
	constexpr auto how = SD_SEND;
#else
	constexpr auto how = SHUT_WR;
#endif
	while (shutdown(connection.socket.get(), how) != 0)
	{
		const auto error = socket_error();
		if (!interrupted(error))
			fail("cannot shut down TCP send side", error);
	}
	connection.write_closed = true;
}

std::vector<std::byte> x::socket_network::receive(std::int32_t handle, std::int32_t count)
{
	return std::get<std::vector<std::byte>>(run(start(socket_action::receive, handle, count)));
}

std::int32_t x::socket_network::bind_udp(const std::string &address, std::int32_t port)
{
	auto &context = network();
	const auto endpoint = addresses(address, port, SOCK_DGRAM, true).front();
	auto socket = open_socket(endpoint.family, SOCK_DGRAM);
	if (bind(socket.get(), endpoint.data(), endpoint.length) != 0)
		fail("cannot bind UDP socket");
	return context.store(std::move(socket), socket_kind::datagram, endpoint.family, milliseconds{5000});
}

void x::socket_network::send_udp(std::int32_t handle, const std::string &address, std::int32_t port,
	std::vector<std::byte> data)
{
	run(start_udp_send(handle, address, port, std::move(data)));
}

x::socket_operation x::socket_network::start_udp_send(std::int32_t handle, const std::string &address, std::int32_t port,
	std::vector<std::byte> data)
{
	const auto &connection = network().get(handle);
	if (connection.kind != socket_kind::datagram)
		throw std::runtime_error("datagram transfer requires a UDP socket");
	if (port == 0 || data.size() > max_datagram)
		throw std::runtime_error("invalid UDP destination port or datagram size");
	const auto endpoint = addresses(address, port, SOCK_DGRAM, true).front();
	if (endpoint.family != connection.family)
		throw std::runtime_error("UDP destination address family differs from the bound socket");
	return {socket_action::send_datagram, handle, steady_clock::now() + connection.timeout, std::move(data), 0,
		std::make_shared<socket_destination>(socket_destination{endpoint})};
}

x::udp_datagram x::socket_network::receive_udp(std::int32_t handle)
{
	return std::get<udp_datagram>(run(start(socket_action::receive_datagram, handle)));
}

x::socket_operation x::socket_network::start_lookup(socket_action action, std::string host,
	std::int32_t port, std::int32_t timeout_ms)
{
	if (action == socket_action::connect && port == 0)
		throw std::runtime_error("cannot connect to TCP port zero");
	validate_host(host, port);
	const auto timeout = checked_timeout(timeout_ms);
	const auto deadline = steady_clock::now() + timeout;
	network();
	auto job = dns_resolver::shared().submit(std::move(host), port);
	return {action, 0, deadline, {}, 0, {}, std::make_shared<socket_lookup>(socket_lookup{std::move(job), timeout})};
}

std::optional<x::socket_result> x::socket_network::poll_lookup(socket_operation &operation)
{
	auto &context = network();
	auto &lookup = *operation.lookup;
	if (lookup.job)
	{
		auto addresses = dns_resolver::shared().take(*lookup.job);
		if (!addresses)
			return {};
		lookup.job.reset();
		if (operation.action == socket_action::resolve)
			return address_list(*addresses);
		lookup.addresses = std::move(*addresses);
	}
	for (;;)
	{
		try
		{
			if (lookup.pending)
			{
				const socket_interest interest{lookup.pending->get(), true};
				const auto ready = wait_ready(std::span(&interest, 1), milliseconds(0));
				if (ready < 0 && !interrupted(socket_error()))
					fail("cannot wait for TCP connection");
				if (ready <= 0)
					return {};
				check_connect(lookup.pending->get());
			}
			else
			{
				auto [socket, connected] = begin_connect(lookup.addresses.at(lookup.next++));
				lookup.pending.emplace(std::move(socket));
				if (!connected)
					return {};
			}
		}
		catch (const std::runtime_error &)
		{
			lookup.pending.reset();
			if (lookup.next == lookup.addresses.size() || steady_clock::now() >= operation.deadline)
				throw;
			continue;
		}
		const auto family = lookup.addresses[lookup.next - 1].family;
		return context.store(std::move(*lookup.pending), socket_kind::stream, family, lookup.timeout);
	}
}

x::socket_operation x::socket_network::start(socket_action action, std::int32_t handle,
	std::int32_t count, std::vector<std::byte> bytes)
{
	auto &connection = network().get(handle);
	switch (action)
	{
	case socket_action::accept:
		if (connection.kind != socket_kind::listener)
			throw std::runtime_error("TCP socket is not a listener");
		break;
	case socket_action::receive:
		if (count < 1 || count > 1024 * 1024)
			throw std::runtime_error("TCP receive size must be 1 to 1048576 bytes");
		[[fallthrough]];
	case socket_action::send:
		if (connection.kind != socket_kind::stream)
			throw std::runtime_error("data transfer requires a connected TCP socket");
		if (action == socket_action::send && connection.write_closed)
			throw std::runtime_error("TCP send side is closed");
		if (action == socket_action::receive)
			bytes.resize(static_cast<std::size_t>(count));
		break;
	case socket_action::receive_datagram:
		if (connection.kind != socket_kind::datagram)
			throw std::runtime_error("datagram transfer requires a UDP socket");
		bytes.resize(65535);
		break;
	case socket_action::send_datagram:
		throw std::logic_error("UDP send requires a destination");
	case socket_action::resolve: case socket_action::connect:
		throw std::logic_error("socket lookup requires a host");
	case socket_action::accept_tls:
		throw std::logic_error("TLS accept requires a timeout");
	case socket_action::receive_tls: case socket_action::send_tls:
	{
#ifdef XLANG_ENABLE_TLS_SERVER
		if (!connection.session) throw std::runtime_error("socket is not a connected TLS socket");
		const bool sending = action == socket_action::send_tls;
		auto &lease = sending ? connection.session->write : connection.session->read;
		if (!lease.expired()) throw std::runtime_error(sending ? "another TLS write is pending" : "another TLS read is pending");
		if (!sending)
		{
			if (count < 1 || count > 1024 * 1024)
				throw std::runtime_error("TLS receive size must be 1 to 1048576 bytes");
			bytes.resize(static_cast<std::size_t>(count));
		}
		socket_operation operation{action, handle, steady_clock::now() + connection.timeout, std::move(bytes)};
		operation.tls_operation = std::make_shared<bool>();
		operation.wait_write = sending;
		lease = operation.tls_operation;
		return operation;
#else
		throw std::runtime_error("TLS server support is disabled");
#endif
	}
	}
	return {action, handle, steady_clock::now() + connection.timeout, std::move(bytes)};
}

std::optional<x::socket_result> x::socket_network::poll(socket_operation &operation)
{
	if (operation.lookup)
	{
		if (steady_clock::now() >= operation.deadline)
			throw std::runtime_error(operation.action == socket_action::resolve ? "DNS lookup timed out" : tcp_timeout_error);
		return poll_lookup(operation);
	}
	if (operation.action == socket_action::accept_tls || operation.tls_operation)
		return poll_tls(operation);
	auto &context = network();
	const auto &connection = context.get(operation.handle);
	if (steady_clock::now() >= operation.deadline)
		throw std::runtime_error(timeout_message(operation.action));
	const auto socket = connection.socket.get();
	const auto pending = [](const char *message) -> std::optional<socket_result> {
		const auto error = socket_error();
		if (!waiting(error) && !interrupted(error))
			fail(message, error);
		return std::nullopt;
	};
	auto &bytes = operation.bytes;
	switch (operation.action)
	{
	case socket_action::accept:
	{
		socket_handle accepted(::accept(socket, nullptr, nullptr));
		if (accepted.get() == invalid_socket)
			return pending("cannot accept TCP connection");
		configure(accepted.get());
		return context.store(std::move(accepted), socket_kind::stream, connection.family, connection.timeout);
	}
	case socket_action::send:
	{
		if (operation.offset == bytes.size())
			return std::monostate{};
		const auto sent = ::send(socket, reinterpret_cast<const char *>(bytes.data() + operation.offset),
			static_cast<int>(bytes.size() - operation.offset), send_flags);
		if (sent < 0)
			return pending("cannot send TCP data");
		if (sent == 0)
			throw std::runtime_error("TCP socket stopped accepting data");
		operation.offset += static_cast<std::size_t>(sent);
		if (operation.offset == bytes.size())
			return std::monostate{};
		return std::nullopt;
	}
	case socket_action::receive:
	{
		const auto received = recv(socket, reinterpret_cast<char *>(bytes.data()), static_cast<int>(bytes.size()), 0);
		if (received < 0)
			return pending("cannot receive TCP data");
		bytes.resize(static_cast<std::size_t>(received));
		return std::move(bytes);
	}
	case socket_action::receive_datagram:
	{
		sockaddr_storage source{};
		addr_length source_size = sizeof(source);
		auto *address = reinterpret_cast<sockaddr *>(&source);
		const auto received = recvfrom(socket, reinterpret_cast<char *>(bytes.data()), static_cast<int>(bytes.size()),
			0, address, &source_size);
		if (received < 0)
			return pending("cannot receive UDP datagram");
		bytes.resize(static_cast<std::size_t>(received));
		return udp_datagram{std::move(bytes), address_text(address, source_size), address_port(source)};
	}
	case socket_action::send_datagram:
	{
		const auto &target = operation.destination->target;
		const char *data = bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data());
		const auto sent = sendto(socket, data, static_cast<int>(bytes.size()), 0, target.data(), target.length);
		if (sent < 0)
			return pending("cannot send UDP datagram");
		if (static_cast<std::size_t>(sent) != bytes.size())
			throw std::runtime_error("UDP socket sent an incomplete datagram");
		return std::monostate{};
	}
	case socket_action::resolve: case socket_action::connect:
	case socket_action::accept_tls: case socket_action::send_tls: case socket_action::receive_tls: break;
	}
	throw std::logic_error("unknown socket operation");
}

std::optional<x::socket_result> x::socket_network::poll_tls(socket_operation &operation)
{
#ifdef XLANG_ENABLE_TLS_SERVER
	auto &context = network();
	auto &connection = context.get(operation.handle);
	if (steady_clock::now() >= operation.deadline)
	{
		cancel(operation);
		throw std::runtime_error(timeout_message(operation.action));
	}
	if (operation.action == socket_action::accept_tls)
	{
		if (!operation.handshake)
		{
			socket_handle socket(::accept(connection.socket.get(), nullptr, nullptr));
			if (socket.get() == invalid_socket)
			{
				const auto error = socket_error();
				if (!waiting(error) && !interrupted(error)) fail("cannot accept TLS connection", error);
				return std::nullopt;
			}
			configure(socket.get());
			ERR_clear_error();
			tls_socket ssl(SSL_new(connection.tls.get()), SSL_free);
			if (!ssl) throw tls_failure("cannot create TLS session");
			auto *bio = make_socket_bio(socket.get());
			SSL_set_bio(ssl.get(), bio, bio);
			operation.handshake = std::make_shared<socket_tls_handshake>(socket_tls_handshake{std::move(socket), std::move(ssl)});
		}
		auto &handshake = *operation.handshake;
		ERR_clear_error();
		const auto result = SSL_accept(handshake.ssl.get());
		if (result == 1)
		{
			auto session = std::make_unique<tls_session>();
			session->ssl = std::move(handshake.ssl);
			const auto handle = context.store(std::move(handshake.socket), socket_kind::tls_stream, connection.family,
				connection.timeout);
			context.get(handle).session = std::move(session);
			return handle;
		}
		const auto error = SSL_get_error(handshake.ssl.get(), result);
		if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
			throw tls_failure("TLS handshake failed");
		operation.wait_write = error == SSL_ERROR_WANT_WRITE;
		return std::nullopt;
	}

	auto &session = *connection.session;
	if (auto retry = session.retry.lock(); retry && retry != operation.tls_operation)
		return std::nullopt;
	const bool sending = operation.action == socket_action::send_tls;
	auto &bytes = operation.bytes;
	if (sending && operation.offset == bytes.size()) return std::monostate{};
	std::size_t count = 0;
	ERR_clear_error();
	const auto result = sending
		? SSL_write_ex(session.ssl.get(), bytes.data() + operation.offset, bytes.size() - operation.offset, &count)
		: SSL_read_ex(session.ssl.get(), bytes.data(), bytes.size(), &count);
	const auto error = result == 1 ? SSL_ERROR_NONE : SSL_get_error(session.ssl.get(), result);
	session.retry.reset();
	if (error == SSL_ERROR_NONE)
	{
		if (!sending)
		{
			bytes.resize(count);
			return std::move(bytes);
		}
		operation.offset += count;
		operation.wait_write = true;
		if (operation.offset == bytes.size()) return std::monostate{};
		return std::nullopt;
	}
	if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
	{
		operation.wait_write = error == SSL_ERROR_WANT_WRITE;
		if (sending || operation.wait_write) session.retry = operation.tls_operation;
		return std::nullopt;
	}
	if (!sending && error == SSL_ERROR_ZERO_RETURN) return std::vector<std::byte>{};
	const auto failure = tls_failure(sending ? "TLS send failed" : "TLS receive failed");
	cancel(operation);
	throw failure;
#else
	throw std::runtime_error("TLS server support is disabled");
#endif
}

x::socket_result x::socket_network::run(socket_operation operation)
{
	const auto socket = network().get(operation.handle).socket.get();
	for (;;)
	{
		if (auto result = poll(operation))
			return std::move(*result);
		wait_socket(socket, writes(operation.action), operation.deadline, timeout_message(operation.action));
	}
}

void x::socket_network::wait(std::span<const socket_operation *const> operations, steady_clock::time_point deadline)
{
	std::vector<socket_interest> interests;
	interests.reserve(operations.size());
	bool resolving = false;
	for (const auto *operation : operations)
	{
		deadline = std::min(deadline, operation->deadline);
		if (operation->lookup)
		{
			if (operation->lookup->job)
				resolving = true;
			else
				interests.push_back({operation->lookup->pending->get(), true});
		}
		else
		{
			if (!is_open(operation->handle)) return;
			const auto &connection = network().get(operation->handle);
#ifdef XLANG_ENABLE_TLS_SERVER
			if (operation->handshake)
			{
				interests.push_back({operation->handshake->socket.get(), operation->wait_write});
				continue;
			}
			if (operation->tls_operation)
				if (auto retry = connection.session->retry.lock(); retry && retry != operation->tls_operation) continue;
#endif
			interests.push_back({connection.socket.get(), operation->tls_operation ? operation->wait_write : writes(operation->action)});
		}
	}
	if (interests.empty())
	{
		if (resolving)
			dns_resolver::shared().wait(deadline, [&] {
				return std::ranges::any_of(operations, [](const auto *operation) {
					return operation->lookup && operation->lookup->job && operation->lookup->job->result.index() != 0;
				});
			});
		return;
	}
	if (resolving)
		deadline = std::min(deadline, steady_clock::now() + milliseconds(2));
	const auto remaining = ceil<milliseconds>(deadline - steady_clock::now());
	if (remaining.count() > 0 && wait_ready(interests, remaining) < 0)
	{
		const auto error = socket_error();
		if (!interrupted(error))
			fail("cannot wait for asynchronous sockets", error);
	}
}

void x::socket_network::close(std::int32_t handle)
{
	if (!is_open(handle)) return;
#ifdef XLANG_ENABLE_TLS_SERVER
	const auto &entry = _state->sockets.at(handle);
	if (entry.session && entry.session->retry.expired())
	{
		ERR_clear_error();
		SSL_shutdown(entry.session->ssl.get());
	}
#endif
	_state->sockets.erase(handle);
}
