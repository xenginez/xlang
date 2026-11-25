#pragma once

#include <filesystem>

#include "project.h"

namespace x
{
	std::filesystem::path checkout_git_dependency(const project_dependency &dependency, const std::filesystem::path &cache);
}
