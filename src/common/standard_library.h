#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace x
{
	enum class standard_type { void_, bool_, int32_, int64_, float64_, string_, bytes, strings };

	enum class standard_function : std::uint32_t
	{
		print, println, read_line, to_bytes, from_bytes, sqrt, pow, floor, ceil, round, exp, log,
		regex_matches, regex_search, regex_replace,
	};

	struct standard_signature
	{
		std::string_view name;
		standard_type result;
		std::array<standard_type, 3> parameters;

		std::span<const standard_type> arguments() const
		{
			std::size_t count = 0;
			while (count < parameters.size() && parameters[count] != standard_type::void_)
				++count;
			return std::span(parameters).first(count);
		}
	};

	// Keep the ordering stable because modules encode these indices.
	inline constexpr standard_signature standard_functions[] = {
		{"print", standard_type::void_, {standard_type::string_}},
		{"println", standard_type::void_, {standard_type::string_}},
		{"readLine", standard_type::string_, {}},
		{"toBytes", standard_type::bytes, {standard_type::string_}},
		{"fromBytes", standard_type::string_, {standard_type::bytes}},
		{"sqrt", standard_type::float64_, {standard_type::float64_}},
		{"pow", standard_type::float64_, {standard_type::float64_, standard_type::float64_}},
		{"floor", standard_type::float64_, {standard_type::float64_}},
		{"ceil", standard_type::float64_, {standard_type::float64_}},
		{"round", standard_type::float64_, {standard_type::float64_}},
		{"exp", standard_type::float64_, {standard_type::float64_}},
		{"log", standard_type::float64_, {standard_type::float64_}},
		{"regexMatches", standard_type::bool_, {standard_type::string_, standard_type::string_}},
		{"regexSearch", standard_type::int32_, {standard_type::string_, standard_type::string_}},
		{"regexReplace", standard_type::string_, {standard_type::string_, standard_type::string_, standard_type::string_}},
	};

	inline constexpr std::string_view standard_intrinsic_prefix = "std.internal.";
}
