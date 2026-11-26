#include "interpreter.h"

std::int32_t x::execute(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
	execution_mode mode)
{
	if (mode == execution_mode::interpreted)
		return execute_embedded(mod, output, module_directory, {});
	return execute_with_jit(mod, output, module_directory, std::make_unique<jit_compiler>(),
		mode == execution_mode::jit_only);
}
