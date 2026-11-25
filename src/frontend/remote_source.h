#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace x
{
	struct downloaded_source
	{
		std::string url;
		std::vector<std::byte> bytes;
	};

	std::string source_url(std::string_view reference, std::string_view base = {});
	downloaded_source fetch_source(std::string_view url, std::size_t limit);
	std::string binary_module_url(std::string_view reference, std::string_view base = {});
	downloaded_source fetch_binary_module(std::string_view url, std::size_t limit);
}
