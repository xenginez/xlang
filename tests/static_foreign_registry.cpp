#include "runtime/static_foreign.h"

#include <cstdint>

extern "C" double mix(std::int32_t, float, double, std::uint64_t, std::int16_t, std::uint8_t);
extern "C" std::int8_t narrow();
extern "C" void record_value(std::int32_t);
extern "C" std::int32_t read_value();
extern "C" const char *echo_text(const char *);
extern "C" std::int32_t edit_bytes(std::uint8_t *, std::uint8_t *, std::int32_t);
struct measurement
{
	std::uint8_t tag;
	double number;
	std::int16_t change;
	std::uint8_t valid;
};
extern "C" measurement update_measurement(measurement, std::int32_t);
struct pair
{
	std::int16_t left;
	float right;
};
struct nested_measurement
{
	std::uint8_t tag;
	measurement sample;
	pair first;
	pair second;
};
extern "C" nested_measurement update_nested(nested_measurement);
extern "C" void *new_opaque(std::int32_t);
extern "C" std::int32_t read_opaque(const void *);
extern "C" void free_opaque(void *);
struct pointer_box { void *value; std::uint8_t tag; };
extern "C" pointer_box echo_pointer_box(pointer_box);
extern "C" double sum_variadic(std::int32_t, ...);
extern "C" std::int8_t invoke_small(std::int8_t (*)(std::int16_t, void *, const char *));
extern "C" nested_measurement invoke_nested(nested_measurement, nested_measurement (*)(nested_measurement));
extern "C" std::int32_t invoke_then_write(std::int32_t (*)(std::int32_t), std::uint8_t *);
extern "C" void store_callback(std::int32_t (*)(std::int32_t));
extern "C" std::int32_t invoke_stored(std::int32_t);
extern "C" std::int32_t notify_on_thread(void (*)(std::int32_t, const char *), std::int32_t);
extern "C" void *start_result_on_thread(std::int32_t (*)(std::int32_t, const void *), std::int32_t);
extern "C" std::int32_t finish_result_on_thread(void *);
extern "C" std::int32_t call_result_on_thread(std::int32_t (*)(std::int32_t, const void *), std::int32_t);

std::span<const x::static_foreign_symbol> x::static_foreign_symbols()
{
	static const static_foreign_symbol symbols[] = {
		{"math", "mix", reinterpret_cast<native_function>(mix)},
		{"math", "narrow", reinterpret_cast<native_function>(narrow)},
		{"math", "record_value", reinterpret_cast<native_function>(record_value)},
		{"math", "read_value", reinterpret_cast<native_function>(read_value)},
		{"math", "echo_text", reinterpret_cast<native_function>(echo_text)},
		{"math", "edit_bytes", reinterpret_cast<native_function>(edit_bytes)},
		{"math", "update_measurement", reinterpret_cast<native_function>(update_measurement)},
		{"math", "update_nested", reinterpret_cast<native_function>(update_nested)},
		{"math", "new_opaque", reinterpret_cast<native_function>(new_opaque)},
		{"math", "read_opaque", reinterpret_cast<native_function>(read_opaque)},
		{"math", "free_opaque", reinterpret_cast<native_function>(free_opaque)},
		{"math", "echo_pointer_box", reinterpret_cast<native_function>(echo_pointer_box)},
		{"math", "sum_variadic", reinterpret_cast<native_function>(sum_variadic)},
		{"math", "invoke_small", reinterpret_cast<native_function>(invoke_small)},
		{"math", "invoke_nested", reinterpret_cast<native_function>(invoke_nested)},
		{"math", "invoke_then_write", reinterpret_cast<native_function>(invoke_then_write)},
		{"math", "store_callback", reinterpret_cast<native_function>(store_callback)},
		{"math", "invoke_stored", reinterpret_cast<native_function>(invoke_stored)},
		{"math", "notify_on_thread", reinterpret_cast<native_function>(notify_on_thread)},
		{"math", "start_result_on_thread", reinterpret_cast<native_function>(start_result_on_thread)},
		{"math", "finish_result_on_thread", reinterpret_cast<native_function>(finish_result_on_thread)},
		{"math", "call_result_on_thread", reinterpret_cast<native_function>(call_result_on_thread)},
	};
	return symbols;
}
