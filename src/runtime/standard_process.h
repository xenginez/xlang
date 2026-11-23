#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace x
{
	std::int64_t current_process_id();
	std::int32_t run_process(const std::string &file, std::span<const std::string> arguments);
}
