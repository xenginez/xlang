#include "bytecode.h"

#include <stdexcept>

#include "module.h"

namespace
{
	using opcode = x::bytecode_t;
	using x::module;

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
	switch (op)
	{
	case opcode::ldc_wide_integer_: case opcode::ldc_floating_:
	{
		const auto type = read_u32(code, offset);
		std::uint64_t bits;
		offset += module::read_u64(code, offset, bits);
		return {op, type, 0, bits};
	}
	case opcode::newclosure_: case opcode::spawn_task_:
		return {op, read_u32(code, offset), read_u32(code, offset)};
	case opcode::ldc_i32_: case opcode::ldc_str_:
	case opcode::ldloc_: case opcode::stloc_: case opcode::ldarg_: case opcode::starg_:
	case opcode::ldglobal_: case opcode::stglobal_:
	case opcode::jmp_: case opcode::jz_: case opcode::call_: case opcode::callvirt_: case opcode::callnative_:
	case opcode::callinterface_:
	case opcode::newarr_: case opcode::cast_: case opcode::newobj_: case opcode::ldfield_: case opcode::stfield_:
	case opcode::isinst_: case opcode::trycast_:
	case opcode::dynamic_cast_: case opcode::dynamic_is_: case opcode::dynamic_as_:
	case opcode::ld_dynamic_field_: case opcode::st_dynamic_field_:
	case opcode::newtuple_: case opcode::ldtuple_:
	case opcode::call_indirect_:
	case opcode::sleep_task_: case opcode::read_text_task_: case opcode::write_text_task_:
	case opcode::wide_integer_binary_: case opcode::wide_integer_unary_: case opcode::convert_integer_:
	case opcode::floating_binary_: case opcode::convert_floating_:
	case opcode::enter_catch_: case opcode::enter_cleanup_: case opcode::call_cleanup_: case opcode::exception_matches_:
		return {op, read_u32(code, offset)};
	case opcode::ret_: case opcode::halt_: case opcode::ldc_true_: case opcode::ldc_false_: case opcode::ldc_null_:
	case opcode::add_i32_: case opcode::sub_i32_: case opcode::mul_i32_:
	case opcode::div_i32_: case opcode::mod_i32_: case opcode::neg_i32_:
	case opcode::and_: case opcode::or_: case opcode::xor_: case opcode::not_:
	case opcode::shl_: case opcode::shr_:
	case opcode::concat_str_:
	case opcode::throw_: case opcode::leave_handler_: case opcode::ret_cleanup_:
	case opcode::floating_negate_:
	case opcode::typeof_:
	case opcode::await_task_: case opcode::yield_task_:
	case opcode::eq_: case opcode::ne_: case opcode::lt_: case opcode::le_: case opcode::gt_: case opcode::ge_:
	case opcode::arrlen_: case opcode::ldelem_: case opcode::stelem_: case opcode::conv_i32_:
		return {op};
	default:
		throw std::runtime_error("unsupported bytecode instruction");
	}
}
