#pragma once

#include <functional>
#include <iosfwd>
#include <filesystem>
#include <span>

#include "common/module.h"
#include "jit_compiler.h"

namespace x
{
	enum class execution_mode { interpreted, jit, jit_only };

	struct decoded_instruction;
	struct debug_frame
	{
		std::size_t function;
		std::string_view name;
		std::uint32_t offset;
		std::shared_ptr<const module> image;
		std::size_t arguments;
		std::size_t locals;
	};
	enum class debug_slots { arguments, locals };
	struct debug_value
	{
		std::string text;
		std::string type;
		std::string name;
		const void *identity = nullptr;
		std::size_t children = 0;
		bool indexed = false;
		// Child views are valid only for the duration of the debug hook.
		std::function<debug_value(std::size_t)> child_at;
	};
	struct debug_instruction
	{
		std::uint64_t task;
		std::size_t depth;
		std::size_t function;
		std::string_view name;
		std::uint32_t offset;
		const decoded_instruction &instruction;
		const std::shared_ptr<const module> &replacement;
		std::function<debug_frame(std::size_t)> frame_at;
		std::function<bool(std::size_t, debug_slots, std::size_t)> slot_initialized;
		std::function<debug_value(std::size_t, debug_slots, std::size_t)> slot_at;
		bool waiting = false;
	};
	using debug_hook = std::function<bool(const debug_instruction &)>;

	std::int32_t debug_execution(const module &mod, std::ostream &output, const debug_hook &debugger,
		const std::filesystem::path &module_directory = {});

	std::int32_t execute(const module &mod, std::ostream &output, const std::filesystem::path &module_directory = {},
		execution_mode mode = execution_mode::interpreted);
	std::int32_t execute_embedded(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
		std::span<const embedded_native_entry> entries);
	std::int32_t execute_with_jit(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
		std::unique_ptr<jit_engine> compiler, bool require_native_entry);
	std::int32_t trace_execution(const module &mod, std::ostream &output, std::ostream &trace,
		const std::filesystem::path &module_directory = {});
}
