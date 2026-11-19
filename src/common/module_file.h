#pragma once

#include <filesystem>
#include <string_view>

#include "module.h"

namespace x
{
	std::filesystem::path utf8_path(std::string_view path);
	std::vector<std::byte> read_file(const std::filesystem::path &path);
	void write_module_file(const std::filesystem::path &path, const module &mod);
}
