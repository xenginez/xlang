#include "loader.h"

#include <stdexcept>

#include "common/module_file.h"

std::shared_ptr<x::module> x::load_module(const std::filesystem::path &path)
{
	auto mod = module::load_from_memory(read_file(path));
	if (!mod)
		throw std::runtime_error("invalid or truncated xlang module");
	return mod;
}
