#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "module.h"

namespace x
{
	std::filesystem::path process_executable_path();
	std::filesystem::path utf8_path(std::string_view path);
	void require_path_within(const std::filesystem::path &path, const std::filesystem::path &directory);
	std::vector<std::byte> read_file(const std::filesystem::path &path);
	void write_file_atomically(const std::filesystem::path &path, std::span<const std::byte> bytes);
	void write_module_file(const std::filesystem::path &path, const module &mod);
}
