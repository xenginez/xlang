#pragma once

#include <span>
#include <string_view>

namespace x
{
	using native_function = void (*)();

	struct static_foreign_symbol
	{
		std::string_view library;
		std::string_view symbol;
		native_function address;
	};

	std::span<const static_foreign_symbol> static_foreign_symbols();
}
