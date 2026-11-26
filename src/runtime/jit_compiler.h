#pragma once

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "common/global.h"
#include "common/compile_target.h"

namespace x
{
	class module;
	compile_target select_compile_target(std::string_view triple);
	std::vector<std::byte> emit_native_object(const module &source, std::string_view triple = {}, bool with_vm = false);

	enum class jit_status : std::int32_t
	{
		success,
		uninitialized_local,
		uninitialized_global,
		const_global,
		operand_type,
		value_type,
		overflow,
		division_by_zero,
		remainder_by_zero,
		bad_shift,
		stack_limit,
		float16_overflow,
		float32_overflow,
		float64_overflow,
		wide_shift,
		string_limit,
		output_limit,
		output_error,
		negative_array_length,
		array_limit,
		array_bounds,
		tuple_limit,
		tuple_bounds,
		uninitialized_array_element,
		comparison_limit,
		closure_limit,
		indirect_target,
		object_limit,
		null_object,
		null_receiver,
		uninitialized_field,
		const_field,
		object_cast,
		method_target,
		language_exception,
		cleanup_continuation,
		enum_member,
		task_limit,
		task_deadlock,
		task_type,
		self_await,
		negative_sleep,
		unobserved_task_exception,
		generator_type,
		generator_busy,
		generator_yield,
		generator_close,
		integer_overflow_base = 0x100
	};

	struct jit_value
	{
		std::uint64_t bits;
		std::uint64_t type;
	};
	static_assert(sizeof(jit_value) == 2 * sizeof(std::uint64_t));

	struct jit_string_view
	{
		static constexpr auto borrowed = static_cast<std::uint64_t>(-1);
		std::uint64_t size;
		const char *data;
		std::uint64_t references = borrowed;
		const void *origin = nullptr;
	};

	inline constexpr std::uint64_t jit_array_type_base = 0x10000;
	inline constexpr std::uint64_t jit_tuple_type_base = 0x10000000;
	inline constexpr std::uint64_t jit_closure_type_base = 0x20000000;
	inline constexpr std::uint64_t jit_object_type_base = 0x30000000;
	inline constexpr std::uint64_t jit_enum_type_base = 0x40000000;
	inline constexpr std::uint64_t jit_task_type_base = 0x50000000;
	inline constexpr std::uint64_t jit_generator_type_base = 0x60000000;

	struct jit_aggregate_view
	{
		std::uint64_t size;
		jit_value *data;
		std::uint64_t references = jit_string_view::borrowed;
		std::uint64_t metadata; // Array element tag or closure target index.
		std::uint64_t modified = 0;
		const void *origin = nullptr;
	};
	static_assert(offsetof(jit_string_view, references) == offsetof(jit_aggregate_view, references));

	struct jit_allocation
	{
		jit_allocation *previous;
		jit_allocation *next;
		jit_allocation *pending_next;
		std::uint64_t type;
	};

	struct jit_memory_usage
	{
		std::uint64_t string_bytes = 0;
		std::uint64_t array_slots = 0;
		std::uint64_t tuple_slots = 0;
		std::uint64_t closure_slots = 0;
		std::uint64_t object_slots = 0;
		jit_allocation *allocations = nullptr;
		jit_allocation *pending_releases = nullptr;
		void *scheduler = nullptr;

		~jit_memory_usage()
		{
			while (allocations)
			{
				auto *current = allocations;
				allocations = current->next;
				std::free(current);
			}
		}
	};

	using jit_function = jit_status (*)(const jit_value *arguments, jit_value *result,
		std::uint32_t depth, std::uint32_t slots, jit_value *globals, jit_memory_usage *memory, std::string *output);
	struct embedded_native_entry
	{
		std::uint32_t index;
		jit_function invoke;
	};

	struct jit_entry
	{
		jit_function invoke = nullptr;
		std::vector<std::uint32_t> globals;
		bool schedules_tasks = false;
	};
	inline constexpr std::size_t jit_instruction_limit = 4096;
	inline constexpr std::uint32_t native_frame_limit = 128;
	inline constexpr std::uint32_t native_slot_limit = 32 * 1024;

	struct jit_instruction
	{
		std::uint32_t offset;
		bytecode_t opcode;
		std::uint32_t operand;
		std::uint32_t extra;
		std::uint64_t literal;
	};

	class jit_engine
	{
	public:
		virtual ~jit_engine() = default;
		virtual jit_entry compile(const module &source, std::uint32_t id) = 0;
		virtual std::unique_ptr<jit_engine> fresh() const = 0;
	};

	class jit_compiler final : public jit_engine
	{
	public:
		jit_compiler();
		~jit_compiler() override;
		jit_compiler(const jit_compiler &) = delete;
		jit_compiler &operator=(const jit_compiler &) = delete;

		jit_entry compile(const module &source, std::uint32_t id) override;
		std::unique_ptr<jit_engine> fresh() const override { return std::make_unique<jit_compiler>(); }

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
