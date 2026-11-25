#pragma once

#include <filesystem>
#include <map>

#include "common/module.h"

namespace x
{
	std::shared_ptr<module> load_module(const std::filesystem::path &path);
	std::shared_ptr<module> load_module(const std::vector<std::byte> &bytes, const std::filesystem::path &origin,
		std::vector<std::filesystem::path> *dependencies = nullptr,
		const std::map<std::filesystem::path, const module *> *artifacts = nullptr);
	std::vector<std::byte> reload_module_signature(const module &image, bool ignore_class_layout = false);
}
