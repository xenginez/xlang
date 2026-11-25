#include "standard_http.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_HTTP
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#endif
#include <curl/curl.h>

#include "common/module_file.h"

namespace
{
	using namespace std::chrono;
	constexpr std::size_t max_body_bytes = 1024 * 1024;
	constexpr std::size_t max_header_bytes = 64 * 1024;
	constexpr std::size_t max_headers = 256;

	void checked(CURLcode code)
	{
		if (code != CURLE_OK)
			throw std::runtime_error(std::string("HTTP configuration failed: ") + curl_easy_strerror(code));
	}

	void checked(CURLMcode code)
	{
		if (code != CURLM_OK)
			throw std::runtime_error(std::string("HTTP transport failed: ") + curl_multi_strerror(code));
	}

	struct curl_global
	{
		curl_global() { checked(curl_global_init(CURL_GLOBAL_DEFAULT)); }
		~curl_global() { curl_global_cleanup(); }
	};

	CURLM *make_multi()
	{
		static const curl_global initialized;
		if (auto *multi = curl_multi_init())
			return multi;
		throw std::runtime_error("cannot initialize HTTP transport");
	}

	char lower_ascii(char value)
	{
		return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
	}

	std::string lower_ascii(std::string_view value)
	{
		std::string result;
		result.reserve(value.size());
		for (const auto ch : value)
			result.push_back(lower_ascii(ch));
		return result;
	}

	bool is_token(std::string_view value)
	{
		constexpr std::string_view punctuation = "!#$%&'*+-.^_|~";
		return !value.empty() && std::ranges::all_of(value, [&](char ch) {
			return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
				ch == 0x60 || punctuation.find(ch) != std::string_view::npos;
		});
	}

	bool valid_header_value(std::string_view value)
	{
		return std::ranges::none_of(value, [](unsigned char ch) {
			return (ch < 0x20 && ch != '\t') || ch == 0x7f;
		});
	}

	std::string_view trim_header_value(std::string_view value)
	{
		const auto first = value.find_first_not_of(" \t");
		return first == std::string_view::npos ? std::string_view{} :
			value.substr(first, value.find_last_not_of(" \t") - first + 1);
	}

	void validate(const x::http_request &request)
	{
		if (request.timeout_ms < 1 || request.timeout_ms > 60000)
			throw std::runtime_error("HTTP timeout must be 1 to 60000 milliseconds");
		if (!is_token(request.method) || request.method.size() > 64)
			throw std::runtime_error("invalid HTTP request method");
		const auto end = request.url.find("://");
		if (end == std::string::npos || end > 5 || request.url.size() > 8192 ||
			std::ranges::any_of(request.url, [](unsigned char ch) { return ch <= 0x20 || ch == 0x7f; }))
			throw std::runtime_error("invalid HTTP URL");
		const auto scheme = lower_ascii(std::string_view(request.url).substr(0, end));
		if (scheme != "http" && scheme != "https")
			throw std::runtime_error("HTTP URL must use http or https");
		if (request.body.size() > max_body_bytes || (request.method == "HEAD" && !request.body.empty()))
			throw std::runtime_error("invalid HTTP request body");
		if (request.headers.size() % 2 != 0 || request.headers.size() / 2 > max_headers)
			throw std::runtime_error("invalid HTTP request header count");
		std::size_t bytes = 0;
		for (std::size_t i = 0; i < request.headers.size(); i += 2)
		{
			const auto &name = request.headers[i];
			const auto &value = request.headers[i + 1];
			if (name.size() + value.size() + 4 > max_header_bytes - bytes)
				throw std::runtime_error("HTTP request headers exceed 64 KiB");
			if (!is_token(name) || !valid_header_value(value))
				throw std::runtime_error("invalid HTTP request header");
			const auto lower = lower_ascii(name);
			if (lower == "content-length" || lower == "transfer-encoding")
				throw std::runtime_error("HTTP request framing is managed by the client");
			bytes += name.size() + value.size() + 4;
		}
		if (request.ca_file.find('\0') != std::string::npos)
			throw std::runtime_error("invalid HTTP CA file path");
	}

	struct transfer
	{
		std::uint64_t id;
		x::http_request request;
		x::http_response response;
		std::array<char, CURL_ERROR_SIZE> error{};
		const char *callback_error = nullptr;
		std::size_t header_bytes = 0;
		bool reading_headers = false;
		bool tls;
		std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers{nullptr, curl_slist_free_all};
		std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy{curl_easy_init(), curl_easy_cleanup};

		transfer(std::uint64_t id, x::http_request request, bool tls = false)
			: id(id), request(std::move(request)), tls(tls)
		{
			if (!easy)
				throw std::runtime_error("cannot allocate HTTP request");
			configure();
		}

		template<typename T>
		void set(CURLoption option, T value) { checked(curl_easy_setopt(easy.get(), option, value)); }

		void add_header(const std::string &header)
		{
			auto *list = curl_slist_append(headers.get(), header.c_str());
			if (!list)
				throw std::runtime_error("cannot allocate HTTP request header");
			if (!headers)
				headers.reset(list);
		}

		void configure()
		{
			set(CURLOPT_ERRORBUFFER, error.data());
			set(CURLOPT_URL, request.url.c_str());
			set(CURLOPT_PROTOCOLS_STR, "http,https");
			set(CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
			set(CURLOPT_NOSIGNAL, 1L);
			set(CURLOPT_TIMEOUT_MS, static_cast<long>(request.timeout_ms));
			set(CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(max_body_bytes));
			set(CURLOPT_FOLLOWLOCATION, 0L);
			set(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
			set(CURLOPT_SSL_VERIFYPEER, 1L);
			set(CURLOPT_SSL_VERIFYHOST, 2L);
			if (!request.ca_file.empty())
			{
				auto certificates = x::read_file(x::utf8_path(request.ca_file));
				if (certificates.empty() || certificates.size() > max_body_bytes)
					throw std::runtime_error("HTTP CA bundle must be 1 to 1048576 bytes");
				curl_blob bundle{certificates.data(), certificates.size(), CURL_BLOB_COPY};
				set(CURLOPT_CAINFO_BLOB, &bundle);
			}
			if (tls)
			{
				set(CURLOPT_CONNECT_ONLY, 1L);
				set(CURLOPT_SSL_ENABLE_ALPN, 0L);
				set(CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
				set(CURLOPT_PROXY, "");
				set(CURLOPT_PROTOCOLS_STR, "https");
				return;
			}

			if (request.method == "HEAD")
				set(CURLOPT_NOBODY, 1L);
			else if (request.method == "POST" || !request.body.empty())
			{
				const char *data = request.body.empty() ? "" : reinterpret_cast<const char *>(request.body.data());
				set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
				set(CURLOPT_POSTFIELDS, data);
			}
			set(CURLOPT_CUSTOMREQUEST, request.method.c_str());
			bool has_content_type = false;
			for (std::size_t i = 0; i < request.headers.size(); i += 2)
			{
				const auto &name = request.headers[i];
				const auto &value = request.headers[i + 1];
				has_content_type |= lower_ascii(name) == "content-type";
				add_header(value.empty() ? name + ";" : name + ": " + value);
			}
			if (!request.body.empty() && !has_content_type)
				add_header("Content-Type: application/octet-stream");
			set(CURLOPT_HTTPHEADER, headers.get());
			set(CURLOPT_HEADERFUNCTION, receive_header);
			set(CURLOPT_HEADERDATA, this);
			set(CURLOPT_WRITEFUNCTION, receive_body);
			set(CURLOPT_WRITEDATA, this);
		}

		static std::size_t receive_header(char *data, std::size_t size, std::size_t count, void *context) noexcept
		{
			auto &current = *static_cast<transfer *>(context);
			const auto length = size * count;
			try
			{
				current.callback_error = current.add_response_header(std::string_view(data, length));
				return current.callback_error ? 0 : length;
			}
			catch (...)
			{
				current.callback_error = "cannot store HTTP response headers";
			}
			return 0;
		}

		const char *add_response_header(std::string_view line)
		{
			if (line.size() > max_header_bytes - header_bytes)
				return "HTTP response headers exceed 64 KiB";
			header_bytes += line.size();
			if (line.starts_with("HTTP/"))
			{
				response.headers.clear();
				response.body.clear();
				reading_headers = true;
				return nullptr;
			}
			if (!reading_headers)
				return nullptr;
			if (line.ends_with('\n'))
				line.remove_suffix(1);
			if (line.ends_with('\r'))
				line.remove_suffix(1);
			if (line.empty())
			{
				reading_headers = false;
				return nullptr;
			}
			const auto colon = line.find(':');
			if (colon == std::string_view::npos || !is_token(line.substr(0, colon)) ||
				!valid_header_value(line.substr(colon + 1)))
				return "invalid HTTP response header";
			if (response.headers.size() / 2 == max_headers)
				return "too many HTTP response headers";
			response.headers.push_back(lower_ascii(line.substr(0, colon)));
			response.headers.emplace_back(trim_header_value(line.substr(colon + 1)));
			return nullptr;
		}

		static std::size_t receive_body(char *data, std::size_t size, std::size_t count, void *context) noexcept
		{
			auto &current = *static_cast<transfer *>(context);
			const auto length = size * count;
			auto &body = current.response.body;
			if (length > max_body_bytes - body.size())
			{
				current.callback_error = "HTTP response body exceeds 1 MiB";
				return 0;
			}
			try
			{
				const auto bytes = std::as_bytes(std::span(data, length));
				body.insert(body.end(), bytes.begin(), bytes.end());
				return length;
			}
			catch (...)
			{
				current.callback_error = "cannot store HTTP response body";
				return 0;
			}
		}

		x::http_completion finish(CURLcode code)
		{
			if (callback_error)
				return {id, std::string(callback_error)};
			if (code == CURLE_OPERATION_TIMEDOUT)
				return {id, std::string("HTTP request timed out")};
			if (code == CURLE_FILESIZE_EXCEEDED)
				return {id, std::string("HTTP response body exceeds 1 MiB")};
			if (code != CURLE_OK)
				return {id, std::string("HTTP request failed: ") + (error.front() ? error.data() : curl_easy_strerror(code))};
			long status = 0;
			if (curl_easy_getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status < 100 || status > 599)
				return {id, std::string("invalid HTTP response status")};
			response.status = static_cast<std::int32_t>(status);
			return {id, std::move(response)};
		}
	};

	struct tls_operation
	{
		std::uint64_t id;
		std::vector<std::byte> data;
		steady_clock::time_point deadline;
		std::size_t offset = 0;
	};

	struct tls_socket
	{
		std::unique_ptr<transfer> channel;
		std::optional<tls_operation> reading;
		std::optional<tls_operation> writing;
	};

	steady_clock::time_point tls_deadline(std::int32_t timeout_ms)
	{
		if (timeout_ms < 1 || timeout_ms > 60000)
			throw std::runtime_error("TLS timeout must be 1 to 60000 milliseconds");
		return steady_clock::now() + milliseconds(timeout_ms);
	}

	std::string tls_url(std::string host, std::int32_t port)
	{
		if (port < 1 || port > 65535 || host.empty() || host.size() > 253 ||
			host.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-._:") != std::string::npos)
			throw std::runtime_error("invalid TLS socket endpoint");
		if (host.find(':') != std::string::npos)
			host = "[" + host + "]";
		return "https://" + host + ":" + std::to_string(port) + "/";
	}
}

struct x::http_client::state
{
	std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi{make_multi(), curl_multi_cleanup};
	std::map<CURL *, std::unique_ptr<transfer>> transfers;
	std::map<std::int32_t, tls_socket> sockets;
	std::vector<http_completion> ready;
	std::uint64_t next_id = 1;

	~state()
	{
		for (const auto &[easy, request] : transfers)
			curl_multi_remove_handle(multi.get(), easy);
		for (const auto &[handle, socket] : sockets)
			curl_multi_remove_handle(multi.get(), socket.channel->easy.get());
	}

	std::uint64_t start(http_request request, bool tls)
	{
		const auto id = next_id++;
		auto operation = std::make_unique<transfer>(id, std::move(request), tls);
		auto *easy = operation->easy.get();
		const auto entry = transfers.emplace(easy, std::move(operation)).first;
		const auto added = curl_multi_add_handle(multi.get(), easy);
		if (added != CURLM_OK)
		{
			transfers.erase(entry);
			checked(added);
		}
		return id;
	}
};

bool x::http_client::available() { return true; }

std::uint64_t x::http_client::submit(http_request request)
{
	validate(request);
	if (!_state)
		_state = std::make_unique<state>();
	return _state->start(std::move(request), false);
}

std::uint64_t x::http_client::connect_tls(std::string host, std::int32_t port, std::int32_t timeout_ms, std::string ca_file)
{
	tls_deadline(timeout_ms);
	http_request request{"GET", tls_url(std::move(host), port), {}, {}, timeout_ms, std::move(ca_file)};
	validate(request);
	if (!_state)
		_state = std::make_unique<state>();
	if (_state->sockets.size() >= 64 || _state->next_id > std::numeric_limits<std::int32_t>::max())
		throw std::runtime_error("TLS socket limit exceeded");
	return _state->start(std::move(request), true);
}

std::uint64_t x::http_client::read_tls(std::int32_t handle, std::int32_t maximum, std::int32_t timeout_ms)
{
	const auto deadline = tls_deadline(timeout_ms);
	if (maximum < 1 || maximum > static_cast<std::int32_t>(max_body_bytes))
		throw std::runtime_error("invalid TLS receive size");
	if (!_state || !_state->sockets.contains(handle))
		throw std::runtime_error("TLS socket is closed");
	auto &reading = _state->sockets.at(handle).reading;
	if (reading)
		throw std::runtime_error("another TLS receive is pending");
	reading.emplace(tls_operation{_state->next_id++, std::vector<std::byte>(maximum), deadline});
	return reading->id;
}

std::uint64_t x::http_client::write_tls(std::int32_t handle, std::vector<std::byte> data, std::int32_t timeout_ms)
{
	const auto deadline = tls_deadline(timeout_ms);
	if (data.size() > max_body_bytes)
		throw std::runtime_error("TLS write exceeds the byte array size limit");
	if (!_state || !_state->sockets.contains(handle))
		throw std::runtime_error("TLS socket is closed");
	auto &writing = _state->sockets.at(handle).writing;
	if (writing)
		throw std::runtime_error("another TLS write is pending");
	writing.emplace(tls_operation{_state->next_id++, std::move(data), deadline});
	return writing->id;
}

void x::http_client::close_tls(std::int32_t handle)
{
	if (!_state)
		return;
	const auto socket = _state->sockets.find(handle);
	if (socket == _state->sockets.end())
		return;
	for (auto *operation : {&socket->second.reading, &socket->second.writing})
		if (*operation)
			_state->ready.push_back({(*operation)->id, std::string("TLS socket is closed")});
	checked(curl_multi_remove_handle(_state->multi.get(), socket->second.channel->easy.get()));
	_state->sockets.erase(socket);
}

void x::http_client::cancel(std::uint64_t id)
{
	const auto found = std::ranges::find_if(_state->transfers, [id](const auto &entry) { return entry.second->id == id; });
	if (found != _state->transfers.end())
	{
		checked(curl_multi_remove_handle(_state->multi.get(), found->first));
		_state->transfers.erase(found);
		return;
	}
	for (auto &[handle, socket] : _state->sockets)
	{
		if (socket.reading && socket.reading->id == id)
		{
			socket.reading.reset();
			return;
		}
		if (socket.writing && socket.writing->id == id)
		{
			socket.writing.reset();
			close_tls(handle);
			return;
		}
	}
	if (std::erase_if(_state->ready, [id](const auto &item) { return item.id == id; }) == 0)
		throw std::logic_error("unknown HTTP or TLS request");
}

std::vector<x::http_completion> x::http_client::take_completed()
{
	auto completed = std::exchange(_state->ready, {});
	int running = 0;
	checked(curl_multi_perform(_state->multi.get(), &running));
	int queued = 0;
	while (const auto *message = curl_multi_info_read(_state->multi.get(), &queued))
	{
		if (message->msg != CURLMSG_DONE)
			continue;
		const auto found = _state->transfers.find(message->easy_handle);
		if (found == _state->transfers.end())
			continue;
		auto &operation = *found->second;
		const auto code = message->data.result;
		if (operation.tls && code == CURLE_OK && _state->sockets.size() < 64)
		{
			const auto handle = static_cast<std::int32_t>(operation.id);
			_state->sockets.emplace(handle, tls_socket{std::move(found->second), {}, {}});
			completed.push_back({static_cast<std::uint64_t>(handle), handle});
		}
		else
		{
			if (operation.tls)
				completed.push_back({operation.id, code == CURLE_OK ? std::string("TLS socket limit exceeded") :
					std::string("TLS connection failed: ") + (operation.error[0] ? operation.error.data() : curl_easy_strerror(code))});
			else
				completed.push_back(operation.finish(code));
			checked(curl_multi_remove_handle(_state->multi.get(), found->first));
		}
		_state->transfers.erase(found);
	}
	const auto now = steady_clock::now();
	std::vector<std::int32_t> closed;
	for (auto &[handle, socket] : _state->sockets)
	{
		auto *easy = socket.channel->easy.get();
		if (socket.writing)
		{
			auto &write = *socket.writing;
			std::size_t count = 0;
			const auto code = write.offset == write.data.size() ? CURLE_OK :
				curl_easy_send(easy, write.data.data() + write.offset, write.data.size() - write.offset, &count);
			if (code == CURLE_OK)
				write.offset += count;
			if (code == CURLE_OK && write.offset == write.data.size())
			{
				completed.push_back({write.id, std::monostate{}});
				socket.writing.reset();
			}
			else if (write.deadline <= now || (code != CURLE_OK && code != CURLE_AGAIN))
			{
				completed.push_back({write.id, write.deadline <= now ? std::string("TLS write timed out") :
					std::string("TLS write failed: ") + curl_easy_strerror(code)});
				socket.writing.reset();
				closed.push_back(handle);
				continue;
			}
		}
		if (socket.reading)
		{
			auto &read = *socket.reading;
			std::size_t count = 0;
			const auto code = curl_easy_recv(easy, read.data.data(), read.data.size(), &count);
			if (code == CURLE_OK)
			{
				read.data.resize(count);
				completed.push_back({read.id, std::move(read.data)});
				socket.reading.reset();
			}
			else if (code != CURLE_AGAIN || read.deadline <= now)
			{
				completed.push_back({read.id, code == CURLE_AGAIN ? std::string("TLS receive timed out") :
					std::string("TLS receive failed: ") + curl_easy_strerror(code)});
				socket.reading.reset();
				if (code != CURLE_AGAIN)
					closed.push_back(handle);
			}
		}
	}
	for (auto handle : closed)
		close_tls(handle);
	for (auto &item : _state->ready)
		completed.push_back(std::move(item));
	_state->ready.clear();
	return completed;
}

void x::http_client::wait(steady_clock::time_point deadline)
{
	const auto now = steady_clock::now();
	std::vector<curl_waitfd> descriptors;
	for (const auto &[handle, socket] : _state->sockets)
	{
		short events = 0;
		if (socket.reading)
		{
			events |= CURL_WAIT_POLLIN;
			deadline = std::min(deadline, socket.reading->deadline);
		}
		if (socket.writing)
		{
			events |= CURL_WAIT_POLLOUT;
			deadline = std::min(deadline, socket.writing->deadline);
		}
		if (events)
		{
			curl_socket_t fd = CURL_SOCKET_BAD;
			checked(curl_easy_getinfo(socket.channel->easy.get(), CURLINFO_ACTIVESOCKET, &fd));
			if (fd != CURL_SOCKET_BAD)
				descriptors.push_back({fd, events, 0});
			else
				deadline = std::min(deadline, now + milliseconds(1));
		}
	}
	if (!_state->ready.empty())
		return;
	const auto timeout = ceil<milliseconds>(std::min(deadline, now + seconds(60)) - now);
	if (timeout.count() > 0)
		checked(curl_multi_poll(_state->multi.get(), descriptors.data(), static_cast<unsigned>(descriptors.size()),
			static_cast<int>(timeout.count()), nullptr));
}
#else
struct x::http_client::state {};

bool x::http_client::available() { return false; }
std::uint64_t x::http_client::submit(http_request)
{
	throw std::runtime_error("HTTP support is disabled in this xlang build");
}
std::uint64_t x::http_client::connect_tls(std::string, std::int32_t, std::int32_t, std::string)
{
	throw std::runtime_error("TLS support is disabled in this xlang build");
}
std::uint64_t x::http_client::read_tls(std::int32_t, std::int32_t, std::int32_t)
{
	throw std::runtime_error("TLS support is disabled in this xlang build");
}
std::uint64_t x::http_client::write_tls(std::int32_t, std::vector<std::byte>, std::int32_t)
{
	throw std::runtime_error("TLS support is disabled in this xlang build");
}
void x::http_client::close_tls(std::int32_t) {}
void x::http_client::cancel(std::uint64_t) {}
std::vector<x::http_completion> x::http_client::take_completed() { return {}; }
void x::http_client::wait(std::chrono::steady_clock::time_point) {}
#endif

x::http_client::http_client() = default;
x::http_client::~http_client() = default;
