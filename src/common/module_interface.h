#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

#include "module.h"

namespace x
{
	struct module_signature
	{
		std::vector<basetype_t> parameters;
		basetype_t result = basetype_t::void_;
		auto operator<=>(const module_signature &) const = default;
	};

	struct module_function_export
	{
		std::string name;
		module_signature signature;
		std::uint32_t index;
		bool is_async;
	};

	struct module_global_signature
	{
		basetype_t type;
		bool is_mutable;
		bool operator==(const module_global_signature &) const = default;
	};

	struct module_global_export
	{
		std::string name;
		module_global_signature signature;
		std::uint32_t index;
	};

	struct module_library_interface
	{
		std::uint32_t initializer;
		std::vector<module_function_export> functions;
		std::vector<module_global_export> globals;
	};

	std::optional<std::uint32_t> module_function_record(const module &mod, std::string_view name);
	module_signature module_function_signature(const module &mod, std::uint32_t index);
	module_global_signature module_global_type(const module &mod, std::uint32_t index);
	module_library_interface module_exports(const module &mod);
	std::filesystem::path relative_module_path(std::string_view name);
}
