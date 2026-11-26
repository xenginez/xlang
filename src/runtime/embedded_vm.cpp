#include "interpreter.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "common/module_file.h"

namespace
{
	std::filesystem::path executable_path(const char *const *argv)
	{
#ifdef _WIN32
		for (std::size_t size = 260; size <= 32768; size = std::min(size * 2, std::size_t{32768}))
		{
			std::wstring path(size, L'\0');
			const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(size));
			if (count == 0) break;
			if (count < size) return std::filesystem::path(path.substr(0, count));
			if (size == 32768) break;
		}
#elif defined(__linux__)
		std::error_code error;
		const auto path = std::filesystem::read_symlink("/proc/self/exe", error);
		if (!error) return path;
#elif defined(__APPLE__)
		std::uint32_t size = 0;
		_NSGetExecutablePath(nullptr, &size);
		std::string path(size, '\0');
		if (size && _NSGetExecutablePath(path.data(), &size) == 0)
			return std::filesystem::absolute(path.c_str());
#endif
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
