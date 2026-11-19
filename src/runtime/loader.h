#pragma once

#include <filesystem>

#include "common/module.h"

namespace x
{
	std::shared_ptr<module> load_module(const std::filesystem::path &path);
}
