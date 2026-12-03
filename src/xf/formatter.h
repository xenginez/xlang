#pragma once

#include <string>
#include <string_view>

namespace x
{
	std::string format_source(std::string_view path, std::string_view source, std::string_view indentation = "\t");
}
