#pragma once

#include <iosfwd>
#include <filesystem>
#include <span>

#include "common/module.h"
#include "jit_compiler.h"

namespace x
{
	enum class execution_mode { interpreted, jit, jit_only };

	std::int32_t execute(const module &mod, std::ostream &output, const std::filesystem::path &module_directory = {},
		execution_mode mode = execution_mode::interpreted);
	std::int32_t execute_embedded(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
		std::span<const embedded_native_entry> entries);
	std::int32_t execute_with_jit(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
		std::unique_ptr<jit_engine> compiler, bool require_native_entry);
	std::int32_t trace_execution(const module &mod, std::ostream &output, std::ostream &trace,
		const std::filesystem::path &module_directory = {});
}
