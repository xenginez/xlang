#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace x
{
	struct c_header_bindings
	{
		std::string source;
		std::vector<std::filesystem::path> user_includes;
	};

	c_header_bindings bind_c_header(const std::filesystem::path &header, std::string_view target);
}
