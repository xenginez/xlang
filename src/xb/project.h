#pragma once

#include <filesystem>
#include <string>

namespace x
{
	struct project_config
	{
		std::string name;
		std::string version;
		std::filesystem::path input;
		std::filesystem::path output;
		bool library;
		std::string entry;
	};

	project_config load_project(const std::filesystem::path &manifest, const std::string &display_name);
}
