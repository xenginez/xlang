#include "remote_source.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_HTTP
#include <curl/curl.h>

#include <memory>
#include <utility>

namespace
{
	struct curl_runtime
	{
		curl_runtime()
		{
			if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
				throw std::runtime_error("cannot initialize HTTP for source imports");
		}
		~curl_runtime() { curl_global_cleanup(); }
	};

	void initialize_curl()
	{
		static const curl_runtime runtime;
	}

	std::string url_part(CURLU *url, CURLUPart part, unsigned flags = 0)
	{
		char *value = nullptr;
		if (const auto status = curl_url_get(url, part, &value, flags); status != CURLUE_OK)
			throw std::runtime_error(curl_url_strerror(status));
		const std::unique_ptr<char, decltype(&curl_free)> owned(value, curl_free);
		return value;
	}

	struct source_transfer
	{
		std::size_t limit;
		std::vector<std::byte> bytes;
		bool overflow = false;
	};

	std::size_t receive_source(char *data, std::size_t size, std::size_t count, void *context) noexcept
	{
		auto &transfer = *static_cast<source_transfer *>(context);
		if (size != 0 && count > (transfer.limit - transfer.bytes.size()) / size)
		{
			transfer.overflow = true;
			return 0;
		}
		const auto bytes = size * count;
		try
		{
			const auto first = reinterpret_cast<const std::byte *>(data);
			transfer.bytes.insert(transfer.bytes.end(), first, first + bytes);
			return bytes;
		}
		catch (const std::exception &)
		{
			return 0;
		}
	}
}

static std::string resolve_url(std::string_view reference, std::string_view base, std::string_view extension)
{
	initialize_curl();
	if (reference.empty() || reference.find('\0') != reference.npos)
		throw std::runtime_error("invalid remote source URL");
	const std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> url(curl_url(), curl_url_cleanup);
	if (!url)
		throw std::runtime_error("cannot allocate remote source URL");
	const auto set = [&](std::string_view value) {
		if (const auto status = curl_url_set(url.get(), CURLUPART_URL, std::string(value).c_str(), CURLU_DISALLOW_USER);
			status != CURLUE_OK)
			throw std::runtime_error(curl_url_strerror(status));
	};
	if (!base.empty())
		set(base);
	set(reference);
	const auto scheme = url_part(url.get(), CURLUPART_SCHEME);
	if (scheme != "http" && scheme != "https")
		throw std::runtime_error("remote source URLs must use HTTP or HTTPS");
	if (!url_part(url.get(), CURLUPART_PATH).ends_with(extension))
		throw std::runtime_error("expected a remote " + std::string(extension) + " file");
	curl_url_set(url.get(), CURLUPART_FRAGMENT, nullptr, 0);
	return url_part(url.get(), CURLUPART_URL, CURLU_NO_DEFAULT_PORT);
}

static x::downloaded_source fetch(std::string_view location, std::size_t limit, std::string_view extension,
	std::string_view description)
{
	initialize_curl();
	const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> request(curl_easy_init(), curl_easy_cleanup);
	if (!request)
		throw std::runtime_error("cannot allocate a remote source request");
	const auto set = [&](CURLoption option, auto value) {
		if (const auto status = curl_easy_setopt(request.get(), option, value); status != CURLE_OK)
			throw std::runtime_error(curl_easy_strerror(status));
	};
	const std::string address(location);
	source_transfer transfer{limit};
	set(CURLOPT_URL, address.c_str());
	set(CURLOPT_PROTOCOLS_STR, "http,https");
	set(CURLOPT_REDIR_PROTOCOLS_STR, address.starts_with("https://") ? "https" : "http,https");
	set(CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
	set(CURLOPT_FOLLOWLOCATION, 1L);
	set(CURLOPT_MAXREDIRS, 5L);
	set(CURLOPT_CONNECTTIMEOUT, 5L);
	set(CURLOPT_TIMEOUT, 30L);
	set(CURLOPT_NOSIGNAL, 1L);
	set(CURLOPT_ACCEPT_ENCODING, "");
	set(CURLOPT_WRITEFUNCTION, &receive_source);
	set(CURLOPT_WRITEDATA, &transfer);
	const auto fetched = curl_easy_perform(request.get());
	if (transfer.overflow)
		throw std::runtime_error(std::string(description) + " exceeds the download size limit");
	if (fetched != CURLE_OK)
		throw std::runtime_error("cannot fetch " + std::string(description) + ": " + curl_easy_strerror(fetched));
	long status = 0;
	curl_easy_getinfo(request.get(), CURLINFO_RESPONSE_CODE, &status);
	if (status != 200)
		throw std::runtime_error(std::string(description) + " returned HTTP " + std::to_string(status));
	char *effective = nullptr;
	curl_easy_getinfo(request.get(), CURLINFO_EFFECTIVE_URL, &effective);
	return {resolve_url(effective ? effective : address, {}, extension), std::move(transfer.bytes)};
}

std::string x::source_url(std::string_view reference, std::string_view base)
{
	return resolve_url(reference, base, ".x");
}

x::downloaded_source x::fetch_source(std::string_view url, std::size_t limit)
{
	return fetch(url, limit, ".x", "remote source");
}

std::string x::binary_module_url(std::string_view reference, std::string_view base)
{
	return resolve_url(reference, base, ".xmod");
}

x::downloaded_source x::fetch_binary_module(std::string_view url, std::size_t limit)
{
	return fetch(url, limit, ".xmod", "remote binary module");
}

#else

std::string x::source_url(std::string_view, std::string_view)
{
	throw std::runtime_error("remote source imports require a build with XLANG_ENABLE_HTTP");
}

x::downloaded_source x::fetch_source(std::string_view, std::size_t)
{
	throw std::runtime_error("remote source imports require a build with XLANG_ENABLE_HTTP");
}

std::string x::binary_module_url(std::string_view, std::string_view)
{
	throw std::runtime_error("remote binary module imports require a build with XLANG_ENABLE_HTTP");
}

x::downloaded_source x::fetch_binary_module(std::string_view, std::size_t)
{
	throw std::runtime_error("remote binary module imports require a build with XLANG_ENABLE_HTTP");
}

#endif
