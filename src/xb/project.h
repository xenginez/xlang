#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace x
{
	struct project_dependency
	{
		std::filesystem::path file;
		std::string version;
		std::string url;
		std::string hash;
		std::string git;
		std::string tag;
		std::string revision;
		std::filesystem::path manifest;
	};

	struct project_config
	{
		std::string name;
		std::string version;
		std::filesystem::path input;
		std::filesystem::path output;
		bool library;
		std::string entry;
		std::map<std::string, project_dependency> dependencies;
	};

	project_config load_project(const std::filesystem::path &manifest, const std::string &display_name);
	enum class dependency_lock_mode { off, write, verify };
	project_config build_project(const std::filesystem::path &manifest, bool check_only, bool native = false,
		std::string_view target = {}, dependency_lock_mode lock = dependency_lock_mode::off, bool with_vm = false);
}
