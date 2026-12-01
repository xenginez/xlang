#pragma once

#include <cstdint>
#include <filesystem>

namespace x
{
	class module;
}

std::int32_t debug_module(const x::module &module, const std::filesystem::path &directory, bool machine);
