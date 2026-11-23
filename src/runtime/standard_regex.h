#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace x
{
	bool regex_matches(std::string_view pattern, std::string_view text);
	std::int32_t regex_search(std::string_view pattern, std::string_view text);
	std::string regex_replace(std::string_view pattern, std::string_view text, std::string_view replacement);
}
