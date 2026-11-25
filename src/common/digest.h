#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace x
{
	std::string sha256(std::span<const std::byte> bytes);
	std::string sha256_constraint(std::string_view value);
}
