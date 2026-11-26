#pragma once

#include <filesystem>

#include "project.h"

namespace x
{
	struct git_checkout
	{
		std::filesystem::path path;
		std::string revision;
		std::string advertised_version;
	};

	git_checkout checkout_git_dependency(const project_dependency &dependency, const std::filesystem::path &cache,
		std::string_view locked_revision = {});
}
