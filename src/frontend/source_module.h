#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/module_interface.h"
#include "common/embedded_library.h"

namespace x
{
	class program_node;
	class build_fingerprint;
	struct module_environment;
	struct compile_target;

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
		struct binary_import
		{
			std::string runtime_path;
			std::shared_ptr<const module_library_interface> exports;
			std::vector<std::string> version_requirements;
			std::optional<std::size_t> template_scope;
		};
		std::map<std::string, binary_import> binary_libraries;
		bool remote = false;
		bool embedded = false;
		std::string template_source;
		bool unresolved_editor_imports = false;
	};

	// Editor buffers take precedence over local files when present.
	using source_overlay = std::function<std::optional<std::string_view>(const std::filesystem::path &)>;

	// Module zero is the root source. Dependencies are resolved relative to the importer.
	std::vector<source_module> load_source_modules(const std::filesystem::path &root, std::string_view display_name,
		embedded_libraries &embedded, const module_environment *environment,
		build_fingerprint *fingerprint, bool export_templates, const compile_target *target, const source_overlay *overlay = nullptr);
}
