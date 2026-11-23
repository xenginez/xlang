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

	std::optional<std::uint32_t> module_function_record(const module &mod, std::string_view name);
	module_signature module_function_signature(const module &mod, std::uint32_t index);
	std::vector<module_function_export> module_exports(const module &mod);
	std::filesystem::path relative_module_path(std::string_view name);
}
