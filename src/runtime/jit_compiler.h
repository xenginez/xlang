#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

#include "common/global.h"

namespace x
{
	class module;
	std::vector<std::byte> emit_native_object(const module &source);

	enum class jit_status : std::int32_t
	{
		success,
		uninitialized_local,
		operand_type,
		value_type,
		overflow,
		division_by_zero,
		remainder_by_zero,
		bad_shift,
		stack_limit
	};

	using jit_function = jit_status (*)(const std::uint64_t *arguments, std::uint64_t *result);
	inline constexpr std::uint64_t jit_integer_tag = std::uint64_t{1} << 32;
	inline constexpr std::uint64_t jit_boolean_tag = std::uint64_t{2} << 32;
	inline constexpr std::size_t jit_instruction_limit = 4096;

	struct jit_instruction
	{
		std::uint32_t offset;
		bytecode_t opcode;
		std::uint32_t operand;
	};

	class jit_compiler
	{
	public:
		jit_compiler();
		~jit_compiler();
		jit_compiler(const jit_compiler &) = delete;
		jit_compiler &operator=(const jit_compiler &) = delete;

		jit_function compile(std::uint32_t id, std::span<const jit_instruction> instructions,
			std::uint32_t locals, std::span<const basetype_t> parameters, basetype_t result);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
