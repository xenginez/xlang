#pragma once

#include <filesystem>

#include "common/module.h"

namespace x
{
	std::shared_ptr<module> load_module(const std::filesystem::path &path);
	std::shared_ptr<module> load_module(const std::vector<std::byte> &bytes, const std::filesystem::path &origin,
		std::vector<std::filesystem::path> *dependencies = nullptr);
	std::vector<std::byte> reload_module_signature(const module &image, bool ignore_class_layout = false);
}
