#pragma once

#include <cstdint>
#include <limits>
#include <string_view>

#include "global.h"

namespace x
{
	struct integer_format
	{
		basetype_t type;
		std::string_view name;
		unsigned bits;
		bool is_signed;

		constexpr std::uint64_t mask() const
		{
			return std::numeric_limits<std::uint64_t>::max() >> (64 - bits);
		}

		constexpr std::uint64_t max_magnitude(bool negative) const
		{
			if (!is_signed)
				return negative ? 0 : mask();
			return (std::uint64_t{1} << (bits - 1)) - !negative;
		}
	};

	inline constexpr integer_format integer_formats[] = {
		{basetype_t::byte_, "byte", 8, false},
		{basetype_t::int8_, "int8", 8, true},
		{basetype_t::int16_, "int16", 16, true},
		{basetype_t::int32_, "int32", 32, true},
		{basetype_t::int64_, "int64", 64, true},
		{basetype_t::uint8_, "uint8", 8, false},
		{basetype_t::uint16_, "uint16", 16, false},
		{basetype_t::uint32_, "uint32", 32, false},
		{basetype_t::uint64_, "uint64", 64, false},
	};

	constexpr const integer_format *integer_format_of(basetype_t type)
	{
		for (const auto &format : integer_formats)
			if (format.type == type)
				return &format;
		return nullptr;
	}

	enum class integer_operation : std::uint32_t
	{
		add, subtract, multiply, divide, remainder,
		and_bits, or_bits, xor_bits, shift_left, shift_right,
		less, less_equal, greater, greater_equal,
		negate, complement
	};
}
