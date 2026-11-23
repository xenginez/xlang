#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace x
{
	class program_node;

	struct foreign_library_import
	{
		std::string name;
		bool is_static;
	};

	struct source_module
	{
		std::shared_ptr<program_node> program;
		std::map<std::string, std::size_t> dependencies;
		std::map<std::string, foreign_library_import> foreign_libraries;
	};

	// Module zero is the root source. Dependencies are resolved relative to the importer.
	std::vector<source_module> load_source_modules(const std::filesystem::path &root, std::string_view display_name);
}
