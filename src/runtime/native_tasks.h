#pragma once

#include "jit_compiler.h"

namespace x
{
	using native_task_copy = void (*)(jit_value *, const jit_value *, jit_memory_usage *);

	extern "C" jit_status xlang_native_run_tasks(jit_function entry, native_task_copy copy,
		const jit_value *arguments, jit_value *result, std::uint32_t depth, std::uint32_t slots,
		jit_value *globals, jit_memory_usage *memory, std::string *output) noexcept;
	extern "C" jit_status xlang_native_spawn_task(jit_memory_usage *memory, jit_function entry,
		const jit_value *arguments, std::uint32_t count, std::uint32_t type, jit_value *result) noexcept;
	extern "C" jit_status xlang_native_sleep_task(jit_memory_usage *memory, std::int32_t milliseconds,
		std::uint32_t type, jit_value *result) noexcept;
	extern "C" jit_status xlang_native_await_task(jit_memory_usage *memory, const jit_value *task, jit_value *result) noexcept;
	extern "C" jit_status xlang_native_yield_task(jit_memory_usage *memory) noexcept;
	extern "C" jit_status xlang_native_create_generator(jit_memory_usage *memory, jit_function entry,
		const jit_value *arguments, std::uint32_t count, std::uint32_t type, jit_value *result) noexcept;
	extern "C" jit_status xlang_native_resume_generator(jit_memory_usage *memory, const jit_value *generator,
		std::uint32_t closing, jit_value *result) noexcept;
	extern "C" jit_status xlang_native_generator_current(jit_memory_usage *memory, const jit_value *generator,
		jit_value *result) noexcept;
	extern "C" jit_status xlang_native_yield_generator(jit_memory_usage *memory, const jit_value *value) noexcept;
}
