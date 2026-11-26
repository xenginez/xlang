#include "common/module.h"
#include "common/module_interface.h"
#include "runtime/jit_compiler.h"

extern "C" std::int32_t xlang_run_embedded(const std::byte *program, std::uint64_t size,
	const x::embedded_native_entry *entries, std::uint32_t count, const char *const *)
{
	const auto image = x::module::load_from_memory({program, program + size});
	const auto names = x::module_function_names(*image);
	for (const auto &entry : std::span(entries, count))
	{
		if (entry.index >= names.size()) return 1;
		if (names[entry.index] != "calculate") continue;
		x::jit_value input{6, static_cast<std::uint64_t>(x::basetype_t::int32_)};
		x::jit_value result{};
		if (entry.invoke(&input, &result, 0, 32, nullptr, nullptr, nullptr) != x::jit_status::success)
			return 2;
		return result.bits == 42 && result.type == input.type ? 0 : 3;
	}
	return 4;
}
