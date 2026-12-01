#include "interpreter.h"

#include <iostream>
#include <stdexcept>

#include "common/module_file.h"

namespace
{
	std::filesystem::path executable_path(const char *const *argv)
	{
		if (auto path = x::process_executable_path(); !path.empty())
			return path;
		return argv && argv[0] && *argv[0] ? std::filesystem::absolute(x::utf8_path(argv[0])) :
			std::filesystem::current_path() / "xlang";
	}
}

extern "C" std::int32_t xlang_run_embedded(const std::byte *program, std::uint64_t size,
	const x::embedded_native_entry *entries, std::uint32_t count, const char *const *argv)
{
	try
	{
		if (!program || size > x::module::max_file_size || (!entries && count != 0))
			throw std::runtime_error("invalid embedded xlang program");
		const auto image = x::module::load_from_memory({program, program + size});
		return x::execute_embedded(*image, std::cout, executable_path(argv).parent_path(), {entries, count});
	}
	catch (const std::exception &error)
	{
		std::cerr << "xlang: " << error.what() << '\n';
		return 1;
	}
}
