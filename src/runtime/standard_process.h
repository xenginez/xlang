#pragma once

#include <cstdint>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace x
{
	std::int64_t current_process_id();
	std::int32_t run_process(const std::string &file, std::span<const std::string> arguments);
	struct process_capture
	{
		std::int32_t status;
		std::vector<std::byte> output;
		std::vector<std::byte> error;
	};
	process_capture capture_process(const std::string &file, std::span<const std::string> arguments, std::span<const std::byte> input);
}
