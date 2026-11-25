#include "bytecode.h"

#include <algorithm>
#include <bit>
#include <format>
#include <stdexcept>

#include "module.h"

const x::module::type_section::class_type &x::class_type(const module &mod, std::uint32_t index)
{
	if (index < mod._type.entries.size())
		if (const auto *type = std::get_if<module::type_section::class_type>(&mod._type.entries[index].info))
			return *type;
	throw std::runtime_error("invalid class type index");
}

const x::module::type_section::interface_type &x::interface_type(const module &mod, std::uint32_t index)
{
	if (index < mod._type.entries.size())
		if (const auto *type = std::get_if<module::type_section::interface_type>(&mod._type.entries[index].info))
			return *type;
	throw std::runtime_error("invalid interface type index");
}

bool x::class_is_a(const module &mod, std::uint32_t actual, std::uint32_t expected)
{
	for (std::uint32_t depth = 0; actual != no_module_index; ++depth)
	{
		if (depth >= max_inheritance_depth)
			throw std::runtime_error("invalid class inheritance chain");
		if (actual == expected)
			return true;
		const auto &layout = class_type(mod, actual);
		if (std::ranges::find(layout.interface_indices, expected) != layout.interface_indices.end())
			return true;
		actual = layout.base_index;
	}
	return false;
}

std::span<const std::uint32_t> x::class_table(const module &mod, std::uint32_t index)
{
	const auto table_index = class_type(mod, index).vtable;
	if (table_index == no_module_index)
		return {};
	if (table_index >= mod._vtable.entries.size() || mod._vtable.entries[table_index].type_index != index)
		throw std::runtime_error("invalid class virtual table");
	return mod._vtable.entries[table_index].function_indices;
}

std::span<const std::uint32_t> x::virtual_table(const module &mod, std::uint32_t index)
{
	const auto table = class_table(mod, index);
	auto size = table.size();
	for (const auto contract : class_type(mod, index).interface_indices)
	{
		const auto methods = interface_type(mod, contract).function_indices.size();
		if (methods > size)
			throw std::runtime_error("invalid interface dispatch table");
		size -= methods;
	}
	return table.first(size);
}

namespace
{
	using opcode = x::bytecode_t;
	using x::module;

	enum class operand_layout { none, word, two_words, word_and_bits };

	struct opcode_info
	{
		std::string_view name;
		operand_layout layout;
	};

	opcode_info describe(opcode op)
	{
#define OPCODE(name, layout) case opcode::name##_: return {#name, operand_layout::layout};
		switch (op)
		{
		OPCODE(ret, none)
		OPCODE(halt, none)
		OPCODE(ldc_true, none)
		OPCODE(ldc_false, none)
		OPCODE(ldc_null, none)
		OPCODE(add_i32, none)
		OPCODE(sub_i32, none)
		OPCODE(mul_i32, none)
		OPCODE(div_i32, none)
		OPCODE(mod_i32, none)
		OPCODE(neg_i32, none)
		OPCODE(and, none)
		OPCODE(or, none)
		OPCODE(xor, none)
		OPCODE(not, none)
		OPCODE(shl, none)
		OPCODE(shr, none)
		OPCODE(concat_str, none)
		OPCODE(throw, none)
		OPCODE(leave_handler, none)
		OPCODE(ret_cleanup, none)
		OPCODE(floating_negate, none)
		OPCODE(typeof, none)
		OPCODE(stringify, none)
		OPCODE(await_task, none)
		OPCODE(await_typed_task, word)
		OPCODE(yield_task, none)
		OPCODE(next_generator, none)
		OPCODE(generator_current, none)
		OPCODE(close_generator, none)
		OPCODE(eq, none)
		OPCODE(ne, none)
		OPCODE(lt, none)
		OPCODE(le, none)
		OPCODE(gt, none)
		OPCODE(ge, none)
		OPCODE(arrlen, none)
		OPCODE(ldelem, none)
		OPCODE(stelem, none)
		OPCODE(conv_i32, none)
		OPCODE(ldc_i32, word)
		OPCODE(ldc_str, word)
		OPCODE(ldloc, word)
		OPCODE(stloc, word)
		OPCODE(ldarg, word)
		OPCODE(starg, word)
		OPCODE(ldglobal, word)
		OPCODE(stglobal, word)
		OPCODE(jmp, word)
		OPCODE(jz, word)
		OPCODE(call, word)
		OPCODE(callvirt, word)
		OPCODE(callnative, word)
		OPCODE(callinterface, word)
		OPCODE(newarr, word)
		OPCODE(cast, word)
		OPCODE(newobj, word)
		OPCODE(ldfield, word)
		OPCODE(stfield, word)
		OPCODE(isinst, word)
		OPCODE(trycast, word)
		OPCODE(dynamic_cast, word)
		OPCODE(dynamic_is, word)
		OPCODE(dynamic_as, word)
		OPCODE(ld_dynamic_field, word)
		OPCODE(st_dynamic_field, word)
		OPCODE(newtuple, word)
		OPCODE(ldtuple, word)
		OPCODE(call_indirect, word)
		OPCODE(sleep_task, word)
		OPCODE(read_text_task, word)
		OPCODE(write_text_task, word)
		OPCODE(wide_integer_binary, word)
		OPCODE(wide_integer_unary, word)
		OPCODE(convert_integer, word)
		OPCODE(floating_binary, word)
		OPCODE(convert_floating, word)
		OPCODE(enter_catch, word)
		OPCODE(enter_cleanup, word)
		OPCODE(call_cleanup, word)
		OPCODE(exception_matches, word)
		OPCODE(yield_generator, word)
		OPCODE(newclosure, two_words)
		OPCODE(spawn_task, two_words)
		OPCODE(new_generator, two_words)
		OPCODE(new_async_generator, two_words)
		OPCODE(spawn_method, two_words)
		OPCODE(call_std, two_words)
		OPCODE(ldc_wide_integer, word_and_bits)
		OPCODE(ldc_floating, word_and_bits)
		default: throw std::runtime_error("unsupported bytecode instruction");
		}
#undef OPCODE
	}

	std::uint32_t read_u32(const std::vector<std::byte> &code, int &offset)
	{
		std::uint32_t word;
		offset += module::read_u32(code, offset, word);
		return word;
	}
}

x::decoded_instruction x::decode_instruction(const std::vector<std::byte> &code, int &offset)
{
	std::uint8_t byte;
	offset += module::read_u8(code, offset, byte);
	const auto op = static_cast<opcode>(byte);
	switch (describe(op).layout)
	{
	case operand_layout::none:
		return {op};
	case operand_layout::word:
		return {op, read_u32(code, offset)};
	case operand_layout::two_words:
		return {op, read_u32(code, offset), read_u32(code, offset)};
	case operand_layout::word_and_bits:
	{
		const auto type = read_u32(code, offset);
		std::uint64_t bits;
		offset += module::read_u64(code, offset, bits);
		return {op, type, 0, bits};
	}
	}
	throw std::logic_error("invalid bytecode operand layout");
}

std::string x::format_instruction(const decoded_instruction &instruction)
{
	const auto [name, layout] = describe(instruction.op);
	switch (layout)
	{
	case operand_layout::none:
		return std::string(name);
	case operand_layout::word:
		if (instruction.op == opcode::ldc_i32_)
			return std::format("{} {}", name, std::bit_cast<std::int32_t>(instruction.operand));
		return std::format("{} {}", name, instruction.operand);
	case operand_layout::two_words:
		return std::format("{} {}, {}", name, instruction.operand, instruction.extra);
	case operand_layout::word_and_bits:
		if (instruction.op == opcode::ldc_floating_)
			return std::format("{} {}, {}", name, instruction.operand, std::bit_cast<double>(instruction.literal));
		return std::format("{} {}, 0x{:016x}", name, instruction.operand, instruction.literal);
	}
	throw std::logic_error("invalid bytecode operand layout");
}
