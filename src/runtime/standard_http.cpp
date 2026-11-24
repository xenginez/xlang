#include "standard_http.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_HTTP
#include <algorithm>
#include <array>
#include <map>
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
		std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers{nullptr, curl_slist_free_all};
		std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy{curl_easy_init(), curl_easy_cleanup};

		transfer(std::uint64_t id, x::http_request request) : id(id), request(std::move(request))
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
}

struct x::http_client::state
{
	std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi{make_multi(), curl_multi_cleanup};
	std::map<CURL *, std::unique_ptr<transfer>> transfers;
	std::uint64_t next_id = 1;

	~state()
	{
		for (const auto &[easy, request] : transfers)
			curl_multi_remove_handle(multi.get(), easy);
	}
};

bool x::http_client::available() { return true; }

std::uint64_t x::http_client::submit(http_request request)
{
	validate(request);
	if (!_state)
		_state = std::make_unique<state>();
	const auto id = _state->next_id++;
	auto operation = std::make_unique<transfer>(id, std::move(request));
	auto *easy = operation->easy.get();
	const auto entry = _state->transfers.emplace(easy, std::move(operation)).first;
	const auto added = curl_multi_add_handle(_state->multi.get(), easy);
	if (added != CURLM_OK)
	{
		_state->transfers.erase(entry);
		checked(added);
	}
	return id;
}

void x::http_client::cancel(std::uint64_t id)
{
	const auto found = std::ranges::find_if(_state->transfers, [id](const auto &entry) { return entry.second->id == id; });
	if (found == _state->transfers.end())
		throw std::logic_error("unknown HTTP request");
	checked(curl_multi_remove_handle(_state->multi.get(), found->first));
	_state->transfers.erase(found);
}

std::vector<x::http_completion> x::http_client::take_completed()
{
	std::vector<http_completion> completed;
	int running = 0;
	checked(curl_multi_perform(_state->multi.get(), &running));
	int queued = 0;
	while (const auto *message = curl_multi_info_read(_state->multi.get(), &queued))
	{
		if (message->msg != CURLMSG_DONE)
			continue;
		const auto found = _state->transfers.find(message->easy_handle);
		completed.push_back(found->second->finish(message->data.result));
		checked(curl_multi_remove_handle(_state->multi.get(), found->first));
		_state->transfers.erase(found);
	}
	return completed;
}

void x::http_client::wait(steady_clock::time_point deadline)
{
	const auto now = steady_clock::now();
	const auto timeout = ceil<milliseconds>(std::min(deadline, now + seconds(60)) - now);
	if (timeout.count() > 0)
		checked(curl_multi_poll(_state->multi.get(), nullptr, 0, static_cast<int>(timeout.count()), nullptr));
}
#else
struct x::http_client::state {};

bool x::http_client::available() { return false; }
std::uint64_t x::http_client::submit(http_request)
{
	throw std::runtime_error("HTTP support is disabled in this xlang build");
}
void x::http_client::cancel(std::uint64_t) {}
std::vector<x::http_completion> x::http_client::take_completed() { return {}; }
void x::http_client::wait(std::chrono::steady_clock::time_point) {}
#endif

x::http_client::http_client() = default;
x::http_client::~http_client() = default;
