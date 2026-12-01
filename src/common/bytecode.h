#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <cstddef>

#include "global.h"

namespace x
{
	inline constexpr std::int32_t module_version = 1;
	inline constexpr std::uint32_t no_module_index = UINT32_MAX;
	inline constexpr std::uint32_t max_inheritance_depth = 128;
	inline constexpr std::string_view entry_section_name = "entry";
	inline constexpr std::string_view module_initializer_section_name = "module_initializer";
	inline constexpr std::string_view worker_initializer_section_name = "worker_initializer";
	inline constexpr std::string_view function_exports_section_name = "function_exports";
	inline constexpr std::string_view global_exports_section_name = "global_exports";
	inline constexpr std::string_view type_alias_exports_section_name = "type_alias_exports";
	inline constexpr std::string_view enum_contracts_section_name = "enum_contracts";
	inline constexpr std::string_view object_contracts_section_name = "object_contracts";
	inline constexpr std::string_view abstract_classes_section_name = "abstract_classes";
	inline constexpr std::string_view public_fields_section_name = "public_fields";
	inline constexpr std::string_view foreign_functions_section_name = "foreign_functions";
	inline constexpr std::string_view static_foreign_functions_section_name = "static_foreign_functions";
	inline constexpr std::string_view foreign_variadic_section_name = "foreign_variadic";
	inline constexpr std::string_view foreign_threaded_section_name = "foreign_threaded";
	inline constexpr std::string_view function_names_section_name = "function_names";
	inline constexpr std::string_view source_locations_section_name = "source_locations";
	inline constexpr std::string_view debug_names_section_name = "debug_function_names";
	inline constexpr std::string_view debug_slots_section_name = "debug_variable_names";

	inline bool valid_static_library_name(std::string_view name)
	{
		return !name.empty() && name.find_first_not_of(
			"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string_view::npos;
	}

	// Version 1 has a one-byte opcode followed by a little-endian u32
	// when an operand is present. Jump targets are byte offsets in the function,
	// including the initial u32 local-slot count.
	inline constexpr int bytecode_header_size = sizeof(std::uint32_t);
	struct decoded_instruction
	{
		bytecode_t op;
		std::uint32_t operand = 0;
		std::uint32_t extra = 0;
		std::uint64_t literal = 0;
	};
	decoded_instruction decode_instruction(const std::vector<std::byte> &code, int &offset);
	std::string format_instruction(const decoded_instruction &instruction);

	enum class builtin_function : std::uint32_t
	{
		println = 0,
	};
	inline constexpr std::string_view println_name = "std.io.println";
	inline constexpr std::string_view array_length_name = "len";
	inline constexpr std::string_view typeof_name = "typeof";
	inline constexpr std::string_view sleep_name = "std.async.sleep";
	inline constexpr std::string_view read_text_name = "std.async.readText";
	inline constexpr std::string_view write_text_name = "std.async.writeText";
}
