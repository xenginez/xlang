#include "runtime/static_foreign.h"

#include <cstdint>

extern "C" double mix(std::int32_t, float, double, std::uint64_t, std::int16_t, std::uint8_t);
extern "C" std::int8_t narrow();
extern "C" void record_value(std::int32_t);
extern "C" std::int32_t read_value();
extern "C" const char *echo_text(const char *);

std::span<const x::static_foreign_symbol> x::static_foreign_symbols()
{
	static const static_foreign_symbol symbols[] = {
		{"math", "mix", reinterpret_cast<native_function>(mix)},
		{"math", "narrow", reinterpret_cast<native_function>(narrow)},
		{"math", "record_value", reinterpret_cast<native_function>(record_value)},
		{"math", "read_value", reinterpret_cast<native_function>(read_value)},
		{"math", "echo_text", reinterpret_cast<native_function>(echo_text)},
	};
	return symbols;
}
