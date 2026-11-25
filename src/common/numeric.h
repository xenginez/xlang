#pragma once

#include <cstdint>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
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

	struct floating_format
	{
		basetype_t type;
		std::string_view name;
		unsigned precision;
		int subnormal_exponent;
		double max_value;
	};

	inline constexpr floating_format floating_formats[] = {
		{basetype_t::float16_, "float16", 11, -24, 65504.0},
		{basetype_t::float32_, "float32", 24, -149, 0x1.fffffep127},
		{basetype_t::float64_, "float64", 53, -1074, std::numeric_limits<double>::max()},
	};

	constexpr const floating_format *floating_format_of(basetype_t type)
	{
		for (const auto &format : floating_formats)
			if (format.type == type)
				return &format;
		return nullptr;
	}

	constexpr bool foreign_scalar(basetype_t type)
	{
		return integer_format_of(type) || type == basetype_t::bool_ || type == basetype_t::string_ ||
			type == basetype_t::float32_ || type == basetype_t::float64_ || type == basetype_t::cptr_;
	}

	constexpr bool foreign_struct_field(basetype_t type)
	{
		return type != basetype_t::string_ && foreign_scalar(type);
	}

	inline constexpr std::size_t max_foreign_layout_nodes = 4096;

	inline std::optional<double> round_floating(const floating_format &format, double value)
	{
		if (!std::isfinite(value))
			return {};
		if (format.type == basetype_t::float64_ || value == 0.0)
			return value;

		// Round on the destination's binary grid, including subnormals.
		int exponent;
		std::frexp(value, &exponent);
		const auto step = std::ldexp(1.0, std::max(format.subnormal_exponent,
			exponent - static_cast<int>(format.precision)));
		const auto scaled = std::abs(value) / step;
		auto mantissa = std::floor(scaled);
		const auto fraction = scaled - mantissa;
		if (fraction > 0.5 || (fraction == 0.5 && std::fmod(mantissa, 2.0) != 0.0))
			++mantissa;
		const auto rounded = mantissa * step;
		if (rounded > format.max_value)
			return {};
		return std::copysign(rounded, value);
	}

	inline double integer_to_floating(const floating_format &format, std::uint64_t magnitude, bool negative)
	{
		const auto width = static_cast<unsigned>(std::bit_width(magnitude));
		if (width <= format.precision)
			return negative ? -static_cast<double>(magnitude) : static_cast<double>(magnitude);
		const auto shift = width - format.precision;
		const auto midpoint = std::uint64_t{1} << (shift - 1);
		auto mantissa = magnitude >> shift;
		const auto remainder = magnitude & ((midpoint << 1) - 1);
		if (remainder > midpoint || (remainder == midpoint && (mantissa & 1)))
			++mantissa;
		const auto rounded = std::ldexp(static_cast<double>(mantissa), shift);
		return negative ? -rounded : rounded;
	}

	enum class numeric_operation : std::uint32_t
	{
		add, subtract, multiply, divide, remainder,
		and_bits, or_bits, xor_bits, shift_left, shift_right,
		less, less_equal, greater, greater_equal,
		negate, complement
	};
}
