#pragma once

#include <cstddef>
#include <iosfwd>
#include <string>
#include <variant>
#include <vector>

#include "common/standard_library.h"
#include "standard_tcp.h"

namespace x
{
	using standard_value = std::variant<std::monostate, bool, std::int32_t, std::int64_t, double,
		std::string, std::vector<std::byte>, std::vector<std::string>>;

	class standard_library
	{
	public:
		explicit standard_library(std::ostream &output) : _output(output) {}
		standard_value invoke(standard_function function, std::span<const standard_value> arguments);

	private:
		std::ostream &_output;
		tcp_network _tcp;
	};
}
