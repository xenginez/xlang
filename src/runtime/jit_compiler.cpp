#include "jit_compiler.h"

#include <stdexcept>

#if defined(XLANG_ENABLE_JIT) || defined(XLANG_ENABLE_AOT)
#include "native_tasks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Error.h>
#include <llvm-c/ExecutionEngine.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include "common/bytecode.h"
#include "common/module_interface.h"
#include "common/numeric.h"
#include "common/standard_library.h"

namespace
{
	using namespace x;
	using op = bytecode_t;
	constexpr auto optimization_pipeline = "function(sroa,instcombine<max-iterations=8>,simplifycfg)";
	constexpr std::size_t native_aggregate_slot_limit = 1024 * 1024;

	constexpr basetype_t native_array_type(std::uint32_t index)
	{
		return static_cast<basetype_t>(jit_array_type_base + index);
	}

	constexpr bool is_native_array(basetype_t type)
	{
		const auto tag = static_cast<std::uint32_t>(type);
		return tag >= jit_array_type_base && tag < jit_tuple_type_base;
	}

	constexpr basetype_t native_tuple_type(std::uint32_t index)
	{
		return static_cast<basetype_t>(jit_tuple_type_base + index);
	}

	constexpr bool is_native_tuple(basetype_t type)
	{
		const auto tag = static_cast<std::uint32_t>(type);
		return tag >= jit_tuple_type_base && tag < jit_closure_type_base;
	}

	constexpr basetype_t native_closure_type(std::uint32_t index)
	{
		return static_cast<basetype_t>(jit_closure_type_base + index);
	}

	constexpr basetype_t native_object_type(std::uint32_t index)
	{
		return static_cast<basetype_t>(jit_object_type_base + index);
	}

	constexpr bool is_native_object(basetype_t type)
	{
		const auto tag = static_cast<std::uint32_t>(type);
		return tag >= jit_object_type_base && tag < jit_enum_type_base;
	}

	constexpr basetype_t native_enum_type(std::uint32_t index)
	{
		return static_cast<basetype_t>(jit_enum_type_base + index);
	}

	struct stack_effect
	{
		int pop;
		int push;
	};

	struct call_target
	{
		LLVMValueRef function = nullptr;
		int parameters = 0;
		basetype_t result = basetype_t::void_;
		std::span<const basetype_t> parameter_types;
	};

	struct global_slot
	{
		LLVMValueRef address = nullptr;
		basetype_t type = basetype_t::void_;
		bool is_mutable = false;
		std::uint32_t argument = no_module_index;
	};

	bool supported_float(std::uint32_t type)
	{
		return type == static_cast<std::uint32_t>(basetype_t::float32_) ||
			type == static_cast<std::uint32_t>(basetype_t::float64_) ||
			type == static_cast<std::uint32_t>(basetype_t::float16_);
	}

	std::optional<bool> output_newline(const jit_instruction &inst)
	{
		if (inst.opcode == op::callnative_ && inst.operand == static_cast<std::uint32_t>(builtin_function::println))
			return true;
		if (inst.opcode == op::call_std_ && inst.extra == no_module_index)
		{
			if (inst.operand == static_cast<std::uint32_t>(standard_function::print))
				return false;
			if (inst.operand == static_cast<std::uint32_t>(standard_function::println))
				return true;
		}
		return {};
	}

	struct math_function
	{
		const char *symbol;
		void *host;
		int arguments;
		bool checked;
	};
	using unary_math = double (*)(double);
	using binary_math = double (*)(double, double);
	const math_function math_functions[] = {
		{"sqrt", reinterpret_cast<void *>(static_cast<unary_math>(&std::sqrt)), 1, true},
		{"pow", reinterpret_cast<void *>(static_cast<binary_math>(&std::pow)), 2, true},
		{"floor", reinterpret_cast<void *>(static_cast<unary_math>(&std::floor)), 1, false},
		{"ceil", reinterpret_cast<void *>(static_cast<unary_math>(&std::ceil)), 1, false},
		{"round", reinterpret_cast<void *>(static_cast<unary_math>(&std::round)), 1, false},
		{"exp", reinterpret_cast<void *>(static_cast<unary_math>(&std::exp)), 1, true},
		{"log", reinterpret_cast<void *>(static_cast<unary_math>(&std::log)), 1, true},
	};
	static_assert(std::size(math_functions) == static_cast<unsigned>(standard_function::log) -
		static_cast<unsigned>(standard_function::sqrt) + 1);

	std::optional<std::size_t> math_index(const jit_instruction &inst)
	{
		const auto first = static_cast<std::uint32_t>(standard_function::sqrt);
		if (inst.opcode == op::call_std_ && inst.extra == no_module_index && inst.operand >= first &&
			inst.operand - first < std::size(math_functions)) return inst.operand - first;
		return {};
	}

	std::optional<stack_effect> effect(const jit_instruction &inst, basetype_t result,
		std::span<const call_target> calls, std::span<const global_slot> globals)
	{
		switch (inst.opcode)
		{
		case op::ldc_i32_: case op::ldc_true_: case op::ldc_false_: case op::ldloc_: case op::ldarg_: case op::ldc_str_:
		case op::ldc_null_: case op::newobj_:
			return stack_effect{0, 1};
		case op::ldc_floating_:
			return supported_float(inst.operand) ? std::optional(stack_effect{0, 1}) : std::nullopt;
		case op::ldc_wide_integer_:
			return integer_format_of(static_cast<basetype_t>(inst.operand)) &&
				inst.operand != static_cast<std::uint32_t>(basetype_t::int32_)
				? std::optional(stack_effect{0, 1}) : std::nullopt;
		case op::convert_floating_:
			return supported_float(inst.operand) ? std::optional(stack_effect{1, 1}) : std::nullopt;
		case op::convert_integer_:
			return integer_format_of(static_cast<basetype_t>(inst.operand))
				? std::optional(stack_effect{1, 1}) : std::nullopt;
		case op::floating_negate_: case op::wide_integer_unary_: return stack_effect{1, 1};
		case op::floating_binary_: case op::wide_integer_binary_: return stack_effect{2, 1};
		case op::stloc_: case op::starg_: case op::jz_: case op::pop_:
			return stack_effect{1, 0};
		case op::dup_: return stack_effect{1, 2};
		case op::dup2_: return stack_effect{2, 4};
		case op::swap_: return stack_effect{2, 2};
		case op::newarr_: case op::arrlen_: return stack_effect{1, 1};
		case op::newtuple_: return stack_effect{static_cast<int>(inst.extra), 1};
		case op::newclosure_: return stack_effect{static_cast<int>(inst.literal), 1};
		case op::call_indirect_: return stack_effect{static_cast<int>(inst.extra) + 1, static_cast<int>(inst.literal)};
		case op::spawn_task_: case op::spawn_method_: case op::new_generator_: case op::new_async_generator_:
			return stack_effect{static_cast<int>(inst.literal), 1};
		case op::next_generator_: case op::generator_current_: return stack_effect{1, 1};
		case op::yield_generator_: case op::close_generator_: return stack_effect{1, 0};
		case op::await_typed_task_: return stack_effect{1, static_cast<int>(inst.literal)};
		case op::sleep_task_: return stack_effect{1, 1};
		case op::yield_task_: return stack_effect{0, 0};
		case op::callvirt_: case op::callinterface_:
			return stack_effect{static_cast<int>(inst.extra), static_cast<int>(inst.literal)};
		case op::ldfield_: case op::cast_: case op::isinst_: case op::trycast_: return stack_effect{1, 1};
		case op::exception_matches_: case op::conv_i32_: return stack_effect{1, 1};
		case op::throw_: return stack_effect{1, 0};
		case op::enter_catch_: case op::enter_cleanup_: case op::leave_handler_:
		case op::call_cleanup_: case op::ret_cleanup_: return stack_effect{0, 0};
		case op::stfield_: return stack_effect{2, 0};
		case op::ldtuple_: return stack_effect{1, 1};
		case op::ldelem_: return stack_effect{2, 1};
		case op::stelem_: return stack_effect{3, 0};
		case op::jmp_: return stack_effect{0, 0};
		case op::ret_: return stack_effect{result == basetype_t::void_ ? 0 : 1, 0};
		case op::ldglobal_: case op::stglobal_:
			if (inst.operand < globals.size() && globals[inst.operand].type != basetype_t::void_)
				return inst.opcode == op::ldglobal_ ? stack_effect{0, 1} : stack_effect{1, 0};
			return {};
		case op::call_:
			if (inst.operand < calls.size() && calls[inst.operand].function)
				return stack_effect{calls[inst.operand].parameters, calls[inst.operand].result == basetype_t::void_ ? 0 : 1};
			return {};
		case op::call_std_: case op::callnative_:
			if (const auto math = math_index(inst)) return stack_effect{math_functions[*math].arguments, 1};
			return output_newline(inst) ? std::optional(stack_effect{1, 0}) : std::nullopt;
		case op::neg_i32_: case op::not_: return stack_effect{1, 1};
		case op::add_i32_: case op::sub_i32_: case op::mul_i32_: case op::div_i32_: case op::mod_i32_:
		case op::and_: case op::or_: case op::xor_: case op::shl_: case op::shr_:
		case op::eq_: case op::ne_: case op::lt_: case op::le_: case op::gt_: case op::ge_: case op::concat_str_:
			return stack_effect{2, 1};
		default: return {};
		}
	}

	std::size_t find_offset(std::span<const jit_instruction> instructions, std::uint32_t offset)
	{
		const auto target = std::lower_bound(instructions.begin(), instructions.end(), offset,
			[](const auto &instruction, auto offset) { return instruction.offset < offset; });
		return target != instructions.end() && target->offset == offset
			? static_cast<std::size_t>(target - instructions.begin()) : instructions.size();
	}

	struct stack_state
	{
		int depth = -1;
		int handler = -1;
		int cleanup = -1;
		bool operator==(const stack_state &) const = default;
	};

	struct cleanup_layout
	{
		int level = 0;
		int parent = -1;
		std::vector<std::size_t> resumes;
	};

	struct stack_layout
	{
		std::vector<stack_state> states;
		std::vector<cleanup_layout> cleanups;
		int max_depth = 0;
		int max_cleanup = 0;

		int cleanup_level(int index) const { return index < 0 ? 0 : cleanups[index].level; }
	};

	std::optional<stack_layout> analyze(std::span<const jit_instruction> instructions,
		std::uint32_t locals, std::size_t parameters, basetype_t result, std::span<const call_target> calls = {},
		std::span<const global_slot> globals = {})
	{
		constexpr std::size_t max_slots = 1024;
		if (instructions.empty() || instructions.size() > jit_instruction_limit || locals + parameters > max_slots)
			return {};
		for (const auto &inst : instructions)
		{
			if (!effect(inst, result, calls, globals))
				return {};
			if ((inst.opcode == op::ldloc_ || inst.opcode == op::stloc_) && inst.operand >= locals)
				return {};
			if ((inst.opcode == op::ldarg_ || inst.opcode == op::starg_) && inst.operand >= parameters)
				return {};
		}
		stack_layout layout{std::vector<stack_state>(instructions.size()), std::vector<cleanup_layout>(instructions.size())};
		std::vector<std::size_t> pending{0};
		layout.states[0].depth = 0;
		const auto merge = [&](std::size_t next, stack_state state) {
			if (next >= instructions.size())
				return false;
			if (layout.states[next].depth == -1)
			{
				layout.states[next] = state;
				layout.max_depth = std::max(layout.max_depth, state.depth);
				pending.push_back(next);
			}
			return layout.states[next] == state;
		};
		const auto enter_cleanup = [&](std::size_t destination, stack_state current) {
			if (destination >= instructions.size())
				return false;
			auto &cleanup = layout.cleanups[destination];
			if (cleanup.level == 0)
			{
				cleanup.parent = current.cleanup;
				cleanup.level = layout.cleanup_level(current.cleanup) + 1;
				layout.max_cleanup = std::max(layout.max_cleanup, cleanup.level);
			}
			else if (cleanup.parent != current.cleanup)
				return false;
			current.cleanup = static_cast<int>(destination);
			return merge(destination, current);
		};
		while (!pending.empty())
		{
			const auto index = pending.back();
			pending.pop_back();
			const auto &inst = instructions[index];
			const auto [pop, push] = *effect(inst, result, calls, globals);
			const auto before = layout.states[index];
			auto after = before;
			after.depth += push - pop;
			if (before.depth < pop)
				return {};
			if (before.handler >= 0 && (inst.opcode == op::throw_ || inst.opcode == op::call_ ||
				inst.opcode == op::call_indirect_ || inst.opcode == op::callvirt_ || inst.opcode == op::callinterface_ ||
				inst.opcode == op::await_typed_task_ || inst.opcode == op::next_generator_ ||
				inst.opcode == op::close_generator_ || math_index(inst)) &&
				before.depth - pop < layout.states[before.handler].depth)
				return {};
			switch (inst.opcode)
			{
			case op::ret_:
				if (before.depth != pop || before.handler >= 0 || before.cleanup >= 0)
					return {};
				continue;
			case op::throw_:
				continue;
			case op::jmp_: case op::jz_: case op::yield_generator_:
				if (!merge(find_offset(instructions, inst.operand), after))
					return {};
				if (inst.opcode == op::jmp_)
					continue;
				break;
			case op::enter_catch_:
			{
				auto caught = before;
				++caught.depth;
				if (!merge(find_offset(instructions, inst.operand), caught))
					return {};
				after.handler = static_cast<int>(index);
				break;
			}
			case op::enter_cleanup_:
				if (!enter_cleanup(find_offset(instructions, inst.operand), before))
					return {};
				after.handler = static_cast<int>(index);
				break;
			case op::leave_handler_:
				if (before.handler < 0 || layout.states[before.handler].cleanup != before.cleanup)
					return {};
				after.handler = layout.states[before.handler].handler;
				break;
			case op::call_cleanup_:
			{
				const auto target = find_offset(instructions, inst.operand);
				if (!enter_cleanup(target, before))
					return {};
				layout.cleanups[target].resumes.push_back(index + 1);
				break;
			}
			case op::ret_cleanup_:
				if (before.cleanup < 0 || layout.states[before.cleanup] != before)
					return {};
				continue;
			default: break;
			}
			if (!merge(index + 1, after) || locals + parameters + layout.max_depth + layout.max_cleanup > max_slots)
				return {};
		}
		return layout;
	}

	LLVMTypeRef native_abi(LLVMContextRef context)
	{
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto i32 = LLVMInt32TypeInContext(context);
		LLVMTypeRef parameters[] = {pointer, pointer, i32, i32, pointer, pointer, pointer};
		return LLVMFunctionType(i32, parameters, 7, false);
	}

	LLVMTypeRef slot_type(LLVMContextRef context)
	{
		const auto i64 = LLVMInt64TypeInContext(context);
		LLVMTypeRef fields[] = {i64, i64};
		return LLVMStructTypeInContext(context, fields, 2, false);
	}

	LLVMTypeRef memory_usage_type(LLVMContextRef context)
	{
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		LLVMTypeRef fields[] = {i64, i64, i64, i64, i64, pointer, pointer, pointer};
		return LLVMStructTypeInContext(context, fields, 8, false);
	}

	using native_methods = std::map<std::pair<op, std::uint32_t>, std::vector<std::pair<std::uint32_t, std::uint32_t>>>;

	struct native_field
	{
		basetype_t owner;
		basetype_t type;
		std::uint32_t offset;
		bool is_mutable;
	};

	struct native_support
	{
		LLVMTypeRef comparison_type;
		LLVMValueRef equals;
		std::vector<LLVMValueRef> literals;
		LLVMValueRef assign = nullptr;
		LLVMValueRef clean = nullptr;
		LLVMValueRef drain = nullptr;
		LLVMValueRef concat = nullptr;
		LLVMValueRef allocate = nullptr;
		LLVMValueRef deallocate = nullptr;
		LLVMValueRef copy = nullptr;
		LLVMValueRef allocate_owned = nullptr;
		LLVMValueRef release_arena = nullptr;
		LLVMValueRef print = nullptr;
		std::array<LLVMValueRef, std::size(math_functions)> math{};
		LLVMValueRef numeric_error = nullptr;
		LLVMTypeRef aggregate_descriptor = nullptr;
		LLVMValueRef make_aggregate = nullptr;
		LLVMValueRef tuple_equals = nullptr;
		std::vector<std::vector<basetype_t>> tuple_fields;
		std::map<std::uint32_t, std::vector<std::uint32_t>> closure_targets;
		std::uint32_t max_indirect_parameters = 0;
		LLVMValueRef class_matches = nullptr;
		LLVMValueRef empty_string = nullptr;
		std::map<std::uint32_t, std::vector<basetype_t>> object_fields;
		std::map<std::uint32_t, native_field> fields;
		native_methods methods;
		bool throws = false;
		std::map<std::uint32_t, std::span<const std::int32_t>> enum_values;
		LLVMValueRef run_tasks = nullptr;
		LLVMValueRef copy_task_slot = nullptr;
		LLVMValueRef spawn_task = nullptr;
		LLVMValueRef sleep_task = nullptr;
		LLVMValueRef await_task = nullptr;
		LLVMValueRef yield_task = nullptr;
		LLVMValueRef create_generator = nullptr;
		LLVMValueRef resume_generator = nullptr;
		LLVMValueRef generator_current = nullptr;
		LLVMValueRef yield_generator = nullptr;
	};

	class ir_function
	{
	public:
		ir_function(LLVMContextRef context, LLVMValueRef declaration, std::span<const jit_instruction> instructions,
			const stack_layout &layout, std::uint32_t locals, std::span<const basetype_t> parameters, basetype_t result,
			std::span<const call_target> calls, const native_support &strings,
			std::span<const global_slot> globals = {})
			: _context(context), _builder(LLVMCreateBuilderInContext(context), LLVMDisposeBuilder),
			  _i32(LLVMInt32TypeInContext(context)), _i64(LLVMInt64TypeInContext(context)),
			  _i128(LLVMIntTypeInContext(context, 128)),
			  _f32(LLVMFloatTypeInContext(context)), _f64(LLVMDoubleTypeInContext(context)), _slot_type(slot_type(context)),
			  _instructions(instructions), _layout(layout), _parameters(parameters), _calls(calls), _globals(globals), _support(strings), _result(result),
			  _operand_base(static_cast<std::uint32_t>(parameters.size()) + locals), _function(declaration)
		{
			const auto entry = block("entry");
			for (const auto &state : layout.states)
				_blocks.push_back(state.depth < 0 ? nullptr : block("instruction"));

			at(entry);
			guard(compare(LLVMIntULT, LLVMGetParam(_function, 2), constant(_i32, native_frame_limit)), jit_status::stack_limit);
			_cleanup_base = _operand_base + static_cast<std::uint32_t>(layout.max_depth);
			const auto cleanup_slots = static_cast<std::uint32_t>(layout.max_cleanup);
			const auto result_index = _cleanup_base + cleanup_slots;
			const auto count = std::max(std::uint32_t{1}, result_index + (_support.throws ? 1u : 0u));
			const auto indirect_slots = std::ranges::any_of(instructions, [](const auto &instruction) {
				return instruction.opcode == op::call_indirect_;
			}) ? _support.max_indirect_parameters : 0;
			const auto limit = LLVMGetParam(_function, 3);
			guard(compare(LLVMIntUGE, limit, constant(_i32, count + indirect_slots)), jit_status::stack_limit);
			_remaining_slots = LLVMBuildSub(builder(), limit, constant(_i32, count + indirect_slots), "");
			_slots = LLVMBuildArrayAlloca(builder(), _slot_type, constant(_i32, count), "slots");
			if (cleanup_slots != 0)
				_cleanup_resumes = LLVMBuildArrayAlloca(builder(), _i32, constant(_i32, cleanup_slots), "cleanup.resumes");
			if (_support.throws)
			{
				_call_result = address(_slots, result_index);
				LLVMBuildStore(builder(), LLVMConstNull(_slot_type), _call_result);
			}
			if (indirect_slots != 0)
				_indirect_args = LLVMBuildArrayAlloca(builder(), _slot_type, constant(_i32, indirect_slots), "indirect.arguments");
			if (_support.tuple_equals && std::ranges::any_of(instructions, [](const auto &instruction) {
				return instruction.opcode == op::eq_ || instruction.opcode == op::ne_;
			}))
				_comparison_budget = LLVMBuildAlloca(builder(), _i64, "comparison.budget");
			if (_support.assign)
			{
				for (std::uint32_t i = 0; i < count; ++i)
					LLVMBuildStore(builder(), LLVMConstNull(_slot_type), address(_slots, i));
				const auto body = LLVMGetInsertBlock(builder());
				_cleanup = block("release.slots");
				at(_cleanup);
				_exit_status = LLVMBuildPhi(builder(), _i32, "exit.status");
				LLVMValueRef cleanup[] = {_slots, constant(_i32, count), memory_usage()};
				LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.clean), _support.clean, cleanup, 3, "");
				auto budget = memory_usage();
				LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.drain), _support.drain, &budget, 1, "");
				LLVMBuildRet(builder(), _exit_status);
				at(body);
			}
			for (std::uint32_t i = 0; i < parameters.size(); ++i)
				store(i, LLVMBuildLoad2(builder(), _slot_type, address(LLVMGetParam(_function, 0), i), ""));
			if (!_support.assign)
				for (std::uint32_t i = static_cast<std::uint32_t>(parameters.size()); i < _operand_base; ++i)
					store(i, LLVMConstNull(_slot_type));
			LLVMBuildBr(builder(), _blocks.front());

			for (std::size_t i = 0; i < instructions.size(); ++i)
				if (_blocks[i])
				{
					at(_blocks[i]);
					emit(i, _operand_base + static_cast<std::uint32_t>(layout.states[i].depth));
				}
		}

	private:
		LLVMBuilderRef builder() const { return _builder.get(); }
		LLVMBasicBlockRef block(const char *name) const { return LLVMAppendBasicBlockInContext(_context, _function, name); }
		void at(LLVMBasicBlockRef block) const { LLVMPositionBuilderAtEnd(builder(), block); }
		LLVMValueRef constant(LLVMTypeRef type, std::uint64_t n) const { return LLVMConstInt(type, n, false); }

		LLVMValueRef address(LLVMValueRef start, std::uint32_t index) const
		{
			auto offset = constant(_i32, index);
			return LLVMBuildInBoundsGEP2(builder(), _slot_type, start, &offset, 1, "");
		}

		LLVMValueRef load(std::uint32_t slot) const
		{
			return LLVMBuildLoad2(builder(), _slot_type, address(_slots, slot), "");
		}

		LLVMValueRef global_address(const global_slot &slot) const
		{
			return slot.address ? slot.address : address(LLVMGetParam(_function, 4), slot.argument);
		}

		void store(std::uint32_t slot, LLVMValueRef value) const
		{
			assign(address(_slots, slot), value);
		}

		LLVMValueRef memory_usage() const { return LLVMGetParam(_function, 5); }

		void assign(LLVMValueRef destination, LLVMValueRef value) const
		{
			if (_support.assign)
			{
				LLVMValueRef args[] = {destination, value, memory_usage()};
				LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.assign), _support.assign, args, 3, "");
			}
			else
				LLVMBuildStore(builder(), value, destination);
		}

		void finish(LLVMValueRef status) const
		{
			if (_cleanup)
			{
				auto source = LLVMGetInsertBlock(builder());
				LLVMAddIncoming(_exit_status, &status, &source, 1);
				LLVMBuildBr(builder(), _cleanup);
			}
			else
				LLVMBuildRet(builder(), status);
		}

		LLVMValueRef compare(LLVMIntPredicate predicate, LLVMValueRef left, LLVMValueRef right) const
		{
			return LLVMBuildICmp(builder(), predicate, left, right, "");
		}

		void guard(LLVMValueRef condition, jit_status status) const
		{
			guard(condition, constant(_i32, static_cast<std::uint32_t>(status)));
		}

		void guard(LLVMValueRef condition, LLVMValueRef status) const
		{
			const auto success = block("checked");
			const auto failed = block("error");
			LLVMBuildCondBr(builder(), condition, success, failed);
			at(failed);
			finish(status);
			at(success);
		}

		LLVMValueRef tag(basetype_t type) const
		{
			return constant(_i64, static_cast<std::uint64_t>(type));
		}

		LLVMValueRef payload(LLVMValueRef slot) const { return LLVMBuildExtractValue(builder(), slot, 0, ""); }
		LLVMValueRef type_tag(LLVMValueRef slot) const { return LLVMBuildExtractValue(builder(), slot, 1, ""); }

		LLVMValueRef array(LLVMValueRef slot) const
		{
			const auto type = type_tag(slot);
			guard(LLVMBuildAnd(builder(), compare(LLVMIntUGE, type, constant(_i64, jit_array_type_base)),
				compare(LLVMIntULT, type, constant(_i64, jit_tuple_type_base)), ""), jit_status::operand_type);
			return LLVMBuildIntToPtr(builder(), payload(slot), LLVMPointerTypeInContext(_context, 0), "");
		}

		LLVMValueRef aggregate_field(LLVMValueRef array, unsigned index, LLVMTypeRef type) const
		{
			return LLVMBuildLoad2(builder(), type, LLVMBuildStructGEP2(builder(), _support.aggregate_descriptor, array, index, ""), "");
		}

		LLVMValueRef array_element(LLVMValueRef array, LLVMValueRef index) const
		{
			auto offset = LLVMBuildZExt(builder(), number(index, basetype_t::int32_), _i64, "");
			guard(compare(LLVMIntULT, offset, aggregate_field(array, 0, _i64)), jit_status::array_bounds);
			const auto data = aggregate_field(array, 1, LLVMPointerTypeInContext(_context, 0));
			return LLVMBuildInBoundsGEP2(builder(), _slot_type, data, &offset, 1, "");
		}

		void require_tag(LLVMValueRef slot, basetype_t type, jit_status status) const
		{
			guard(is_native_object(type) ? matches_type(type_tag(slot), tag(type)) :
				compare(LLVMIntEQ, type_tag(slot), tag(type)), status);
		}

		LLVMValueRef matches_type(LLVMValueRef actual, LLVMValueRef expected) const
		{
			if (!_support.class_matches)
				return compare(LLVMIntEQ, actual, expected);
			LLVMValueRef args[] = {actual, expected};
			return LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.class_matches), _support.class_matches, args, 2, "");
		}

		LLVMValueRef object_field(LLVMValueRef slot, const native_field &field, LLVMValueRef &object) const
		{
			require_tag(slot, field.owner, jit_status::operand_type);
			guard(compare(LLVMIntNE, payload(slot), constant(_i64, 0)), jit_status::null_object);
			const auto pointer = LLVMPointerTypeInContext(_context, 0);
			object = LLVMBuildIntToPtr(builder(), payload(slot), pointer, "");
			guard(compare(LLVMIntULT, constant(_i64, field.offset), aggregate_field(object, 0, _i64)), jit_status::operand_type);
			return address(aggregate_field(object, 1, pointer), field.offset);
		}

		void mark_modified(LLVMValueRef reference) const
		{
			LLVMBuildStore(builder(), constant(_i64, 1),
				LLVMBuildStructGEP2(builder(), _support.aggregate_descriptor, reference, 4, ""));
		}

		LLVMValueRef cleanup_resume(unsigned level) const
		{
			auto offset = constant(_i32, level - 1);
			return LLVMBuildInBoundsGEP2(builder(), _i32, _cleanup_resumes, &offset, 1, "");
		}

		void route_exception(std::size_t index, std::uint32_t top, LLVMValueRef exception, bool from_call = false) const
		{
			const auto state = _layout.states[index];
			if (state.handler < 0)
			{
				assign(LLVMGetParam(_function, 1), exception);
				finish(constant(_i32, static_cast<std::uint32_t>(jit_status::language_exception)));
				return;
			}

			const auto &handler = _instructions[state.handler];
			const auto saved = _layout.states[state.handler];
			const auto entry = find_offset(_instructions, handler.operand);
			const auto base = _operand_base + static_cast<std::uint32_t>(saved.depth);
			const auto is_cleanup = handler.opcode == op::enter_cleanup_;
			const auto new_level = static_cast<std::uint32_t>(_layout.cleanup_level(saved.cleanup));
			const auto old_level = static_cast<std::uint32_t>(_layout.cleanup_level(state.cleanup));
			if (is_cleanup)
			{
				store(_cleanup_base + new_level, exception);
				LLVMBuildStore(builder(), constant(_i32, no_module_index), cleanup_resume(new_level + 1));
			}
			else
				store(base, exception);
			for (auto slot = base + (is_cleanup ? 0u : 1u); slot < top; ++slot)
				store(slot, LLVMConstNull(_slot_type));
			for (auto slot = new_level + (is_cleanup ? 1u : 0u); slot < old_level; ++slot)
				store(_cleanup_base + slot, LLVMConstNull(_slot_type));
			if (from_call)
				assign(_call_result, LLVMConstNull(_slot_type));
			LLVMBuildBr(builder(), _blocks[entry]);
		}

		LLVMValueRef pack(LLVMValueRef number, LLVMValueRef type) const
		{
			const auto bits = LLVMTypeOf(number) == _i64 ? number : LLVMBuildZExt(builder(), number, _i64, "");
			const auto slot = LLVMBuildInsertValue(builder(), LLVMGetUndef(_slot_type), bits, 0, "");
			return LLVMBuildInsertValue(builder(), slot, type, 1, "");
		}

		LLVMValueRef pack(LLVMValueRef number, basetype_t type) const
		{
			return pack(number, tag(type));
		}

		LLVMValueRef number(LLVMValueRef slot, basetype_t type) const
		{
			require_tag(slot, type, jit_status::operand_type);
			return LLVMBuildTrunc(builder(), payload(slot), _i32, "");
		}

		LLVMValueRef widen(LLVMValueRef number) const { return LLVMBuildSExt(builder(), number, _i64, ""); }

		LLVMValueRef narrow(LLVMValueRef wide) const
		{
			const auto min = constant(_i64, static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::min()));
			const auto max = constant(_i64, std::numeric_limits<std::int32_t>::max());
			auto in_range = LLVMBuildAnd(builder(), compare(LLVMIntSGE, wide, min), compare(LLVMIntSLE, wide, max), "");
			guard(in_range, jit_status::overflow);
			return LLVMBuildTrunc(builder(), wide, _i32, "");
		}

		LLVMValueRef real(double value) const { return LLVMConstReal(_f64, value); }

		LLVMValueRef is_floating(LLVMValueRef type) const
		{
			return LLVMBuildOr(builder(), compare(LLVMIntEQ, type, tag(basetype_t::float32_)),
				LLVMBuildOr(builder(), compare(LLVMIntEQ, type, tag(basetype_t::float64_)),
					compare(LLVMIntEQ, type, tag(basetype_t::float16_)), ""), "");
		}

		LLVMValueRef floating_number(LLVMValueRef slot) const
		{
			return LLVMBuildBitCast(builder(), payload(slot), _f64, "");
		}

		struct integer_layout
		{
			LLVMValueRef width;
			LLVMValueRef is_signed;
		};

		integer_layout integer_info(LLVMValueRef type) const
		{
			auto width = constant(_i64, 0);
			auto is_signed = constant(LLVMInt1TypeInContext(_context), 0);
			for (const auto &format : integer_formats)
			{
				const auto match = compare(LLVMIntEQ, type, tag(format.type));
				width = LLVMBuildSelect(builder(), match, constant(_i64, format.bits), width, "");
				if (format.is_signed)
					is_signed = LLVMBuildOr(builder(), is_signed, match, "");
			}
			return {width, is_signed};
		}

		LLVMValueRef integer_bits(LLVMValueRef slot, LLVMValueRef type) const
		{
			const auto bits = payload(slot);
			const auto int32 = LLVMBuildTrunc(builder(), bits, _i32, "");
			return LLVMBuildSelect(builder(), compare(LLVMIntEQ, type, tag(basetype_t::int32_)), widen(int32), bits, "");
		}

		LLVMValueRef extend_integer(LLVMValueRef bits, LLVMValueRef is_signed) const
		{
			return LLVMBuildSelect(builder(), is_signed, LLVMBuildSExt(builder(), bits, _i128, ""),
				LLVMBuildZExt(builder(), bits, _i128, ""), "");
		}

		LLVMValueRef integer_overflow_status(LLVMValueRef type) const
		{
			return LLVMBuildAdd(builder(), constant(_i32, static_cast<std::uint32_t>(jit_status::integer_overflow_base)),
				LLVMBuildTrunc(builder(), type, _i32, ""), "");
		}

		LLVMValueRef pack_integer(LLVMValueRef number, LLVMValueRef type, integer_layout layout) const
		{
			const auto signed_width = LLVMBuildZExt(builder(), layout.is_signed, _i64, "");
			const auto exponent = LLVMBuildSub(builder(), layout.width, signed_width, "");
			const auto power = LLVMBuildShl(builder(), constant(_i128, 1), LLVMBuildZExt(builder(), exponent, _i128, ""), "");
			const auto minimum = LLVMBuildSelect(builder(), layout.is_signed, LLVMBuildNeg(builder(), power, ""),
				constant(_i128, 0), "");
			const auto maximum = LLVMBuildSub(builder(), power, constant(_i128, 1), "");
			const auto valid = LLVMBuildAnd(builder(), compare(LLVMIntSGE, number, minimum),
				compare(LLVMIntSLE, number, maximum), "");
			guard(valid, integer_overflow_status(type));
			const auto bits = LLVMBuildTrunc(builder(), number, _i64, "");
			const auto int32 = LLVMBuildZExt(builder(), LLVMBuildTrunc(builder(), bits, _i32, ""), _i64, "");
			return pack(LLVMBuildSelect(builder(), compare(LLVMIntEQ, type, tag(basetype_t::int32_)), int32, bits, ""), type);
		}

		LLVMValueRef wide_binary(numeric_operation operation, LLVMValueRef left, LLVMValueRef right) const
		{
			const auto type = type_tag(left);
			const auto layout = integer_info(type);
			guard(LLVMBuildAnd(builder(), compare(LLVMIntNE, layout.width, constant(_i64, 0)),
				compare(LLVMIntEQ, type, type_tag(right)), ""), jit_status::operand_type);
			const auto a = integer_bits(left, type);
			const auto b = integer_bits(right, type);
			const auto wide_a = extend_integer(a, layout.is_signed);
			const auto wide_b = extend_integer(b, layout.is_signed);
			LLVMValueRef result;
			switch (operation)
			{
			case numeric_operation::add: result = LLVMBuildAdd(builder(), wide_a, wide_b, ""); break;
			case numeric_operation::subtract: result = LLVMBuildSub(builder(), wide_a, wide_b, ""); break;
			case numeric_operation::multiply: result = LLVMBuildMul(builder(), wide_a, wide_b, ""); break;
			case numeric_operation::and_bits: return pack(LLVMBuildAnd(builder(), a, b, ""), type);
			case numeric_operation::or_bits: return pack(LLVMBuildOr(builder(), a, b, ""), type);
			case numeric_operation::xor_bits: return pack(LLVMBuildXor(builder(), a, b, ""), type);
			case numeric_operation::less: return pack(compare(LLVMIntSLT, wide_a, wide_b), basetype_t::bool_);
			case numeric_operation::less_equal: return pack(compare(LLVMIntSLE, wide_a, wide_b), basetype_t::bool_);
			case numeric_operation::greater: return pack(compare(LLVMIntSGT, wide_a, wide_b), basetype_t::bool_);
			case numeric_operation::greater_equal: return pack(compare(LLVMIntSGE, wide_a, wide_b), basetype_t::bool_);
			case numeric_operation::divide: case numeric_operation::remainder:
			{
				const bool divide = operation == numeric_operation::divide;
				guard(compare(LLVMIntNE, b, constant(_i64, 0)), divide ? jit_status::division_by_zero : jit_status::remainder_by_zero);
				const auto min = constant(_i64, std::uint64_t{1} << 63);
				const auto neg_one = constant(_i64, UINT64_MAX);
				const auto signed_overflow = LLVMBuildAnd(builder(), compare(LLVMIntEQ, a, min), compare(LLVMIntEQ, b, neg_one), "");
				if (divide)
					guard(LLVMBuildNot(builder(), LLVMBuildAnd(builder(), signed_overflow, layout.is_signed, ""), ""),
						integer_overflow_status(type));
				const auto safe_b = LLVMBuildSelect(builder(), signed_overflow, constant(_i64, 1), b, "");
				const auto signed_result = divide ? LLVMBuildSDiv(builder(), a, safe_b, "") : LLVMBuildSRem(builder(), a, safe_b, "");
				const auto unsigned_result = divide ? LLVMBuildUDiv(builder(), a, b, "") : LLVMBuildURem(builder(), a, b, "");
				result = extend_integer(LLVMBuildSelect(builder(), layout.is_signed, signed_result, unsigned_result, ""), layout.is_signed);
				break;
			}
			case numeric_operation::shift_left: case numeric_operation::shift_right:
				guard(compare(LLVMIntULT, b, layout.width), jit_status::wide_shift);
				if (operation == numeric_operation::shift_right)
					return pack(LLVMBuildSelect(builder(), layout.is_signed, LLVMBuildAShr(builder(), a, b, ""),
						LLVMBuildLShr(builder(), a, b, ""), ""), type);
				result = LLVMBuildShl(builder(), wide_a, LLVMBuildZExt(builder(), b, _i128, ""), "");
				break;
			default: throw std::logic_error("unsupported native integer instruction");
			}
			return pack_integer(result, type, layout);
		}

		LLVMValueRef wide_unary(numeric_operation operation, LLVMValueRef slot) const
		{
			const auto type = type_tag(slot);
			const auto layout = integer_info(type);
			guard(compare(LLVMIntNE, layout.width, constant(_i64, 0)), jit_status::operand_type);
			const auto bits = integer_bits(slot, type);
			if (operation == numeric_operation::complement)
			{
				const auto unused = LLVMBuildSub(builder(), constant(_i64, 64), layout.width, "");
				const auto mask = LLVMBuildLShr(builder(), constant(_i64, UINT64_MAX), unused, "");
				const auto significant = LLVMBuildSelect(builder(), layout.is_signed, constant(_i64, UINT64_MAX), mask, "");
				return pack(LLVMBuildAnd(builder(), LLVMBuildNot(builder(), bits, ""), significant, ""), type);
			}
			guard(layout.is_signed, jit_status::operand_type);
			return pack_integer(LLVMBuildNeg(builder(), LLVMBuildSExt(builder(), bits, _i128, ""), ""), type, layout);
		}

		LLVMValueRef pack_floating(LLVMValueRef number, LLVMValueRef type) const
		{
			const auto single = compare(LLVMIntEQ, type, tag(basetype_t::float32_));
			const auto half = compare(LLVMIntEQ, type, tag(basetype_t::float16_));
			const auto truncated = LLVMBuildFPTrunc(builder(), number, _f32, "");
			const auto full = LLVMBuildSelect(builder(), single, LLVMBuildFPExt(builder(), truncated, _f64, ""), number, "");
			const auto rounded = LLVMBuildSelect(builder(), half, round_half(number), full, "");
			const auto maximum = std::numeric_limits<double>::max();
			const auto finite = real_range(rounded, maximum);
			const auto half_fits = LLVMBuildAnd(builder(), real_range(number, maximum), real_range(rounded, 65504), "");
			guard(LLVMBuildOr(builder(), half_fits, LLVMBuildNot(builder(), half, ""), ""), jit_status::float16_overflow);
			guard(LLVMBuildOr(builder(), finite, LLVMBuildNot(builder(), single, ""), ""), jit_status::float32_overflow);
			guard(finite, jit_status::float64_overflow);
			return pack(LLVMBuildBitCast(builder(), rounded, _i64, ""), type);
		}

		LLVMValueRef real_range(LLVMValueRef number, double limit) const
		{
			return LLVMBuildAnd(builder(), LLVMBuildFCmp(builder(), LLVMRealOGE, number, real(-limit), ""),
				LLVMBuildFCmp(builder(), LLVMRealOLE, number, real(limit), ""), "");
		}

		LLVMValueRef round_half(LLVMValueRef number) const
		{
			// Round on the binary16 grid in double precision so native objects need no half-precision helper library.
			constexpr auto sign_mask = std::uint64_t{1} << 63;
			const auto bits = LLVMBuildBitCast(builder(), number, _i64, "");
			const auto sign = LLVMBuildAnd(builder(), bits, constant(_i64, sign_mask), "");
			const auto absolute = LLVMBuildAnd(builder(), bits, constant(_i64, ~sign_mask), "");
			const auto exponent = LLVMBuildLShr(builder(), absolute, constant(_i64, 52), "");
			const auto step_exponent = LLVMBuildSelect(builder(),
				compare(LLVMIntUGE, exponent, constant(_i64, 1023 - 14)),
				LLVMBuildSub(builder(), exponent, constant(_i64, 10), ""), constant(_i64, 1023 - 24), "");
			const auto step = LLVMBuildBitCast(builder(),
				LLVMBuildShl(builder(), step_exponent, constant(_i64, 52), ""), _f64, "");
			const auto magnitude = LLVMBuildSelect(builder(), compare(LLVMIntNE, exponent, constant(_i64, 2047)),
				LLVMBuildBitCast(builder(), absolute, _f64, ""), real(0), "");
			const auto scaled = LLVMBuildFDiv(builder(), magnitude, step, "");
			const auto integral = LLVMBuildFPToUI(builder(), scaled, _i64, "");
			const auto truncated = LLVMBuildUIToFP(builder(), integral, _f64, "");
			const auto fraction = LLVMBuildFSub(builder(), scaled, truncated, "");
			const auto odd = compare(LLVMIntNE, LLVMBuildAnd(builder(), integral, constant(_i64, 1), ""), constant(_i64, 0));
			const auto nearest = LLVMBuildOr(builder(), LLVMBuildFCmp(builder(), LLVMRealOGT, fraction, real(0.5), ""),
				LLVMBuildAnd(builder(), LLVMBuildFCmp(builder(), LLVMRealOEQ, fraction, real(0.5), ""), odd, ""), "");
			const auto rounded = LLVMBuildFMul(builder(),
				LLVMBuildFAdd(builder(), truncated, LLVMBuildSelect(builder(), nearest, real(1), real(0), ""), ""), step, "");
			return LLVMBuildBitCast(builder(), LLVMBuildOr(builder(), LLVMBuildBitCast(builder(), rounded, _i64, ""), sign, ""), _f64, "");
		}

		LLVMValueRef floating_binary(numeric_operation operation, LLVMValueRef left, LLVMValueRef right) const
		{
			const auto type = type_tag(left);
			guard(LLVMBuildAnd(builder(), is_floating(type), compare(LLVMIntEQ, type, type_tag(right)), ""),
				jit_status::operand_type);
			const auto a = floating_number(left);
			const auto b = floating_number(right);
			LLVMValueRef result;
			switch (operation)
			{
			case numeric_operation::less: return pack(LLVMBuildFCmp(builder(), LLVMRealOLT, a, b, ""), basetype_t::bool_);
			case numeric_operation::less_equal: return pack(LLVMBuildFCmp(builder(), LLVMRealOLE, a, b, ""), basetype_t::bool_);
			case numeric_operation::greater: return pack(LLVMBuildFCmp(builder(), LLVMRealOGT, a, b, ""), basetype_t::bool_);
			case numeric_operation::greater_equal: return pack(LLVMBuildFCmp(builder(), LLVMRealOGE, a, b, ""), basetype_t::bool_);
			case numeric_operation::add: result = LLVMBuildFAdd(builder(), a, b, ""); break;
			case numeric_operation::subtract: result = LLVMBuildFSub(builder(), a, b, ""); break;
			case numeric_operation::multiply: result = LLVMBuildFMul(builder(), a, b, ""); break;
			case numeric_operation::divide:
				guard(LLVMBuildFCmp(builder(), LLVMRealONE, b, real(0), ""), jit_status::division_by_zero);
				result = LLVMBuildFDiv(builder(), a, b, "");
				break;
			default: throw std::logic_error("unsupported native floating instruction");
			}
			return pack_floating(result, type);
		}

		LLVMValueRef convert_number(LLVMValueRef slot, basetype_t destination) const
		{
			const auto source = type_tag(slot);
			const auto layout = integer_info(source);
			const auto integer = compare(LLVMIntNE, layout.width, constant(_i64, 0));
			guard(LLVMBuildOr(builder(), integer, is_floating(source), ""), jit_status::operand_type);
			const auto bits = integer_bits(slot, source);
			const auto fp = floating_number(slot);
			if (const auto *format = integer_format_of(destination))
			{
				auto value = LLVMBuildSelect(builder(), integer, real(0), fp, "");
				const auto upper = std::ldexp(1.0, format->bits - format->is_signed);
				const bool inclusive_minimum = format->is_signed && format->bits >= 54;
				const auto lower = format->is_signed ? (inclusive_minimum ? -upper : -upper - 1) : -1.0;
				const auto type = tag(destination);
				guard(LLVMBuildAnd(builder(), LLVMBuildFCmp(builder(), inclusive_minimum ? LLVMRealOGE : LLVMRealOGT,
					value, real(lower), ""), LLVMBuildFCmp(builder(), LLVMRealOLT, value, real(upper), ""), ""),
					integer_overflow_status(type));
				if (!format->is_signed)
					value = LLVMBuildSelect(builder(), LLVMBuildFCmp(builder(), LLVMRealOGT, value, real(0), ""), value, real(0), "");
				const auto converted = format->is_signed ? LLVMBuildFPToSI(builder(), value, _i64, "")
					: LLVMBuildFPToUI(builder(), value, _i64, "");
				const auto from_float = format->is_signed ? LLVMBuildSExt(builder(), converted, _i128, "")
					: LLVMBuildZExt(builder(), converted, _i128, "");
				return pack_integer(LLVMBuildSelect(builder(), integer, extend_integer(bits, layout.is_signed), from_float, ""),
					type, integer_info(type));
			}
			const auto target = destination == basetype_t::float32_ ? _f32 : _f64;
			auto from_integer = LLVMBuildSelect(builder(), layout.is_signed, LLVMBuildSIToFP(builder(), bits, target, ""),
				LLVMBuildUIToFP(builder(), bits, target, ""), "");
			if (target == _f32)
				from_integer = LLVMBuildFPExt(builder(), from_integer, _f64, "");
			return pack_floating(LLVMBuildSelect(builder(), integer, from_integer, fp, ""), tag(destination));
		}

		LLVMValueRef binary(op operation, LLVMValueRef left, LLVMValueRef right) const
		{
			if (operation == op::eq_ || operation == op::ne_)
			{
				const auto type = type_tag(left);
				const auto same = LLVMBuildSelect(builder(), is_floating(type),
					LLVMBuildFCmp(builder(), LLVMRealOEQ, floating_number(left), floating_number(right), ""),
					compare(LLVMIntEQ, payload(left), payload(right)), "");
				const auto same_type = compare(LLVMIntEQ, type, type_tag(right));
				const auto strings = LLVMBuildAnd(builder(), same_type, compare(LLVMIntEQ, type, tag(basetype_t::string_)), "");
				const auto numeric = block("compare.scalar");
				const auto literal = block("compare.string");
				const auto joined = block("compare.result");
				LLVMBasicBlockRef tuple = nullptr;
				LLVMValueRef tuple_result = nullptr;
				if (_support.tuple_equals)
				{
					tuple = block("compare.tuple");
					const auto other = block("compare.non.tuple");
					const auto tuple_type = LLVMBuildAnd(builder(), compare(LLVMIntUGE, type, constant(_i64, jit_tuple_type_base)),
						compare(LLVMIntULT, type, constant(_i64, jit_closure_type_base)), "");
					const auto tuples = LLVMBuildAnd(builder(), same_type, tuple_type, "");
					LLVMBuildCondBr(builder(), tuples, tuple, other);
					at(tuple);
					LLVMBuildStore(builder(), constant(_i64, native_aggregate_slot_limit), _comparison_budget);
					LLVMValueRef args[] = {payload(left), payload(right), _comparison_budget};
					const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.tuple_equals),
						_support.tuple_equals, args, 3, "");
					guard(compare(LLVMIntULT, status, constant(_i32, 2)), jit_status::comparison_limit);
					tuple_result = compare(LLVMIntEQ, status, constant(_i32, 1));
					tuple = LLVMGetInsertBlock(builder());
					LLVMBuildBr(builder(), joined);
					at(other);
				}
				LLVMBuildCondBr(builder(), strings, literal, numeric);
				at(numeric);
				const auto scalar_result = LLVMBuildAnd(builder(), same_type, same, "");
				LLVMBuildBr(builder(), joined);
				at(literal);
				LLVMValueRef args[] = {payload(left), payload(right)};
				const auto string_result = LLVMBuildCall2(builder(), _support.comparison_type, _support.equals, args, 2, "");
				LLVMBuildBr(builder(), joined);
				at(joined);
				const auto equal = LLVMBuildPhi(builder(), LLVMInt1TypeInContext(_context), "");
				LLVMValueRef results[] = {scalar_result, string_result};
				LLVMBasicBlockRef parents[] = {numeric, literal};
				LLVMAddIncoming(equal, results, parents, 2);
				if (tuple)
					LLVMAddIncoming(equal, &tuple_result, &tuple, 1);
				return pack(operation == op::eq_ ? equal : LLVMBuildNot(builder(), equal, ""), basetype_t::bool_);
			}
			const auto a = number(left, basetype_t::int32_);
			const auto b = number(right, basetype_t::int32_);
			LLVMValueRef result;
			switch (operation)
			{
			case op::lt_: return pack(compare(LLVMIntSLT, a, b), basetype_t::bool_);
			case op::le_: return pack(compare(LLVMIntSLE, a, b), basetype_t::bool_);
			case op::gt_: return pack(compare(LLVMIntSGT, a, b), basetype_t::bool_);
			case op::ge_: return pack(compare(LLVMIntSGE, a, b), basetype_t::bool_);
			case op::and_: result = LLVMBuildAnd(builder(), a, b, ""); break;
			case op::or_: result = LLVMBuildOr(builder(), a, b, ""); break;
			case op::xor_: result = LLVMBuildXor(builder(), a, b, ""); break;
			case op::add_i32_: result = narrow(LLVMBuildAdd(builder(), widen(a), widen(b), "")); break;
			case op::sub_i32_: result = narrow(LLVMBuildSub(builder(), widen(a), widen(b), "")); break;
			case op::mul_i32_: result = narrow(LLVMBuildMul(builder(), widen(a), widen(b), "")); break;
			case op::div_i32_:
				guard(compare(LLVMIntNE, b, constant(_i32, 0)), jit_status::division_by_zero);
				result = narrow(LLVMBuildSDiv(builder(), widen(a), widen(b), ""));
				break;
			case op::mod_i32_:
				guard(compare(LLVMIntNE, b, constant(_i32, 0)), jit_status::remainder_by_zero);
				result = LLVMBuildTrunc(builder(), LLVMBuildSRem(builder(), widen(a), widen(b), ""), _i32, "");
				break;
			case op::shl_: case op::shr_:
				guard(compare(LLVMIntULT, b, constant(_i32, 32)), jit_status::bad_shift);
				result = operation == op::shl_ ? narrow(LLVMBuildShl(builder(), widen(a), widen(b), ""))
					: LLVMBuildAShr(builder(), a, b, "");
				break;
			default: throw std::logic_error("unsupported JIT binary instruction");
			}
			return pack(result, basetype_t::int32_);
		}

		void emit(std::size_t index, std::uint32_t top) const
		{
			const auto [offset, operation, arg, extra, literal] = _instructions[index];
			switch (operation)
			{
			case op::ldc_i32_: store(top, pack(constant(_i32, arg), basetype_t::int32_)); break;
			case op::ldc_null_: store(top, pack(constant(_i64, 0), basetype_t::object_)); break;
			case op::ldc_true_: case op::ldc_false_:
				store(top, pack(constant(_i64, operation == op::ldc_true_), basetype_t::bool_));
				break;
			case op::ldc_floating_: case op::ldc_wide_integer_:
				store(top, pack(constant(_i64, literal), static_cast<basetype_t>(arg)));
				break;
			case op::ldc_str_:
				store(top, pack(LLVMBuildPtrToInt(builder(), _support.literals.at(arg), _i64, ""), basetype_t::string_));
				break;
			case op::concat_str_:
			{
				const auto left = load(top - 2);
				const auto right = load(top - 1);
				require_tag(left, basetype_t::string_, jit_status::operand_type);
				require_tag(right, basetype_t::string_, jit_status::operand_type);
				LLVMValueRef args[] = {payload(left), payload(right), memory_usage()};
				const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.concat), _support.concat, args, 3, "");
				guard(compare(LLVMIntNE, result, constant(_i64, 0)), jit_status::string_limit);
				store(top - 2, pack(result, basetype_t::string_));
				break;
			}
			case op::newarr_:
			{
				const auto count = number(load(top - 1), basetype_t::int32_);
				guard(compare(LLVMIntSGE, count, constant(_i32, 0)), jit_status::negative_array_length);
				LLVMValueRef args[] = {LLVMBuildZExt(builder(), count, _i64, ""), tag(static_cast<basetype_t>(extra)),
					memory_usage(), constant(_i64, 1)};
				const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.make_aggregate), _support.make_aggregate, args, 4, "");
				guard(compare(LLVMIntNE, result, constant(_i64, 0)), jit_status::array_limit);
				store(top - 1, pack(result, native_array_type(arg)));
				break;
			}
			case op::newtuple_:
			{
				const auto &fields = _support.tuple_fields.at(arg);
				const auto first = top - static_cast<std::uint32_t>(fields.size());
				for (std::uint32_t i = 0; i < fields.size(); ++i)
					require_tag(load(first + i), fields[i], jit_status::value_type);
				LLVMValueRef args[] = {constant(_i64, fields.size()), tag(basetype_t::void_), memory_usage(), constant(_i64, 2)};
				const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.make_aggregate), _support.make_aggregate, args, 4, "");
				guard(compare(LLVMIntNE, result, constant(_i64, 0)), jit_status::tuple_limit);
				const auto pointer = LLVMPointerTypeInContext(_context, 0);
				const auto tuple = LLVMBuildIntToPtr(builder(), result, pointer, "");
				const auto data = aggregate_field(tuple, 1, pointer);
				for (std::uint32_t i = 0; i < fields.size(); ++i)
					assign(address(data, i), load(first + i));
				store(first, pack(result, native_tuple_type(arg)));
				break;
			}
			case op::newclosure_:
			{
				const auto count = static_cast<std::uint32_t>(_instructions[index].literal);
				const auto first = top - count;
				for (std::uint32_t i = 0; i < count; ++i)
					require_tag(load(first + i), _calls[arg].parameter_types[i], jit_status::value_type);
				LLVMValueRef args[] = {constant(_i64, count), tag(basetype_t::void_), memory_usage(), constant(_i64, 3)};
				const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.make_aggregate), _support.make_aggregate, args, 4, "");
				guard(compare(LLVMIntNE, result, constant(_i64, 0)), jit_status::closure_limit);
				const auto pointer = LLVMPointerTypeInContext(_context, 0);
				const auto closure = LLVMBuildIntToPtr(builder(), result, pointer, "");
				LLVMBuildStore(builder(), constant(_i64, arg),
					LLVMBuildStructGEP2(builder(), _support.aggregate_descriptor, closure, 3, ""));
				const auto data = aggregate_field(closure, 1, pointer);
				for (std::uint32_t i = 0; i < count; ++i)
					assign(address(data, i), load(first + i));
				store(first, pack(result, native_closure_type(extra)));
				break;
			}
			case op::newobj_:
			{
				const auto &fields = _support.object_fields.at(arg);
				LLVMValueRef args[] = {constant(_i64, fields.size()), tag(basetype_t::void_), memory_usage(), constant(_i64, 4)};
				const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.make_aggregate), _support.make_aggregate, args, 4, "");
				guard(compare(LLVMIntNE, result, constant(_i64, 0)), jit_status::object_limit);
				const auto pointer = LLVMPointerTypeInContext(_context, 0);
				const auto object = LLVMBuildIntToPtr(builder(), result, pointer, "");
				const auto data = aggregate_field(object, 1, pointer);
				for (std::uint32_t i = 0; i < fields.size(); ++i)
				{
					const auto type = fields[i];
					const auto bits = type == basetype_t::string_ ? LLVMConstPtrToInt(_support.empty_string, _i64) : constant(_i64, 0);
					LLVMBuildStore(builder(), pack(bits, type), address(data, i));
				}
				store(top, pack(result, native_object_type(arg)));
				break;
			}
			case op::ldfield_: case op::stfield_:
			{
				const auto &field = _support.fields.at(arg);
				const auto receiver = operation == op::ldfield_ ? top - 1 : top - 2;
				LLVMValueRef object;
				const auto location = object_field(load(receiver), field, object);
				if (operation == op::ldfield_)
				{
					const auto field_value = LLVMBuildLoad2(builder(), _slot_type, location, "");
					guard(compare(LLVMIntNE, type_tag(field_value), tag(basetype_t::void_)), jit_status::uninitialized_field);
					store(receiver, field_value);
				}
				else
				{
					const auto field_value = load(top - 1);
					require_tag(field_value, field.type, jit_status::value_type);
					if (!field.is_mutable)
					{
						const auto previous = LLVMBuildLoad2(builder(), _slot_type, location, "");
						guard(compare(LLVMIntEQ, type_tag(previous), tag(basetype_t::void_)), jit_status::const_field);
					}
					assign(location, field_value);
					mark_modified(object);
				}
				break;
			}
			case op::cast_: case op::isinst_: case op::trycast_:
			{
				const auto source = load(top - 1);
				if (const auto enumeration = _support.enum_values.find(arg); enumeration != _support.enum_values.end())
				{
					const auto current = number(source, basetype_t::int32_);
					const auto valid = block("enum.member");
					const auto invalid = block("enum.invalid");
					const auto selected = LLVMBuildSwitch(builder(), current, invalid, static_cast<unsigned>(enumeration->second.size()));
					for (const auto member : enumeration->second)
						LLVMAddCase(selected, constant(_i32, static_cast<std::uint32_t>(member)), valid);
					at(invalid);
					finish(constant(_i32, static_cast<std::uint32_t>(jit_status::enum_member)));
					at(valid);
					store(top - 1, pack(current, native_enum_type(arg)));
					break;
				}
				const auto type = type_tag(source);
				const auto matches = matches_type(type, tag(native_object_type(arg)));
				const auto applies = LLVMBuildAnd(builder(), matches, compare(LLVMIntNE, payload(source), constant(_i64, 0)), "");
				if (operation == op::cast_)
					guard(matches, jit_status::object_cast);
				else if (operation == op::isinst_)
					store(top - 1, pack(applies, basetype_t::bool_));
				else
					store(top - 1, pack(LLVMBuildSelect(builder(), applies, payload(source), constant(_i64, 0), ""),
						LLVMBuildSelect(builder(), applies, type, tag(basetype_t::object_), "")));
				break;
			}
			case op::conv_i32_:
			{
				const auto source = load(top - 1);
				guard(LLVMBuildAnd(builder(), compare(LLVMIntUGE, type_tag(source), constant(_i64, jit_enum_type_base)),
					compare(LLVMIntULT, type_tag(source), constant(_i64, jit_task_type_base)), ""), jit_status::operand_type);
				store(top - 1, pack(payload(source), basetype_t::int32_));
				break;
			}
			case op::ldtuple_:
			{
				const auto item = load(top - 1);
				guard(LLVMBuildAnd(builder(), compare(LLVMIntUGE, type_tag(item), constant(_i64, jit_tuple_type_base)),
					compare(LLVMIntULT, type_tag(item), constant(_i64, jit_closure_type_base)), ""), jit_status::operand_type);
				const auto pointer = LLVMPointerTypeInContext(_context, 0);
				const auto tuple = LLVMBuildIntToPtr(builder(), payload(item), pointer, "");
				guard(compare(LLVMIntULT, constant(_i64, arg), aggregate_field(tuple, 0, _i64)), jit_status::tuple_bounds);
				const auto data = aggregate_field(tuple, 1, pointer);
				store(top - 1, LLVMBuildLoad2(builder(), _slot_type, address(data, arg), ""));
				break;
			}
			case op::arrlen_:
				store(top - 1, pack(aggregate_field(array(load(top - 1)), 0, _i64), basetype_t::int32_));
				break;
			case op::ldelem_:
			{
				const auto element = array_element(array(load(top - 2)), load(top - 1));
				const auto value = LLVMBuildLoad2(builder(), _slot_type, element, "");
				guard(compare(LLVMIntNE, type_tag(value), tag(basetype_t::void_)), jit_status::uninitialized_array_element);
				store(top - 2, value);
				break;
			}
			case op::stelem_:
			{
				const auto reference = array(load(top - 3));
				const auto value = load(top - 1);
				guard(matches_type(type_tag(value), aggregate_field(reference, 3, _i64)), jit_status::value_type);
				assign(array_element(reference, load(top - 2)), value);
				mark_modified(reference);
				break;
			}
			case op::convert_integer_: case op::convert_floating_:
				store(top - 1, convert_number(load(top - 1), static_cast<basetype_t>(arg)));
				break;
			case op::floating_binary_:
				store(top - 2, floating_binary(static_cast<numeric_operation>(arg), load(top - 2), load(top - 1)));
				break;
			case op::wide_integer_binary_:
				store(top - 2, wide_binary(static_cast<numeric_operation>(arg), load(top - 2), load(top - 1)));
				break;
			case op::wide_integer_unary_:
				store(top - 1, wide_unary(static_cast<numeric_operation>(arg), load(top - 1)));
				break;
			case op::floating_negate_:
			{
				const auto slot = load(top - 1);
				const auto type = type_tag(slot);
				guard(is_floating(type), jit_status::operand_type);
				store(top - 1, pack_floating(LLVMBuildFNeg(builder(), floating_number(slot), ""), type));
				break;
			}
			case op::ldarg_: store(top, load(arg)); break;
			case op::ldloc_:
			{
				const auto value = load(static_cast<std::uint32_t>(_parameters.size()) + arg);
				guard(compare(LLVMIntNE, type_tag(value), tag(basetype_t::void_)), jit_status::uninitialized_local);
				store(top, value);
				break;
			}
			case op::starg_:
			{
				const auto value = load(top - 1);
				require_tag(value, _parameters[arg], jit_status::value_type);
				store(arg, value);
				break;
			}
			case op::stloc_: store(static_cast<std::uint32_t>(_parameters.size()) + arg, load(top - 1)); break;
			case op::ldglobal_:
			{
				const auto &slot = _globals[arg];
				const auto value = LLVMBuildLoad2(builder(), _slot_type, global_address(slot), "");
				guard(compare(LLVMIntNE, type_tag(value), tag(basetype_t::void_)), jit_status::uninitialized_global);
				require_tag(value, slot.type, jit_status::value_type);
				store(top, value);
				break;
			}
			case op::stglobal_:
			{
				const auto &slot = _globals[arg];
				const auto value = load(top - 1);
				require_tag(value, slot.type, jit_status::value_type);
				const auto address = global_address(slot);
				if (!slot.is_mutable)
				{
					const auto previous = LLVMBuildLoad2(builder(), _slot_type, address, "");
					guard(compare(LLVMIntEQ, type_tag(previous), tag(basetype_t::void_)), jit_status::const_global);
				}
				assign(address, value);
				break;
			}
			case op::call_:
			{
				const auto &target = _calls[arg];
				const auto base = address(_slots, top - static_cast<std::uint32_t>(target.parameters));
				invoke(index, top, target.function, base, base, target.result != basetype_t::void_);
				break;
			}
			case op::callvirt_: case op::callinterface_: case op::spawn_method_:
			{
				const bool spawning = operation == op::spawn_method_;
				const auto count = spawning ? static_cast<std::uint32_t>(literal) : extra;
				const auto first = top - count;
				const auto receiver = load(first);
				guard(compare(LLVMIntNE, payload(receiver), constant(_i64, 0)), jit_status::null_receiver);
				const auto unavailable = block("call.method.unavailable");
				const auto complete = block("call.method.complete");
				const auto &choices = _support.methods.at({operation, arg});
				const auto base = address(_slots, first);
				const auto dispatch = LLVMBuildSwitch(builder(), type_tag(receiver), unavailable, static_cast<unsigned>(choices.size()));
				for (const auto &[actual, target] : choices)
				{
					const auto target_block = block("call.method.target");
					LLVMAddCase(dispatch, tag(native_object_type(actual)), target_block);
					at(target_block);
					if (spawning)
						create_native_coroutine(target, first, count, extra, false);
					else
						invoke(index, top, _calls[target].function, base, base, literal != 0);
					LLVMBuildBr(builder(), complete);
				}
				at(unavailable);
				finish(constant(_i32, static_cast<std::uint32_t>(jit_status::method_target)));
				at(complete);
				break;
			}
			case op::call_indirect_:
			{
				const auto first = top - extra - 1;
				const auto callee = load(first);
				require_tag(callee, native_closure_type(arg), jit_status::operand_type);
				const auto pointer = LLVMPointerTypeInContext(_context, 0);
				const auto closure = LLVMBuildIntToPtr(builder(), payload(callee), pointer, "");
				const auto target = aggregate_field(closure, 3, _i64);
				const auto captures = aggregate_field(closure, 1, pointer);
				const auto unavailable = block("call.indirect.unavailable");
				const auto complete = block("call.indirect.complete");
				const auto options = _support.closure_targets.find(arg);
				const auto choices = options == _support.closure_targets.end() ? std::span<const std::uint32_t>{}
					: std::span<const std::uint32_t>(options->second);
				const auto dispatch = LLVMBuildSwitch(builder(), target, unavailable, static_cast<unsigned>(choices.size()));
				for (const auto choice : choices)
				{
					const auto invoke_target = block("call.indirect.target");
					LLVMAddCase(dispatch, constant(_i64, choice), invoke_target);
					at(invoke_target);
					const auto captured = static_cast<std::uint32_t>(_calls[choice].parameters) - extra;
					guard(compare(LLVMIntEQ, aggregate_field(closure, 0, _i64), constant(_i64, captured)), jit_status::operand_type);
					for (std::uint32_t i = 0; i < captured; ++i)
						LLVMBuildStore(builder(), LLVMBuildLoad2(builder(), _slot_type, address(captures, i), ""),
							address(_indirect_args, i));
					for (std::uint32_t i = 0; i < extra; ++i)
						LLVMBuildStore(builder(), load(first + 1 + i), address(_indirect_args, captured + i));
					invoke(index, top, _calls[choice].function, _indirect_args ? _indirect_args : LLVMConstNull(pointer),
						address(_slots, first), literal != 0);
					LLVMBuildBr(builder(), complete);
				}
				at(unavailable);
				finish(constant(_i32, static_cast<std::uint32_t>(jit_status::indirect_target)));
				at(complete);
				break;
			}
			case op::enter_catch_: case op::enter_cleanup_: case op::leave_handler_: break;
			case op::exception_matches_:
			{
				const auto input = load(top - 1);
				const auto actual = type_tag(input);
				const auto expected = static_cast<basetype_t>(extra);
				auto matched = constant(LLVMInt1TypeInContext(_context), 1);
				if (expected != basetype_t::object_)
					matched = is_native_object(expected) ? LLVMBuildAnd(builder(), matches_type(actual, tag(expected)),
						compare(LLVMIntNE, actual, tag(basetype_t::object_)), "") : compare(LLVMIntEQ, actual, tag(expected));
				store(top - 1, pack(matched, basetype_t::bool_));
				break;
			}
			case op::spawn_task_: case op::new_generator_: case op::new_async_generator_:
			{
				const auto count = static_cast<std::uint32_t>(literal);
				create_native_coroutine(arg, top - count, count, extra, operation != op::spawn_task_);
				break;
			}
			case op::next_generator_: case op::close_generator_:
			{
				const bool closing = operation == op::close_generator_;
				const auto base = address(_slots, top - 1);
				LLVMValueRef args[] = {memory_usage(), base, constant(_i32, closing), _call_result};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.resume_generator),
					_support.resume_generator, args, 4, "");
				finish_invocation(index, top, status, base, !closing);
				break;
			}
			case op::generator_current_:
			{
				const auto base = address(_slots, top - 1);
				LLVMValueRef args[] = {memory_usage(), base, base};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.generator_current),
					_support.generator_current, args, 3, "");
				guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
				break;
			}
			case op::yield_generator_:
			{
				LLVMValueRef args[] = {memory_usage(), address(_slots, top - 1)};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.yield_generator),
					_support.yield_generator, args, 2, "");
				const auto closing = compare(LLVMIntEQ, status, constant(_i32, static_cast<std::uint32_t>(jit_status::generator_close)));
				guard(LLVMBuildOr(builder(), closing, compare(LLVMIntEQ, status, constant(_i32, 0)), ""), status);
				store(top - 1, LLVMConstNull(_slot_type));
				LLVMBuildCondBr(builder(), closing, _blocks[find_offset(_instructions, arg)], _blocks[index + 1]);
				return;
			}
			case op::sleep_task_:
			{
				const auto duration = number(load(top - 1), basetype_t::int32_);
				LLVMValueRef args[] = {memory_usage(), duration, constant(_i32, jit_task_type_base + arg), address(_slots, top - 1)};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.sleep_task),
					_support.sleep_task, args, 4, "");
				guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
				break;
			}
			case op::yield_task_:
			{
				auto memory = memory_usage();
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.yield_task),
					_support.yield_task, &memory, 1, "");
				guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
				break;
			}
			case op::await_typed_task_:
			{
				require_tag(load(top - 1), static_cast<basetype_t>(jit_task_type_base + arg), jit_status::task_type);
				const auto base = address(_slots, top - 1);
				LLVMValueRef args[] = {memory_usage(), base, _call_result};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.await_task),
					_support.await_task, args, 3, "");
				finish_invocation(index, top, status, base, literal != 0);
				break;
			}
			case op::throw_:
				route_exception(index, top, load(top - 1));
				return;
			case op::call_cleanup_:
			{
				const auto entry = find_offset(_instructions, arg);
				const auto level = static_cast<std::uint32_t>(_layout.cleanup_level(static_cast<int>(entry)));
				LLVMBuildStore(builder(), constant(_i32, index + 1), cleanup_resume(level));
				LLVMBuildBr(builder(), _blocks[entry]);
				return;
			}
			case op::ret_cleanup_:
			{
				const auto entry = _layout.states[index].cleanup;
				const auto level = static_cast<std::uint32_t>(_layout.cleanup_level(entry));
				const auto next = LLVMBuildLoad2(builder(), _i32, cleanup_resume(level), "");
				const auto invalid = block("cleanup.invalid");
				const auto unwind = block("cleanup.unwind");
				const auto &resumes = _layout.cleanups[entry].resumes;
				const auto dispatch = LLVMBuildSwitch(builder(), next, invalid, static_cast<unsigned>(resumes.size() + 1));
				LLVMAddCase(dispatch, constant(_i32, no_module_index), unwind);
				for (const auto resume : resumes)
					LLVMAddCase(dispatch, constant(_i32, resume), _blocks[resume]);
				at(invalid);
				finish(constant(_i32, static_cast<std::uint32_t>(jit_status::cleanup_continuation)));
				at(unwind);
				route_exception(index, top, load(_cleanup_base + level - 1));
				return;
			}
			case op::call_std_: case op::callnative_:
			{
				if (const auto math = math_index(_instructions[index]))
				{
					call_math(index, top, *math);
					break;
				}
				const auto text = load(top - 1);
				require_tag(text, basetype_t::string_, jit_status::operand_type);
				LLVMValueRef args[] = {LLVMGetParam(_function, 6), payload(text), constant(_i32, *output_newline(_instructions[index]))};
				const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(_support.print), _support.print, args, 3, "");
				guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
				break;
			}
			case op::jmp_:
				LLVMBuildBr(builder(), _blocks[find_offset(_instructions, arg)]);
				return;
			case op::jz_:
			{
				const auto condition = number(load(top - 1), basetype_t::bool_);
				if (_support.assign)
					store(top - 1, LLVMConstNull(_slot_type));
				LLVMBuildCondBr(builder(), compare(LLVMIntNE, condition, constant(_i32, 0)),
					_blocks[index + 1], _blocks[find_offset(_instructions, arg)]);
				return;
			}
			case op::ret_:
				if (_result != basetype_t::void_)
				{
					const auto value = load(top - 1);
					require_tag(value, _result, jit_status::value_type);
					assign(LLVMGetParam(_function, 1), value);
				}
				finish(constant(_i32, static_cast<std::uint32_t>(jit_status::success)));
				return;
			case op::pop_: break;
			case op::dup_: store(top, load(top - 1)); break;
			case op::dup2_: store(top, load(top - 2)); store(top + 1, load(top - 1)); break;
			case op::swap_:
			{
				const auto left = load(top - 2);
				const auto right = load(top - 1);
				LLVMBuildStore(builder(), right, address(_slots, top - 2));
				LLVMBuildStore(builder(), left, address(_slots, top - 1));
				break;
			}
			case op::neg_i32_: case op::not_:
			{
				const auto a = number(load(top - 1), basetype_t::int32_);
				const auto result = operation == op::neg_i32_ ? narrow(LLVMBuildNeg(builder(), widen(a), ""))
					: LLVMBuildNot(builder(), a, "");
				store(top - 1, pack(result, basetype_t::int32_));
				break;
			}
			default:
				store(top - 2, binary(operation, load(top - 2), load(top - 1)));
				break;
			}
			if (_support.assign)
			{
				const auto [popped, pushed] = *effect(_instructions[index], _result, _calls, _globals);
				for (auto i = top - popped + pushed; i < top; ++i)
					store(i, LLVMConstNull(_slot_type));
			}
			LLVMBuildBr(builder(), _blocks[index + 1]);
		}

		void create_native_coroutine(std::uint32_t target, std::uint32_t first, std::uint32_t count,
			std::uint32_t type_index, bool generator) const
		{
			for (std::uint32_t i = 0; i < count; ++i)
				require_tag(load(first + i), _calls[target].parameter_types[i], jit_status::value_type);
			const auto base = address(_slots, first);
			const auto function = generator ? _support.create_generator : _support.spawn_task;
			const auto tag = (generator ? jit_generator_type_base : jit_task_type_base) + type_index;
			LLVMValueRef args[] = {memory_usage(), _calls[target].function, base, constant(_i32, count), constant(_i32, tag), base};
			const auto status = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(function), function, args, 6, "");
			guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
		}

		void call_math(std::size_t instruction, std::uint32_t top, std::size_t index) const
		{
			const auto &operation = math_functions[index];
			const auto count = static_cast<std::uint32_t>(operation.arguments);
			const auto first = top - count;
			LLVMValueRef arguments[2];
			for (std::uint32_t i = 0; i < count; ++i)
			{
				const auto argument = load(first + i);
				require_tag(argument, basetype_t::float64_, jit_status::operand_type);
				arguments[i] = floating_number(argument);
			}
			const auto function = _support.math[index];
			const auto result = LLVMBuildCall2(builder(), LLVMGlobalGetValueType(function), function, arguments, count, "");
			const auto bits = LLVMBuildBitCast(builder(), result, _i64, "");
			if (operation.checked)
			{
				constexpr std::uint64_t exponent = 0x7ff0000000000000;
				const auto masked = LLVMBuildAnd(builder(), bits, constant(_i64, exponent), "");
				const auto valid = block("math.finite");
				const auto invalid = block("math.error");
				LLVMBuildCondBr(builder(), compare(LLVMIntNE, masked, constant(_i64, exponent)), valid, invalid);
				at(invalid);
				const auto text = LLVMBuildPtrToInt(builder(), _support.numeric_error, _i64, "");
				route_exception(instruction, top, pack(text, basetype_t::string_));
				at(valid);
			}
			store(first, pack(bits, basetype_t::float64_));
		}

		void invoke(std::size_t index, std::uint32_t top, LLVMValueRef target, LLVMValueRef arguments,
			LLVMValueRef result, bool returns_value) const
		{
			const auto depth = LLVMBuildAdd(builder(), LLVMGetParam(_function, 2), constant(_i32, 1), "");
			LLVMValueRef args[] = {arguments, _call_result ? _call_result : result, depth, _remaining_slots,
				LLVMGetParam(_function, 4), memory_usage(), LLVMGetParam(_function, 6)};
			const auto status = LLVMBuildCall2(builder(), native_abi(_context), target, args, 7, "");
			finish_invocation(index, top, status, result, returns_value);
		}

		void finish_invocation(std::size_t index, std::uint32_t top, LLVMValueRef status,
			LLVMValueRef result, bool returns_value) const
		{
			if (_call_result)
			{
				const auto thrown = block("call.thrown");
				const auto returned = block("call.returned");
				LLVMBuildCondBr(builder(), compare(LLVMIntEQ, status,
					constant(_i32, static_cast<std::uint32_t>(jit_status::language_exception))), thrown, returned);
				at(thrown);
				route_exception(index, top, LLVMBuildLoad2(builder(), _slot_type, _call_result, ""), true);
				at(returned);
			}
			guard(compare(LLVMIntEQ, status, constant(_i32, 0)), status);
			if (_call_result && returns_value)
			{
				assign(result, LLVMBuildLoad2(builder(), _slot_type, _call_result, ""));
				assign(_call_result, LLVMConstNull(_slot_type));
			}
		}

		LLVMContextRef _context;
		std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> _builder;
		LLVMTypeRef _i32;
		LLVMTypeRef _i64;
		LLVMTypeRef _i128;
		LLVMTypeRef _f32;
		LLVMTypeRef _f64;
		LLVMTypeRef _slot_type;
		std::span<const jit_instruction> _instructions;
		const stack_layout &_layout;
		std::span<const basetype_t> _parameters;
		std::span<const call_target> _calls;
		std::span<const global_slot> _globals;
		const native_support &_support;
		basetype_t _result;
		std::uint32_t _operand_base;
		LLVMValueRef _function;
		LLVMValueRef _slots;
		LLVMValueRef _remaining_slots;
		std::uint32_t _cleanup_base;
		LLVMValueRef _cleanup_resumes = nullptr;
		LLVMValueRef _call_result = nullptr;
		LLVMValueRef _indirect_args = nullptr;
		LLVMValueRef _comparison_budget = nullptr;
		LLVMBasicBlockRef _cleanup = nullptr;
		LLVMValueRef _exit_status = nullptr;
		std::vector<LLVMBasicBlockRef> _blocks;
	};
}
#endif

#if defined(XLANG_ENABLE_JIT) || defined(XLANG_ENABLE_AOT)
namespace
{
	struct bytecode_function
	{
		std::vector<jit_instruction> instructions;
		std::vector<basetype_t> parameters;
		basetype_t result = basetype_t::void_;
		std::uint32_t locals = 0;
	};

	std::optional<basetype_t> scalar_type(const module &source, std::uint32_t index)
	{
		const auto *type = std::get_if<module::type_section::base_type>(&source._type.entries.at(index).info);
		if (type)
		{
			const auto &name = source._string.strings.at(type->name);
			if (name == "bool") return basetype_t::bool_;
			if (name == "float16") return basetype_t::float16_;
			if (name == "float32") return basetype_t::float32_;
			if (name == "float64") return basetype_t::float64_;
			if (name == "string") return basetype_t::string_;
			for (const auto &format : integer_formats)
				if (format.name == name)
					return format.type;
		}
		return std::nullopt;
	}

	class native_types
	{
		struct layout
		{
			std::optional<basetype_t> type;
			std::vector<basetype_t> elements;
			std::uint32_t depth = 0;
			bool visiting = false;
		};

	public:
		explicit native_types(const module &source) : _source(source), _layouts(source._type.entries.size()) {}

		const layout &get(std::uint32_t index, std::uint32_t level = 0)
		{
			auto &result = _layouts.at(index);
			if (result.visiting || level > max_inheritance_depth)
				throw std::runtime_error("unsupported native aggregate nesting");
			if (result.depth != 0)
				return result;
			result.depth = 1;
			if (const auto scalar = scalar_type(_source, index))
			{
				result.type = scalar;
				return result;
			}

			const auto &info = _source._type.entries[index].info;
			if (std::holds_alternative<module::type_section::task_type>(info))
			{
				result.type = static_cast<basetype_t>(jit_task_type_base + index);
				return result;
			}
			if (std::holds_alternative<module::type_section::generator_type>(info))
			{
				result.type = static_cast<basetype_t>(jit_generator_type_base + index);
				return result;
			}
			if (std::holds_alternative<module::type_section::enum_type>(info))
			{
				result.type = native_enum_type(index);
				return result;
			}
			if (std::holds_alternative<module::type_section::class_type>(info) ||
				std::holds_alternative<module::type_section::interface_type>(info))
			{
				result.type = native_object_type(index);
				return result;
			}
			if (const auto *callable = std::get_if<module::type_section::function_type>(&info))
			{
				if (callable->results.size() <= 1 && callable->params.size() <= 1024)
					result.type = native_closure_type(index);
				return result;
			}
			std::span<const std::uint32_t> elements;
			auto tag = native_tuple_type(index);
			if (const auto *array = std::get_if<module::type_section::array_type>(&info); array && array->dimensions == 1)
			{
				elements = std::span(&array->type_index, 1);
				tag = native_array_type(index);
			}
			else if (const auto *tuple = std::get_if<module::type_section::tuple_type>(&info))
				elements = tuple->element_types;
			else if (const auto *record = std::get_if<module::type_section::struct_type>(&info))
				elements = record->element_types;
			if (elements.empty() || elements.size() > 1024)
				return result;

			result.visiting = true;
			for (const auto element : elements)
			{
				const auto &child = get(element, level + 1);
				if (!child.type)
					break;
				result.depth = std::max(result.depth, child.depth + 1);
				result.elements.push_back(*child.type);
			}
			result.visiting = false;
			if (result.depth > max_inheritance_depth + 1)
				throw std::runtime_error("unsupported native aggregate nesting");
			if (result.elements.size() == elements.size())
				result.type = tag;
			return result;
		}

		basetype_t signature_type(std::uint32_t index)
		{
			if (const auto type = get(index).type)
				return *type;
			throw std::runtime_error("unsupported native function signature");
		}

		native_field field(std::uint32_t index)
		{
			const auto &member = _source._member.entries.at(index);
			if (_field_owners.empty())
			{
				_field_owners.resize(_source._member.entries.size(), no_module_index);
				for (std::uint32_t type = 0; type < _source._type.entries.size(); ++type)
					if (const auto *object = std::get_if<module::type_section::class_type>(&_source._type.entries[type].info))
					{
						const auto inherited = object->base_index == no_module_index ? 0
							: class_type(_source, object->base_index).member_indices.size();
						for (std::size_t i = inherited; i < object->member_indices.size(); ++i)
							_field_owners.at(object->member_indices[i]) = type;
					}
			}
			if (_field_owners[index] == no_module_index || member.is_thread)
				throw std::runtime_error("unsupported native field layout");
			return {native_object_type(_field_owners[index]), signature_type(member.type_index), member.offset, member.is_mutable};
		}

	private:
		const module &_source;
		std::vector<layout> _layouts;
		std::vector<std::uint32_t> _field_owners;
	};

	std::optional<basetype_t> native_global_type(native_types &types, const module::global_section::entry &entry)
	{
		// Each native invocation uses its VM's slots, shared by its cooperative tasks.
		if (entry.data_index != no_module_index)
			return std::nullopt;
		return types.get(entry.type_index).type;
	}

	const module::type_section::function_type &function_type(const module &source, std::uint32_t index)
	{
		const auto &entry = source._function.entries.at(index);
		return std::get<module::type_section::function_type>(source._type.entries.at(entry.type_index).info);
	}

	bytecode_function read_bytecode_function(const module &source, native_types &types, std::uint32_t index)
	{
		const auto &entry = source._function.entries.at(index);
		const auto &signature = function_type(source, index);
		if (signature.results.size() > 1 || signature.params.size() > 1024)
			throw std::runtime_error("unsupported native function signature");
		bytecode_function function;
		for (auto parameter : signature.params)
			function.parameters.push_back(types.signature_type(parameter));
		if (!signature.results.empty())
			function.result = types.signature_type(signature.results.front());
		const auto &code = source._code.entries.at(entry.code_index).code;
		int position = module::read_u32(code, 0, function.locals);
		while (position < static_cast<int>(code.size()))
		{
			if (function.instructions.size() >= jit_instruction_limit)
				throw std::runtime_error("native function exceeds the instruction limit");
			const auto offset = static_cast<std::uint32_t>(position);
			const auto instruction = decode_instruction(code, position);
			auto extra = instruction.extra;
			auto literal = instruction.literal;
			if (instruction.op == op::newarr_)
			{
				const auto &array = types.get(instruction.operand);
				if (!array.type || !is_native_array(*array.type))
					throw std::runtime_error("unsupported native bytecode for array element type");
				extra = static_cast<std::uint32_t>(array.elements.front());
			}
			else if (instruction.op == op::newtuple_)
			{
				const auto &tuple = types.get(instruction.operand);
				if (!tuple.type || !is_native_tuple(*tuple.type))
					throw std::runtime_error("unsupported native bytecode for tuple field type");
				extra = static_cast<std::uint32_t>(tuple.elements.size());
			}
			else if (instruction.op == op::newclosure_ || instruction.op == op::call_indirect_)
			{
				const auto type_index = instruction.op == op::newclosure_ ? extra : instruction.operand;
				const auto &exposed = std::get<module::type_section::function_type>(source._type.entries.at(type_index).info);
				types.signature_type(type_index);
				if (instruction.op == op::newclosure_)
				{
					const auto &target = function_type(source, instruction.operand);
					if (target.results != exposed.results || target.params.size() < exposed.params.size() ||
						!std::equal(exposed.params.rbegin(), exposed.params.rend(), target.params.rbegin()))
						throw std::runtime_error("closure target does not match the function signature");
					literal = target.params.size() - exposed.params.size();
				}
				else
				{
					extra = static_cast<std::uint32_t>(exposed.params.size());
					literal = exposed.results.size();
				}
			}
			else if (instruction.op == op::newobj_)
			{
				const auto &object = class_type(source, instruction.operand);
				if (object.member_indices.size() > 1024)
					throw std::runtime_error("unsupported native field layout");
				for (const auto member : object.member_indices)
					types.field(member);
			}
			else if (instruction.op == op::ldfield_ || instruction.op == op::stfield_)
				types.field(instruction.operand);
			else if (instruction.op == op::cast_ || instruction.op == op::isinst_ || instruction.op == op::trycast_)
			{
				const auto &info = source._type.entries.at(instruction.operand).info;
				const auto *enumeration = std::get_if<module::type_section::enum_type>(&info);
				const auto is_enum_cast = instruction.op == op::cast_ && enumeration &&
					!enumeration->values.empty() && enumeration->values.size() <= jit_instruction_limit;
				if (!is_enum_cast && !is_native_object(types.signature_type(instruction.operand)))
					throw std::runtime_error("unsupported native cast type");
			}
			else if (instruction.op == op::callvirt_ || instruction.op == op::callinterface_)
			{
				const auto &method = function_type(source, instruction.operand);
				if (method.params.empty() || method.params.size() > 1024 || method.results.size() > 1 ||
					!is_native_object(types.signature_type(method.params.front())))
					throw std::runtime_error("unsupported native instance method signature");
				extra = static_cast<std::uint32_t>(method.params.size());
				literal = method.results.size();
			}
			else if (instruction.op == op::exception_matches_)
			{
				const auto &entry = source._type.entries.at(instruction.operand).info;
				const auto *base = std::get_if<module::type_section::base_type>(&entry);
				extra = static_cast<std::uint32_t>(base && source._string.strings.at(base->name) == "object"
					? basetype_t::object_ : types.signature_type(instruction.operand));
			}
			else if (instruction.op == op::spawn_task_ || instruction.op == op::spawn_method_ ||
				instruction.op == op::await_typed_task_ || instruction.op == op::sleep_task_)
			{
				const bool spawning = instruction.op == op::spawn_task_ || instruction.op == op::spawn_method_;
				const auto index = spawning ? extra : instruction.operand;
				const auto &task = std::get<module::type_section::task_type>(source._type.entries.at(index).info);
				if (task.result != no_module_index)
					types.signature_type(task.result);
				if (spawning)
				{
					const auto &target = function_type(source, instruction.operand);
					const bool exotic = task.result == no_module_index ? !target.results.empty()
						: target.results.size() != 1 || target.results.front() != task.result;
					if (exotic || target.params.size() > 1024)
						throw std::runtime_error("unsupported native task signature");
					if (instruction.op == op::spawn_method_ && (target.params.empty() ||
						!is_native_object(types.signature_type(target.params.front()))))
						throw std::runtime_error("unsupported native async method receiver");
					literal = target.params.size();
				}
				else if (instruction.op == op::await_typed_task_)
					literal = task.result != no_module_index;
				else if (task.result != no_module_index)
					throw std::runtime_error("unsupported native timer signature");
			}
			else if (instruction.op == op::new_generator_ || instruction.op == op::new_async_generator_)
			{
				const auto &generator = std::get<module::type_section::generator_type>(source._type.entries.at(extra).info);
				types.signature_type(generator.element);
				const auto &target = function_type(source, instruction.operand);
				if (!target.results.empty() || target.params.size() > 1024)
					throw std::runtime_error("unsupported native generator signature");
				literal = target.params.size();
			}
			function.instructions.push_back({offset, instruction.op, instruction.operand, extra, literal});
		}
		return function;
	}

	std::optional<std::uint32_t> method_target(const module &source, op operation, std::uint32_t method, std::uint32_t actual)
	{
		const auto &declared = function_type(source, method);
		const auto owner = declared.params.front();
		if (operation == op::spawn_method_)
			operation = std::holds_alternative<module::type_section::interface_type>(source._type.entries.at(owner).info)
				? op::callinterface_ : op::callvirt_;
		if (!class_is_a(source, actual, owner))
			return std::nullopt;
		std::uint32_t target = method;
		if (operation == op::callvirt_)
		{
			const auto slots = virtual_table(source, owner);
			const auto slot = std::ranges::find(slots, method);
			if (slot != slots.end())
			{
				const auto implementations = virtual_table(source, actual);
				const auto offset = static_cast<std::size_t>(slot - slots.begin());
				if (offset >= implementations.size())
					throw std::runtime_error("invalid native virtual method slot");
				target = implementations[offset];
			}
		}
		else
		{
			const auto &slots = interface_type(source, owner).function_indices;
			const auto slot = std::ranges::find(slots, method);
			if (slot == slots.end())
				throw std::runtime_error("invalid native interface method slot");
			const auto implementations = class_table(source, actual);
			auto offset = virtual_table(source, actual).size();
			for (const auto contract : class_type(source, actual).interface_indices)
			{
				if (contract == owner)
					break;
				offset += interface_type(source, contract).function_indices.size();
			}
			offset += static_cast<std::size_t>(slot - slots.begin());
			if (offset >= implementations.size())
				throw std::runtime_error("invalid native interface dispatch table");
			target = implementations[offset];
		}
		const auto &implementation = function_type(source, target);
		if (declared.results != implementation.results || declared.params.size() != implementation.params.size() ||
			!std::equal(declared.params.begin() + 1, declared.params.end(), implementation.params.begin() + 1))
			throw std::runtime_error("invalid native method implementation signature");
		return target;
	}

	std::vector<std::optional<bytecode_function>> read_call_graph(const module &source, native_types &types,
		std::uint32_t entry, native_methods &methods)
	{
		std::vector<std::optional<bytecode_function>> functions(source._function.entries.size());
		std::vector<std::uint32_t> pending{entry};
		std::set<std::uint32_t> objects;
		const auto add_target = [&](auto &site, std::uint32_t actual) {
			if (const auto target = method_target(source, site.first.first, site.first.second, actual))
			{
				site.second.emplace_back(actual, *target);
				pending.push_back(*target);
			}
		};
		for (std::size_t i = 0; i < pending.size(); ++i)
		{
			const auto index = pending[i];
			if (functions.at(index))
				continue;
			functions[index] = read_bytecode_function(source, types, index);
			for (const auto &instruction : functions[index]->instructions)
				if (instruction.opcode == op::call_ || instruction.opcode == op::newclosure_ || instruction.opcode == op::spawn_task_ ||
					instruction.opcode == op::new_generator_ || instruction.opcode == op::new_async_generator_)
					pending.push_back(instruction.operand);
				else if (instruction.opcode == op::newobj_ && objects.insert(instruction.operand).second)
				{
					for (auto &site : methods)
						add_target(site, instruction.operand);
				}
				else if (instruction.opcode == op::callvirt_ || instruction.opcode == op::callinterface_ || instruction.opcode == op::spawn_method_)
				{
					const auto [site, inserted] = methods.try_emplace({instruction.opcode, instruction.operand});
					if (inserted)
						for (const auto actual : objects)
							add_target(*site, actual);
				}
		}
		return functions;
	}

	void declare_reference_storage(LLVMContextRef context, LLVMModuleRef module, LLVMTypeRef descriptor,
		native_support &strings, bool jit)
	{
		const auto layout = LLVMGetModuleDataLayout(module);
		const auto size_type = LLVMIntPtrTypeInContext(context, layout);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto i8 = LLVMInt8TypeInContext(context);
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto void_type = LLVMVoidTypeInContext(context);
		const auto slot = slot_type(context);
		const auto add_function = [&](const char *name, LLVMTypeRef result, std::initializer_list<LLVMTypeRef> params,
			bool internal = false) {
			std::vector<LLVMTypeRef> types(params);
			const auto function = LLVMAddFunction(module, name, LLVMFunctionType(result, types.data(),
				static_cast<unsigned>(types.size()), false));
			if (internal)
				LLVMSetLinkage(function, LLVMInternalLinkage);
			return function;
		};
		strings.allocate = add_function(jit ? "xlang_jit_malloc" : "malloc", pointer, {size_type});
		strings.deallocate = add_function(jit ? "xlang_jit_free" : "free", void_type, {pointer});
		strings.copy = add_function(jit ? "xlang_jit_memcpy" : "memcpy", pointer, {pointer, pointer, size_type});
		strings.allocate_owned = add_function("xlang_native_allocate", pointer, {size_type, pointer}, true);
		const auto release_owned = add_function("xlang_native_release", void_type, {pointer, pointer}, true);
		strings.assign = add_function("xlang_native_assign", void_type, {pointer, slot, pointer}, true);
		strings.clean = add_function("xlang_native_clean", void_type, {pointer, i32, pointer}, true);
		strings.drain = add_function("xlang_native_drain", void_type, {pointer}, true);
		strings.concat = add_function("xlang_string_concat", i64, {i64, i64, pointer}, true);
		const auto adjust = add_function("xlang_native_adjust", void_type, {slot, i64, pointer}, true);
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		const auto block = [&](LLVMValueRef function, const char *name) {
			return LLVMAppendBasicBlockInContext(context, function, name);
		};
		const auto at = [&](LLVMBasicBlockRef body) { LLVMPositionBuilderAtEnd(builder, body); };
		const auto c64 = [&](std::uint64_t number) { return LLVMConstInt(i64, number, false); };
		const auto cmp = [&](LLVMIntPredicate op, LLVMValueRef a, LLVMValueRef b) { return LLVMBuildICmp(builder, op, a, b, ""); };
		const auto load = [&](LLVMTypeRef type, LLVMValueRef address) { return LLVMBuildLoad2(builder, type, address, ""); };
		const auto field = [&](LLVMValueRef address, unsigned index) { return LLVMBuildStructGEP2(builder, descriptor, address, index, ""); };
		const auto call = [&](LLVMValueRef target, std::initializer_list<LLVMValueRef> arguments) {
			std::vector<LLVMValueRef> args(arguments);
			return LLVMBuildCall2(builder, LLVMGlobalGetValueType(target), target, args.data(),
				static_cast<unsigned>(args.size()), "");
		};

		// Track allocations that are still reachable when execution crosses the VM boundary.
		LLVMTypeRef links[] = {pointer, pointer, pointer, i64};
		const auto allocation_type = LLVMStructTypeInContext(context, links, 4, false);
		const auto memory_type = memory_usage_type(context);
		const auto link = [&](LLVMValueRef allocation, unsigned index) {
			return LLVMBuildStructGEP2(builder, allocation_type, allocation, index, "");
		};
		const auto head = [&](LLVMValueRef memory) {
			return LLVMBuildStructGEP2(builder, memory_type, memory, 5, "");
		};
		const auto pending_head = [&](LLVMValueRef memory) {
			return LLVMBuildStructGEP2(builder, memory_type, memory, 6, "");
		};
		const auto offset_allocation = [&](LLVMValueRef allocation, std::int64_t distance) {
			auto offset = LLVMConstInt(size_type, static_cast<std::uint64_t>(distance), true);
			return LLVMBuildInBoundsGEP2(builder, allocation_type, allocation, &offset, 1, "");
		};
		const auto null = LLVMConstNull(pointer);
		const auto owned_allocate = strings.allocate_owned;
		at(block(owned_allocate, "entry"));
		const auto allocation_header = LLVMConstInt(size_type, LLVMABISizeOfType(layout, allocation_type), false);
		const auto allocated = call(strings.allocate, {LLVMBuildAdd(builder, LLVMGetParam(owned_allocate, 0), allocation_header, "")});
		const auto initialize_owned = block(owned_allocate, "initialize");
		const auto update_head = block(owned_allocate, "update.previous");
		const auto publish = block(owned_allocate, "publish");
		const auto allocation_failed = block(owned_allocate, "failed");
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, allocated, null), allocation_failed, initialize_owned);
		at(allocation_failed);
		LLVMBuildRet(builder, null);
		at(initialize_owned);
		const auto head_address = head(LLVMGetParam(owned_allocate, 1));
		const auto old_head = load(pointer, head_address);
		LLVMBuildStore(builder, null, link(allocated, 0));
		LLVMBuildStore(builder, old_head, link(allocated, 1));
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, old_head, null), publish, update_head);
		at(update_head);
		LLVMBuildStore(builder, allocated, link(old_head, 0));
		LLVMBuildBr(builder, publish);
		at(publish);
		LLVMBuildStore(builder, allocated, head_address);
		LLVMBuildRet(builder, offset_allocation(allocated, 1));

		const auto release_entry = block(release_owned, "entry");
		const auto previous_link = block(release_owned, "update.previous");
		const auto replace_head = block(release_owned, "update.head");
		const auto check_next = block(release_owned, "check.next");
		const auto next_link = block(release_owned, "update.next");
		const auto release_allocation = block(release_owned, "release");
		at(release_entry);
		const auto released = offset_allocation(LLVMGetParam(release_owned, 0), -1);
		const auto previous = load(pointer, link(released, 0));
		const auto following = load(pointer, link(released, 1));
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, previous, null), replace_head, previous_link);
		at(replace_head);
		LLVMBuildStore(builder, following, head(LLVMGetParam(release_owned, 1)));
		LLVMBuildBr(builder, check_next);
		at(previous_link);
		LLVMBuildStore(builder, following, link(previous, 1));
		LLVMBuildBr(builder, check_next);
		at(check_next);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, following, null), release_allocation, next_link);
		at(next_link);
		LLVMBuildStore(builder, previous, link(following, 0));
		LLVMBuildBr(builder, release_allocation);
		at(release_allocation);
		call(strings.deallocate, {released});
		LLVMBuildRetVoid(builder);

		if (!jit)
		{
			const auto clear = add_function("xlang_native_release_arena", void_type, {pointer}, true);
			strings.release_arena = clear;
			const auto start = block(clear, "entry");
			const auto check = block(clear, "check");
			const auto freeing = block(clear, "release");
			const auto done = block(clear, "done");
			at(start);
			const auto first = load(pointer, head(LLVMGetParam(clear, 0)));
			LLVMBuildBr(builder, check);
			at(check);
			const auto current = LLVMBuildPhi(builder, pointer, "");
			LLVMBuildCondBr(builder, cmp(LLVMIntEQ, current, null), done, freeing);
			at(freeing);
			const auto next = load(pointer, link(current, 1));
			call(strings.deallocate, {current});
			LLVMBuildBr(builder, check);
			LLVMValueRef incoming[] = {first, next};
			LLVMBasicBlockRef origins[] = {start, freeing};
			LLVMAddIncoming(current, incoming, origins, 2);
			at(done);
			LLVMBuildRetVoid(builder);
		}

		const auto adjust_entry = block(adjust, "entry");
		const auto reference = block(adjust, "reference");
		const auto owned = block(adjust, "owned");
		const auto release = block(adjust, "release");
		const auto done = block(adjust, "done");
		at(adjust_entry);
		const auto value = LLVMGetParam(adjust, 0);
		const auto delta = LLVMGetParam(adjust, 1);
		const auto used = LLVMGetParam(adjust, 2);
		const auto value_type = LLVMBuildExtractValue(builder, value, 1, "");
		const auto is_string = cmp(LLVMIntEQ, value_type, c64(static_cast<std::uint64_t>(basetype_t::string_)));
		const auto is_aggregate = LLVMBuildAnd(builder, cmp(LLVMIntUGE, value_type, c64(jit_array_type_base)),
			cmp(LLVMIntULT, value_type, c64(jit_enum_type_base)), "");
		const auto is_tuple = cmp(LLVMIntUGE, value_type, c64(jit_tuple_type_base));
		const auto is_closure = cmp(LLVMIntUGE, value_type, c64(jit_closure_type_base));
		const auto is_object = cmp(LLVMIntUGE, value_type, c64(jit_object_type_base));
		LLVMBuildCondBr(builder, LLVMBuildOr(builder, is_string, is_aggregate, ""), reference, done);
		at(reference);
		const auto object = LLVMBuildIntToPtr(builder, LLVMBuildExtractValue(builder, value, 0, ""), pointer, "");
		const auto references = field(object, 2);
		const auto count = load(i64, references);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, count, c64(jit_string_view::borrowed)), done, owned);
		at(owned);
		const auto updated = LLVMBuildAdd(builder, count, delta, "");
		LLVMBuildStore(builder, updated, references);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, updated, c64(0)), release, done);
		at(release);
		auto counter = LLVMBuildSelect(builder, is_tuple, c64(2), LLVMBuildZExt(builder, is_aggregate, i64, ""), "");
		counter = LLVMBuildSelect(builder, is_closure, c64(3), counter, "");
		counter = LLVMBuildSelect(builder, is_object, c64(4), counter, "");
		const auto usage = LLVMBuildInBoundsGEP2(builder, i64, used, &counter, 1, "");
		const auto size = load(i64, field(object, 0));
		const auto empty_aggregate = LLVMBuildAnd(builder, is_aggregate, cmp(LLVMIntEQ, size, c64(0)), "");
		const auto aggregate_cost = LLVMBuildSelect(builder, empty_aggregate, c64(1), size, "");
		const auto bytes = LLVMBuildSelect(builder, is_closure, LLVMBuildAdd(builder, size, c64(1), ""), aggregate_cost, "");
		LLVMBuildStore(builder, LLVMBuildSub(builder, load(i64, usage), bytes, ""), usage);
		const auto retiring = offset_allocation(object, -1);
		const auto pending_address = pending_head(used);
		LLVMBuildStore(builder, load(pointer, pending_address), link(retiring, 2));
		LLVMBuildStore(builder, value_type, link(retiring, 3));
		LLVMBuildStore(builder, retiring, pending_address);
		LLVMBuildBr(builder, done);
		at(done);
		LLVMBuildRetVoid(builder);

		at(block(strings.assign, "entry"));
		const auto destination = LLVMGetParam(strings.assign, 0);
		const auto input = LLVMGetParam(strings.assign, 1);
		const auto budget = LLVMGetParam(strings.assign, 2);
		call(adjust, {input, c64(1), budget});
		call(adjust, {load(slot, destination), c64(static_cast<std::uint64_t>(-1)), budget});
		LLVMBuildStore(builder, input, destination);
		call(strings.drain, {budget});
		LLVMBuildRetVoid(builder);

		const auto clean_entry = block(strings.clean, "entry");
		const auto loop = block(strings.clean, "loop");
		const auto clean_done = block(strings.clean, "done");
		at(clean_entry);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, LLVMGetParam(strings.clean, 1), LLVMConstNull(i32)), clean_done, loop);
		at(loop);
		const auto index = LLVMBuildPhi(builder, i32, "index");
		auto offset = index;
		const auto current = LLVMBuildInBoundsGEP2(builder, slot, LLVMGetParam(strings.clean, 0), &offset, 1, "");
		call(adjust, {load(slot, current), c64(static_cast<std::uint64_t>(-1)), LLVMGetParam(strings.clean, 2)});
		const auto next = LLVMBuildAdd(builder, index, LLVMConstInt(i32, 1, false), "");
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, next, LLVMGetParam(strings.clean, 1)), clean_done, loop);
		LLVMValueRef offsets[] = {LLVMConstInt(i32, 0, false), next};
		LLVMBasicBlockRef predecessors[] = {clean_entry, loop};
		LLVMAddIncoming(index, offsets, predecessors, 2);
		at(clean_done);
		LLVMBuildRetVoid(builder);

		// Reclaim chains of closures and arrays without recursive host calls.
		at(block(strings.drain, "entry"));
		const auto drain_used = LLVMGetParam(strings.drain, 0);
		const auto pending = pending_head(drain_used);
		const auto next_release = block(strings.drain, "next");
		const auto inspect = block(strings.drain, "inspect");
		const auto elements = block(strings.drain, "inspect.elements");
		const auto clean_elements = block(strings.drain, "release.elements");
		const auto free_memory = block(strings.drain, "release");
		const auto drained = block(strings.drain, "done");
		LLVMBuildBr(builder, next_release);
		at(next_release);
		const auto queued = load(pointer, pending);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, queued, null), drained, inspect);
		at(inspect);
		LLVMBuildStore(builder, load(pointer, link(queued, 2)), pending);
		const auto retired = offset_allocation(queued, 1);
		const auto retired_type = load(i64, link(queued, 3));
		LLVMBuildCondBr(builder, cmp(LLVMIntUGE, retired_type, c64(jit_array_type_base)), elements, free_memory);
		at(elements);
		const auto element_type = load(i64, LLVMBuildStructGEP2(builder, strings.aggregate_descriptor, retired, 3, ""));
		const auto owns_references = LLVMBuildOr(builder, cmp(LLVMIntUGE, retired_type, c64(jit_tuple_type_base)),
			LLVMBuildOr(builder, cmp(LLVMIntEQ, element_type, c64(static_cast<std::uint64_t>(basetype_t::string_))),
				cmp(LLVMIntUGE, element_type, c64(jit_array_type_base)), ""), "");
		LLVMBuildCondBr(builder, owns_references, clean_elements, free_memory);
		at(clean_elements);
		call(strings.clean, {load(pointer, field(retired, 1)), LLVMBuildTrunc(builder, load(i64, field(retired, 0)), i32, ""),
			drain_used});
		LLVMBuildBr(builder, free_memory);
		at(free_memory);
		call(release_owned, {retired, drain_used});
		LLVMBuildBr(builder, next_release);
		at(drained);
		LLVMBuildRetVoid(builder);

		const auto concat_entry = block(strings.concat, "entry");
		const auto empty = block(strings.concat, "empty");
		const auto check = block(strings.concat, "check.size");
		const auto allocate = block(strings.concat, "allocate");
		const auto initialize = block(strings.concat, "initialize");
		const auto failed = block(strings.concat, "failed");
		at(concat_entry);
		const auto lhs = LLVMGetParam(strings.concat, 0);
		const auto rhs = LLVMGetParam(strings.concat, 1);
		const auto string_usage = LLVMGetParam(strings.concat, 2);
		const auto left = LLVMBuildIntToPtr(builder, lhs, pointer, "");
		const auto right = LLVMBuildIntToPtr(builder, rhs, pointer, "");
		const auto left_size = load(i64, field(left, 0));
		const auto right_size = load(i64, field(right, 0));
		const auto left_empty = cmp(LLVMIntEQ, left_size, c64(0));
		LLVMBuildCondBr(builder, LLVMBuildOr(builder, left_empty, cmp(LLVMIntEQ, right_size, c64(0)), ""), empty, check);
		at(empty);
		LLVMBuildRet(builder, LLVMBuildSelect(builder, left_empty, rhs, lhs, ""));
		at(check);
		const auto length = LLVMBuildAdd(builder, left_size, right_size, "");
		const auto live = LLVMBuildAdd(builder, load(i64, string_usage), length, "");
		LLVMBuildCondBr(builder, cmp(LLVMIntULE, live, c64(x::module::max_file_size)), allocate, failed);
		at(allocate);
		const auto header = c64(LLVMABISizeOfType(layout, descriptor));
		const auto allocation = call(strings.allocate_owned, {LLVMBuildIntCast2(builder,
			LLVMBuildAdd(builder, header, length, ""), size_type, false, ""), string_usage});
		LLVMBuildCondBr(builder, cmp(LLVMIntNE, allocation, LLVMConstNull(pointer)), initialize, failed);
		at(initialize);
		auto header_offset = header;
		const auto data = LLVMBuildInBoundsGEP2(builder, i8, allocation, &header_offset, 1, "");
		auto right_offset = left_size;
		const auto right_data = LLVMBuildInBoundsGEP2(builder, i8, data, &right_offset, 1, "");
		call(strings.copy, {data, load(pointer, field(left, 1)), LLVMBuildIntCast2(builder, left_size, size_type, false, "")});
		call(strings.copy, {right_data, load(pointer, field(right, 1)), LLVMBuildIntCast2(builder, right_size, size_type, false, "")});
		LLVMBuildStore(builder, length, field(allocation, 0));
		LLVMBuildStore(builder, data, field(allocation, 1));
		// The caller stores the result in a slot and takes the first reference.
		LLVMBuildStore(builder, c64(0), field(allocation, 2));
		LLVMBuildStore(builder, LLVMConstNull(pointer), field(allocation, 3));
		LLVMBuildStore(builder, live, string_usage);
		LLVMBuildRet(builder, LLVMBuildPtrToInt(builder, allocation, i64, ""));
		at(failed);
		LLVMBuildRet(builder, c64(0));
	}

	void declare_aggregate_storage(LLVMContextRef context, LLVMModuleRef module, LLVMTypeRef text_descriptor, native_support &support)
	{
		const auto layout = LLVMGetModuleDataLayout(module);
		const auto i8 = LLVMInt8TypeInContext(context);
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto size_type = LLVMIntPtrTypeInContext(context, layout);
		const auto slot = slot_type(context);
		const auto descriptor = support.aggregate_descriptor;
		const auto empty_string = LLVMAddGlobal(module, text_descriptor, "xlang_native_empty_string");
		LLVMValueRef fields[] = {LLVMConstNull(i64), LLVMConstNull(pointer), LLVMConstInt(i64, jit_string_view::borrowed, false),
			LLVMConstNull(pointer)};
		LLVMSetInitializer(empty_string, LLVMConstNamedStruct(text_descriptor, fields, 4));
		LLVMSetLinkage(empty_string, LLVMPrivateLinkage);
		LLVMSetGlobalConstant(empty_string, true);
		support.empty_string = empty_string;
		LLVMTypeRef params[] = {i64, i64, pointer, i64};
		const auto make = LLVMAddFunction(module, "xlang_native_aggregate_new", LLVMFunctionType(i64, params, 4, false));
		LLVMSetLinkage(make, LLVMInternalLinkage);
		support.make_aggregate = make;
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		const auto block = [&](const char *name) { return LLVMAppendBasicBlockInContext(context, make, name); };
		const auto at = [&](LLVMBasicBlockRef position) { LLVMPositionBuilderAtEnd(builder, position); };
		const auto c64 = [&](std::uint64_t value) { return LLVMConstInt(i64, value, false); };
		const auto cmp = [&](LLVMIntPredicate op, LLVMValueRef a, LLVMValueRef b) { return LLVMBuildICmp(builder, op, a, b, ""); };
		const auto entry = block("entry");
		const auto allocate = block("allocate");
		const auto initialize = block("initialize");
		const auto loop = block("initialize.elements");
		const auto done = block("done");
		const auto failed = block("failed");
		at(entry);
		const auto count = LLVMGetParam(make, 0);
		const auto type = LLVMGetParam(make, 1);
		auto counter_index = LLVMGetParam(make, 3);
		const auto usage = LLVMBuildInBoundsGEP2(builder, i64, LLVMGetParam(make, 2), &counter_index, 1, "");
		const auto empty = cmp(LLVMIntEQ, count, c64(0));
		const auto baseline = LLVMBuildSelect(builder, empty, c64(1), count, "");
		const auto cost = LLVMBuildSelect(builder, cmp(LLVMIntUGE, counter_index, c64(3)),
			LLVMBuildAdd(builder, count, c64(1), ""), baseline, "");
		const auto live = LLVMBuildAdd(builder, LLVMBuildLoad2(builder, i64, usage, ""), cost, "");
		LLVMBuildCondBr(builder, cmp(LLVMIntULE, live, c64(native_aggregate_slot_limit)), allocate, failed);
		at(allocate);
		auto header = c64(LLVMABISizeOfType(layout, descriptor));
		const auto content_size = LLVMBuildMul(builder, count, c64(LLVMABISizeOfType(layout, slot)), "");
		LLVMValueRef allocation_args[] = {
			LLVMBuildIntCast2(builder, LLVMBuildAdd(builder, header, content_size, ""), size_type, false, ""),
			LLVMGetParam(make, 2)
		};
		const auto memory = LLVMBuildCall2(builder, LLVMGlobalGetValueType(support.allocate_owned),
			support.allocate_owned, allocation_args, 2, "");
		LLVMBuildCondBr(builder, cmp(LLVMIntNE, memory, LLVMConstNull(pointer)), initialize, failed);
		at(initialize);
		const auto data = LLVMBuildInBoundsGEP2(builder, i8, memory, &header, 1, "");
		const auto field = [&](unsigned index) { return LLVMBuildStructGEP2(builder, descriptor, memory, index, ""); };
		LLVMBuildStore(builder, count, field(0));
		LLVMBuildStore(builder, data, field(1));
		LLVMBuildStore(builder, c64(0), field(2));
		LLVMBuildStore(builder, type, field(3));
		LLVMBuildStore(builder, c64(0), field(4));
		LLVMBuildStore(builder, LLVMConstNull(pointer), field(5));
		LLVMBuildStore(builder, live, usage);
		const auto is_string = cmp(LLVMIntEQ, type, c64(static_cast<std::uint64_t>(basetype_t::string_)));
		const auto bits = LLVMBuildSelect(builder, is_string, LLVMConstPtrToInt(empty_string, i64), c64(0), "");
		const auto aggregate_type = LLVMBuildSelect(builder, cmp(LLVMIntUGE, type, c64(jit_array_type_base)),
			c64(static_cast<std::uint64_t>(basetype_t::void_)), type, "");
		const auto nullable = LLVMBuildAnd(builder, cmp(LLVMIntUGE, type, c64(jit_object_type_base)),
			cmp(LLVMIntULT, type, c64(jit_enum_type_base)), "");
		const auto initial_type = LLVMBuildSelect(builder, nullable,
			c64(static_cast<std::uint64_t>(basetype_t::object_)), aggregate_type, "");
		const auto initial = LLVMBuildInsertValue(builder, LLVMBuildInsertValue(builder, LLVMConstNull(slot), bits, 0, ""), initial_type, 1, "");
		LLVMBuildCondBr(builder, empty, done, loop);
		at(loop);
		auto index = LLVMBuildPhi(builder, i64, "index");
		LLVMBuildStore(builder, initial, LLVMBuildInBoundsGEP2(builder, slot, data, &index, 1, ""));
		const auto next = LLVMBuildAdd(builder, index, c64(1), "");
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, next, count), done, loop);
		LLVMValueRef offsets[] = {c64(0), next};
		LLVMBasicBlockRef previous[] = {initialize, loop};
		LLVMAddIncoming(index, offsets, previous, 2);
		at(done);
		LLVMBuildRet(builder, LLVMBuildPtrToInt(builder, memory, i64, ""));
		at(failed);
		LLVMBuildRet(builder, c64(0));
	}

	void declare_tuple_comparison(LLVMContextRef context, LLVMModuleRef module, native_support &support)
	{
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto f64 = LLVMDoubleTypeInContext(context);
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto slot = slot_type(context);
		LLVMTypeRef params[] = {i64, i64, pointer};
		const auto comparison_type = LLVMFunctionType(i32, params, 3, false);
		const auto equals = LLVMAddFunction(module, "xlang_native_tuple_equal", comparison_type);
		LLVMSetLinkage(equals, LLVMInternalLinkage);
		support.tuple_equals = equals;
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		const auto block = [&](const char *name) { return LLVMAppendBasicBlockInContext(context, equals, name); };
		const auto at = [&](LLVMBasicBlockRef position) { LLVMPositionBuilderAtEnd(builder, position); };
		const auto c64 = [&](std::uint64_t value) { return LLVMConstInt(i64, value, false); };
		const auto cmp = [&](LLVMIntPredicate op, LLVMValueRef a, LLVMValueRef b) { return LLVMBuildICmp(builder, op, a, b, ""); };
		const auto entry = block("entry");
		const auto layout = block("layout");
		const auto loop = block("compare.fields");
		const auto budget = block("check.budget");
		const auto field = block("field");
		const auto compare_value = block("compare.value");
		const auto text = block("string.field");
		const auto non_text = block("non.string.field");
		const auto tuple = block("tuple.field");
		const auto nested_compare = block("compare.nested");
		const auto scalar = block("scalar.field");
		const auto advance = block("next.field");
		const auto equal = block("equal");
		const auto different = block("different");
		const auto limit = block("limit");
		at(entry);
		const auto left_bits = LLVMGetParam(equals, 0);
		const auto right_bits = LLVMGetParam(equals, 1);
		const auto remaining = LLVMGetParam(equals, 2);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, left_bits, right_bits), equal, layout);
		at(layout);
		const auto left = LLVMBuildIntToPtr(builder, left_bits, pointer, "");
		const auto right = LLVMBuildIntToPtr(builder, right_bits, pointer, "");
		const auto descriptor = [&](LLVMValueRef value, unsigned index, LLVMTypeRef type) {
			return LLVMBuildLoad2(builder, type, LLVMBuildStructGEP2(builder, support.aggregate_descriptor, value, index, ""), "");
		};
		const auto count = descriptor(left, 0, i64);
		const auto left_data = descriptor(left, 1, pointer);
		const auto right_data = descriptor(right, 1, pointer);
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, count, descriptor(right, 0, i64)), loop, different);
		at(loop);
		auto index = LLVMBuildPhi(builder, i64, "index");
		const auto last_left = LLVMBuildPhi(builder, i64, "last.left.tuple");
		const auto last_right = LLVMBuildPhi(builder, i64, "last.right.tuple");
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, index, count), equal, budget);
		at(budget);
		const auto available = LLVMBuildLoad2(builder, i64, remaining, "");
		LLVMBuildCondBr(builder, cmp(LLVMIntNE, available, c64(0)), field, limit);
		at(field);
		LLVMBuildStore(builder, LLVMBuildSub(builder, available, c64(1), ""), remaining);
		const auto read = [&](LLVMValueRef data) {
			return LLVMBuildLoad2(builder, slot, LLVMBuildInBoundsGEP2(builder, slot, data, &index, 1, ""), "");
		};
		const auto lhs = read(left_data);
		const auto rhs = read(right_data);
		const auto type = LLVMBuildExtractValue(builder, lhs, 1, "");
		const auto matching = cmp(LLVMIntEQ, type, LLVMBuildExtractValue(builder, rhs, 1, ""));
		LLVMBuildCondBr(builder, matching, compare_value, different);
		at(compare_value);
		const auto a = LLVMBuildExtractValue(builder, lhs, 0, "");
		const auto b = LLVMBuildExtractValue(builder, rhs, 0, "");
		const auto is_tuple = LLVMBuildAnd(builder, cmp(LLVMIntUGE, type, c64(jit_tuple_type_base)),
			cmp(LLVMIntULT, type, c64(jit_closure_type_base)), "");
		LLVMBuildCondBr(builder, cmp(LLVMIntEQ, type, c64(static_cast<std::uint64_t>(basetype_t::string_))), text, non_text);
		at(text);
		LLVMValueRef args[] = {a, b};
		const auto same = LLVMBuildCall2(builder, support.comparison_type, support.equals, args, 2, "");
		LLVMBuildCondBr(builder, same, advance, different);
		at(non_text);
		LLVMBuildCondBr(builder, is_tuple, tuple, scalar);
		at(tuple);
		const auto repeated = LLVMBuildAnd(builder, cmp(LLVMIntEQ, a, last_left), cmp(LLVMIntEQ, b, last_right), "");
		LLVMBuildCondBr(builder, repeated, advance, nested_compare);
		at(nested_compare);
		LLVMValueRef nested_args[] = {a, b, remaining};
		const auto nested = LLVMBuildCall2(builder, comparison_type, equals, nested_args, 3, "");
		const auto branch = LLVMBuildSwitch(builder, nested, limit, 2);
		LLVMAddCase(branch, LLVMConstInt(i32, 0, false), different);
		LLVMAddCase(branch, LLVMConstInt(i32, 1, false), advance);
		at(scalar);
		const auto floating = LLVMBuildAnd(builder, cmp(LLVMIntUGE, type, c64(static_cast<std::uint64_t>(basetype_t::float16_))),
			cmp(LLVMIntULE, type, c64(static_cast<std::uint64_t>(basetype_t::float64_))), "");
		const auto numbers = LLVMBuildFCmp(builder, LLVMRealOEQ, LLVMBuildBitCast(builder, a, f64, ""), LLVMBuildBitCast(builder, b, f64, ""), "");
		LLVMBuildCondBr(builder, LLVMBuildSelect(builder, floating, numbers, cmp(LLVMIntEQ, a, b), ""), advance, different);
		at(advance);
		const auto next = LLVMBuildAdd(builder, index, c64(1), "");
		// Shared fields can reference the same nested tuple pair multiple times.
		const auto next_left = LLVMBuildSelect(builder, is_tuple, a, last_left, "");
		const auto next_right = LLVMBuildSelect(builder, is_tuple, b, last_right, "");
		LLVMBuildBr(builder, loop);
		LLVMValueRef indices[] = {c64(0), next};
		LLVMValueRef left_pairs[] = {c64(0), next_left};
		LLVMValueRef right_pairs[] = {c64(0), next_right};
		LLVMBasicBlockRef previous[] = {layout, advance};
		LLVMAddIncoming(index, indices, previous, 2);
		LLVMAddIncoming(last_left, left_pairs, previous, 2);
		LLVMAddIncoming(last_right, right_pairs, previous, 2);
		at(equal);
		LLVMBuildRet(builder, LLVMConstInt(i32, 1, false));
		at(different);
		LLVMBuildRet(builder, LLVMConstNull(i32));
		at(limit);
		LLVMBuildRet(builder, LLVMConstInt(i32, 2, false));
	}

	jit_status append_native_output(std::string *output, std::uint64_t bits, std::uint32_t newline) noexcept
	{
		const auto *text = reinterpret_cast<const jit_string_view *>(static_cast<std::uintptr_t>(bits));
		if (text->size + newline > x::module::max_file_size - output->size())
			return jit_status::output_limit;
		try
		{
			if (text->size != 0)
				output->append(text->data, static_cast<std::size_t>(text->size));
			if (newline)
				output->push_back('\n');
		}
		catch (const std::bad_alloc &)
		{
			return jit_status::output_limit;
		}
		return jit_status::success;
	}

	LLVMValueRef declare_output(LLVMContextRef context, LLVMModuleRef module, LLVMTypeRef descriptor, bool jit)
	{
		const auto i8 = LLVMInt8TypeInContext(context);
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		LLVMTypeRef arguments[] = {pointer, i64, i32};
		const auto type = LLVMFunctionType(i32, arguments, 3, false);
		const auto output = LLVMAddFunction(module, jit ? "xlang_jit_output" : "xlang_native_output", type);
		if (jit)
			return output;

		LLVMSetLinkage(output, LLVMInternalLinkage);
		auto character_type = i32;
		const auto putchar_type = LLVMFunctionType(i32, &character_type, 1, false);
		const auto putchar = LLVMAddFunction(module, "putchar", putchar_type);
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		const auto block = [&](const char *name) { return LLVMAppendBasicBlockInContext(context, output, name); };
		const auto at = [&](LLVMBasicBlockRef position) { LLVMPositionBuilderAtEnd(builder, position); };
		const auto entry = block("entry");
		const auto loop = block("loop");
		const auto byte = block("print.byte");
		const auto finished = block("finished.text");
		const auto new_line = block("print.newline");
		const auto done = block("success");
		const auto error = block("write.error");
		const auto emit_char = [&](LLVMValueRef value, LLVMBasicBlockRef success) {
			const auto result = LLVMBuildCall2(builder, putchar_type, putchar, &value, 1, "");
			LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntSGE, result, LLVMConstNull(i32), ""), success, error);
		};
		at(entry);
		const auto view = LLVMBuildIntToPtr(builder, LLVMGetParam(output, 1), pointer, "");
		const auto size = LLVMBuildLoad2(builder, i64, LLVMBuildStructGEP2(builder, descriptor, view, 0, ""), "");
		const auto data = LLVMBuildLoad2(builder, pointer, LLVMBuildStructGEP2(builder, descriptor, view, 1, ""), "");
		LLVMBuildBr(builder, loop);
		at(loop);
		auto offset = LLVMBuildPhi(builder, i64, "index");
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntULT, offset, size, ""), byte, finished);
		at(byte);
		const auto address = LLVMBuildInBoundsGEP2(builder, i8, data, &offset, 1, "");
		const auto next = LLVMBuildAdd(builder, offset, LLVMConstInt(i64, 1, false), "");
		emit_char(LLVMBuildZExt(builder, LLVMBuildLoad2(builder, i8, address, ""), i32, ""), loop);
		LLVMValueRef indices[] = {LLVMConstNull(i64), next};
		LLVMBasicBlockRef previous[] = {entry, byte};
		LLVMAddIncoming(offset, indices, previous, 2);
		at(finished);
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntNE, LLVMGetParam(output, 2), LLVMConstNull(i32), ""), new_line, done);
		at(new_line);
		emit_char(LLVMConstInt(i32, '\n', false), done);
		at(done);
		LLVMBuildRet(builder, LLVMConstNull(i32));
		at(error);
		LLVMBuildRet(builder, LLVMConstInt(i32, static_cast<std::uint32_t>(jit_status::output_error), false));
		return output;
	}

	LLVMValueRef declare_class_matching(LLVMContextRef context, LLVMModuleRef module, const x::module &source)
	{
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto boolean = LLVMInt1TypeInContext(context);
		LLVMTypeRef params[] = {i64, i64};
		const auto matches = LLVMAddFunction(module, "xlang_native_class_matches", LLVMFunctionType(boolean, params, 2, false));
		LLVMSetLinkage(matches, LLVMInternalLinkage);
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		const auto block = [&](const char *name) { return LLVMAppendBasicBlockInContext(context, matches, name); };
		const auto number = [&](std::uint64_t value) { return LLVMConstInt(i64, value, false); };
		const auto entry = block("entry");
		const auto test_expected = block("check.expected");
		const auto test_null = block("check.null");
		const auto dispatch = block("class");
		const auto accepted = block("accepted");
		const auto rejected = block("rejected");
		const auto actual = LLVMGetParam(matches, 0);
		const auto expected = LLVMGetParam(matches, 1);
		LLVMPositionBuilderAtEnd(builder, entry);
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, actual, expected, ""), accepted, test_expected);
		LLVMPositionBuilderAtEnd(builder, test_expected);
		const auto is_class = LLVMBuildAnd(builder,
			LLVMBuildICmp(builder, LLVMIntUGE, expected, number(jit_object_type_base), ""),
			LLVMBuildICmp(builder, LLVMIntULT, expected, number(jit_enum_type_base), ""), "");
		LLVMBuildCondBr(builder, is_class, test_null, rejected);
		LLVMPositionBuilderAtEnd(builder, test_null);
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, actual, number(static_cast<std::uint64_t>(basetype_t::object_)), ""),
			accepted, dispatch);
		LLVMPositionBuilderAtEnd(builder, accepted);
		LLVMBuildRet(builder, LLVMConstInt(boolean, 1, false));
		LLVMPositionBuilderAtEnd(builder, rejected);
		LLVMBuildRet(builder, LLVMConstNull(boolean));
		LLVMPositionBuilderAtEnd(builder, dispatch);
		const auto classes = LLVMBuildSwitch(builder, actual, rejected, 0);
		for (std::uint32_t index = 0; index < source._type.entries.size(); ++index)
			if (std::holds_alternative<x::module::type_section::class_type>(source._type.entries[index].info))
			{
				std::set<std::uint32_t> parents;
				auto ancestor = index;
				for (std::uint32_t depth = 0; ancestor != no_module_index; ++depth)
				{
					if (depth >= max_inheritance_depth)
						throw std::runtime_error("invalid class inheritance chain");
					const auto &layout = class_type(source, ancestor);
					parents.insert(layout.interface_indices.begin(), layout.interface_indices.end());
					ancestor = layout.base_index;
					if (ancestor != no_module_index)
						parents.insert(ancestor);
				}
				if (parents.empty())
					continue;
				const auto check = block("assignable");
				LLVMAddCase(classes, number(jit_object_type_base + index), check);
				LLVMPositionBuilderAtEnd(builder, check);
				const auto selected = LLVMBuildSwitch(builder, expected, rejected, static_cast<unsigned>(parents.size()));
				for (const auto parent : parents)
					LLVMAddCase(selected, number(jit_object_type_base + parent), accepted);
			}
		return matches;
	}

	void declare_task_support(LLVMContextRef context, LLVMModuleRef module, native_support &support, bool generators)
	{
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto function = [&](const char *name, LLVMTypeRef result, std::initializer_list<LLVMTypeRef> arguments) {
			auto types = std::vector<LLVMTypeRef>(arguments);
			return LLVMAddFunction(module, name, LLVMFunctionType(result, types.data(), static_cast<unsigned>(types.size()), false));
		};
		support.run_tasks = function("xlang_native_run_tasks", i32,
			{pointer, pointer, pointer, pointer, i32, i32, pointer, pointer, pointer});
		support.spawn_task = function("xlang_native_spawn_task", i32, {pointer, pointer, pointer, i32, i32, pointer});
		support.sleep_task = function("xlang_native_sleep_task", i32, {pointer, i32, i32, pointer});
		support.await_task = function("xlang_native_await_task", i32, {pointer, pointer, pointer});
		support.yield_task = function("xlang_native_yield_task", i32, {pointer});
		if (generators)
		{
			support.create_generator = function("xlang_native_create_generator", i32, {pointer, pointer, pointer, i32, i32, pointer});
			support.resume_generator = function("xlang_native_resume_generator", i32, {pointer, pointer, i32, pointer});
			support.generator_current = function("xlang_native_generator_current", i32, {pointer, pointer, pointer});
			support.yield_generator = function("xlang_native_yield_generator", i32, {pointer, pointer});
		}
		const auto copy = function("xlang_native_copy_task_slot", LLVMVoidTypeInContext(context), {pointer, pointer, pointer});
		support.copy_task_slot = copy;
		LLVMSetLinkage(copy, LLVMInternalLinkage);
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> owner(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = owner.get();
		LLVMPositionBuilderAtEnd(builder, LLVMAppendBasicBlockInContext(context, copy, "entry"));
		LLVMValueRef args[] = {LLVMGetParam(copy, 0), LLVMBuildLoad2(builder, slot_type(context), LLVMGetParam(copy, 1), ""),
			LLVMGetParam(copy, 2)};
		LLVMBuildCall2(builder, LLVMGlobalGetValueType(support.assign), support.assign, args, 3, "");
		LLVMBuildRetVoid(builder);
	}

	LLVMValueRef run_native_entry(LLVMContextRef context, LLVMBuilderRef builder, LLVMValueRef entry,
		const native_support &support, std::span<LLVMValueRef, 7> arguments)
	{
		if (!support.run_tasks)
			return LLVMBuildCall2(builder, native_abi(context), entry, arguments.data(), 7, "");
		LLVMValueRef task_arguments[9] = {entry, support.copy_task_slot};
		std::ranges::copy(arguments, task_arguments + 2);
		return LLVMBuildCall2(builder, LLVMGlobalGetValueType(support.run_tasks), support.run_tasks, task_arguments, 9, "");
	}

	native_support declare_native_support(LLVMContextRef context, LLVMModuleRef module, const x::module &source,
		native_types &types, const std::vector<std::optional<bytecode_function>> &functions, native_methods methods, bool jit)
	{
		const auto i8 = LLVMInt8TypeInContext(context);
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto boolean = LLVMInt1TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		LLVMTypeRef fields[] = {i64, pointer, i64, pointer};
		const auto descriptor = LLVMStructTypeInContext(context, fields, 4, false);
		LLVMTypeRef parameters[] = {i64, i64};
		const auto type = LLVMFunctionType(boolean, parameters, 2, false);
		const auto equals = LLVMAddFunction(module, "xlang_native_string_equal", type);
		LLVMSetLinkage(equals, LLVMInternalLinkage);
		native_support strings{type, equals, std::vector<LLVMValueRef>(source._string.strings.size())};
		const auto literal = [&](const std::string &name, std::string_view text) {
			const auto bytes = LLVMConstStringInContext2(context, text.data(), text.size(), true);
			const auto data = LLVMAddGlobal(module, LLVMTypeOf(bytes), (name + "_bytes").c_str());
			LLVMSetInitializer(data, bytes);
			LLVMSetLinkage(data, LLVMPrivateLinkage);
			LLVMSetGlobalConstant(data, true);
			const auto view = LLVMAddGlobal(module, descriptor, name.c_str());
			LLVMValueRef values[] = {LLVMConstInt(i64, text.size(), false), data,
				LLVMConstInt(i64, jit_string_view::borrowed, false), LLVMConstNull(pointer)};
			LLVMSetInitializer(view, LLVMConstNamedStruct(descriptor, values, 4));
			LLVMSetLinkage(view, LLVMPrivateLinkage);
			LLVMSetGlobalConstant(view, true);
			return view;
		};
		strings.methods = std::move(methods);
		LLVMTypeRef aggregate_fields[] = {i64, pointer, i64, i64, i64, pointer};
		strings.aggregate_descriptor = LLVMStructTypeInContext(context, aggregate_fields, 6, false);
		bool uses_concat = false;
		bool uses_output = false;
		bool uses_arrays = false;
		bool writes_arrays = false;
		bool uses_tuples = false;
		bool constructs_tuples = false;
		bool constructs_closures = false;
		bool constructs_objects = false;
		bool writes_objects = false;
		bool uses_tasks = false;
		bool uses_generators = false;
		for (const auto &function : functions)
			if (function)
			{
				uses_tuples |= is_native_tuple(function->result) || std::ranges::any_of(function->parameters, is_native_tuple);
				for (const auto &instruction : function->instructions)
					if (instruction.opcode == op::spawn_task_ || instruction.opcode == op::spawn_method_ || instruction.opcode == op::await_typed_task_ ||
						instruction.opcode == op::sleep_task_ || instruction.opcode == op::yield_task_)
						uses_tasks = true;
					else if (instruction.opcode == op::new_generator_ || instruction.opcode == op::new_async_generator_ ||
						instruction.opcode == op::next_generator_ || instruction.opcode == op::close_generator_ ||
						instruction.opcode == op::yield_generator_ || instruction.opcode == op::generator_current_)
						uses_generators = true;
					else if (instruction.opcode == op::throw_)
						strings.throws = true;
					else if (instruction.opcode == op::ldelem_ || instruction.opcode == op::ldtuple_)
						uses_tuples = true;
					else if (instruction.opcode == op::concat_str_)
						uses_concat = true;
					else if (instruction.opcode == op::newarr_)
						uses_arrays = true;
					else if (instruction.opcode == op::stelem_)
						writes_arrays = true;
					else if (instruction.opcode == op::newtuple_)
					{
						constructs_tuples = true;
						uses_tuples = true;
						if (strings.tuple_fields.empty())
							strings.tuple_fields.resize(source._type.entries.size());
						strings.tuple_fields[instruction.operand] = types.get(instruction.operand).elements;
					}
					else if (instruction.opcode == op::newclosure_)
					{
						constructs_closures = true;
						auto &targets = strings.closure_targets[instruction.extra];
						if (std::ranges::find(targets, instruction.operand) == targets.end())
							targets.push_back(instruction.operand);
						const auto count = functions[instruction.operand]->parameters.size();
						strings.max_indirect_parameters = std::max(strings.max_indirect_parameters,
							static_cast<std::uint32_t>(count));
					}
					else if (instruction.opcode == op::newobj_)
					{
						constructs_objects = true;
						auto &fields = strings.object_fields[instruction.operand];
						if (fields.empty())
							for (const auto index : class_type(source, instruction.operand).member_indices)
							{
								const auto field = types.field(index);
								const auto field_type = !field.is_mutable ? basetype_t::void_ : is_native_object(field.type)
									? basetype_t::object_ : static_cast<std::uint64_t>(field.type) < jit_array_type_base
									? field.type : basetype_t::void_;
								fields.push_back(field_type);
							}
					}
					else if (instruction.opcode == op::ldfield_ || instruction.opcode == op::stfield_)
					{
						writes_objects |= instruction.opcode == op::stfield_;
						const auto field = types.field(instruction.operand);
						uses_tuples |= instruction.opcode == op::ldfield_ && is_native_tuple(field.type);
						strings.fields.try_emplace(instruction.operand, field);
					}
					else if (instruction.opcode == op::cast_)
					{
						const auto &info = source._type.entries[instruction.operand].info;
						if (const auto *enumeration = std::get_if<x::module::type_section::enum_type>(&info))
							strings.enum_values.try_emplace(instruction.operand, enumeration->values);
					}
					else if ((instruction.opcode == op::ldglobal_ || instruction.opcode == op::stglobal_) &&
						instruction.operand < source._global.entries.size())
					{
						const auto type = native_global_type(types, source._global.entries[instruction.operand]);
						uses_tuples |= type && is_native_tuple(*type);
					}
					else if (const auto index = math_index(instruction))
					{
						const auto &operation = math_functions[*index];
						if (!strings.math[*index])
						{
							const auto f64 = LLVMDoubleTypeInContext(context);
							LLVMTypeRef parameters[] = {f64, f64};
							const auto signature = LLVMFunctionType(f64, parameters, operation.arguments, false);
							const auto symbol = jit ? std::string("xlang_jit_math_") + operation.symbol : operation.symbol;
							strings.math[*index] = LLVMAddFunction(module, symbol.c_str(), signature);
						}
						if (operation.checked && !strings.numeric_error)
						{
							strings.numeric_error = literal("xlang_math_error", "numeric result is outside the finite float64 domain");
							strings.throws = true;
						}
					}
					else if (output_newline(instruction))
						uses_output = true;
					else if (instruction.opcode == op::ldc_str_ && !strings.literals.at(instruction.operand))
					{
						const auto index = instruction.operand;
						strings.literals[index] = literal("xlang_string_" + std::to_string(index), source._string.strings[index]);
					}
			}

		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> context_builder(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		const auto builder = context_builder.get();
		const auto entry = LLVMAppendBasicBlockInContext(context, equals, "entry");
		const auto sizes = LLVMAppendBasicBlockInContext(context, equals, "sizes");
		const auto loop = LLVMAppendBasicBlockInContext(context, equals, "compare.bytes");
		const auto bytes = LLVMAppendBasicBlockInContext(context, equals, "load.bytes");
		const auto equal = LLVMAppendBasicBlockInContext(context, equals, "equal");
		const auto different = LLVMAppendBasicBlockInContext(context, equals, "different");
		LLVMPositionBuilderAtEnd(builder, entry);
		const auto a = LLVMGetParam(equals, 0);
		const auto b = LLVMGetParam(equals, 1);
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, a, b, ""), equal, sizes);
		LLVMPositionBuilderAtEnd(builder, sizes);
		const auto left = LLVMBuildIntToPtr(builder, a, pointer, "");
		const auto right = LLVMBuildIntToPtr(builder, b, pointer, "");
		const auto field = [&](LLVMValueRef address, LLVMTypeRef field_type, unsigned index) {
			return LLVMBuildLoad2(builder, field_type, LLVMBuildStructGEP2(builder, descriptor, address, index, ""), "");
		};
		const auto size = field(left, i64, 0);
		const auto left_data = field(left, pointer, 1);
		const auto right_data = field(right, pointer, 1);
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, size, field(right, i64, 0), ""), loop, different);
		LLVMPositionBuilderAtEnd(builder, loop);
		auto index = LLVMBuildPhi(builder, i64, "");
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, index, size, ""), equal, bytes);
		LLVMPositionBuilderAtEnd(builder, bytes);
		const auto lhs = LLVMBuildLoad2(builder, i8, LLVMBuildInBoundsGEP2(builder, i8, left_data, &index, 1, ""), "");
		const auto rhs = LLVMBuildLoad2(builder, i8, LLVMBuildInBoundsGEP2(builder, i8, right_data, &index, 1, ""), "");
		const auto next = LLVMBuildAdd(builder, index, LLVMConstInt(i64, 1, false), "");
		LLVMBuildCondBr(builder, LLVMBuildICmp(builder, LLVMIntEQ, lhs, rhs, ""), loop, different);
		LLVMValueRef offsets[] = {LLVMConstInt(i64, 0, false), next};
		LLVMBasicBlockRef predecessors[] = {sizes, bytes};
		LLVMAddIncoming(index, offsets, predecessors, 2);
		LLVMPositionBuilderAtEnd(builder, equal);
		LLVMBuildRet(builder, LLVMConstInt(boolean, 1, false));
		LLVMPositionBuilderAtEnd(builder, different);
		LLVMBuildRet(builder, LLVMConstInt(boolean, 0, false));
		uses_tasks |= uses_generators;
		strings.throws |= uses_tasks;
		if (uses_concat || uses_arrays || writes_arrays || constructs_tuples || constructs_closures || constructs_objects ||
			writes_objects || uses_tasks)
			declare_reference_storage(context, module, descriptor, strings, jit);
		if (uses_arrays || constructs_tuples || constructs_closures || constructs_objects)
			declare_aggregate_storage(context, module, descriptor, strings);
		if (uses_tuples)
			declare_tuple_comparison(context, module, strings);
		if (std::ranges::any_of(source._type.entries, [](const auto &entry) {
			return std::holds_alternative<x::module::type_section::class_type>(entry.info) ||
				std::holds_alternative<x::module::type_section::interface_type>(entry.info);
		}))
			strings.class_matches = declare_class_matching(context, module, source);
		if (uses_output)
			strings.print = declare_output(context, module, descriptor, jit);
		if (uses_tasks)
			declare_task_support(context, module, strings, uses_generators);
		return strings;
	}

	std::vector<call_target> declare_call_graph(LLVMContextRef context, LLVMModuleRef module,
		const std::vector<std::optional<bytecode_function>> &functions, std::uint32_t exported = no_module_index)
	{
		std::vector<call_target> calls(functions.size());
		for (std::size_t i = 0; i < functions.size(); ++i)
			if (functions[i])
			{
				const auto name = exported != no_module_index && i != exported
					? "xlang_nested_" + std::to_string(exported) + "_" + std::to_string(i)
					: "xlang_function_" + std::to_string(i);
				const auto function = LLVMAddFunction(module, name.c_str(), native_abi(context));
				if (i != exported)
					LLVMSetLinkage(function, LLVMInternalLinkage);
				calls[i] = {function, static_cast<int>(functions[i]->parameters.size()), functions[i]->result, functions[i]->parameters};
			}
		return calls;
	}

	std::optional<std::size_t> emit_call_graph(LLVMContextRef context, const std::vector<std::optional<bytecode_function>> &functions,
		std::span<const call_target> calls, const native_support &strings, std::span<const global_slot> globals)
	{
		for (std::size_t i = 0; i < functions.size(); ++i)
			if (functions[i])
			{
				const auto &function = *functions[i];
				const auto layout = analyze(function.instructions, function.locals, function.parameters.size(), function.result,
					calls, globals);
				if (!layout)
					return i;
				ir_function body(context, calls[i].function, function.instructions, *layout,
					function.locals, function.parameters, function.result, calls, strings, globals);
			}
		return {};
	}
}
#endif

#ifdef XLANG_ENABLE_AOT
namespace
{
	bool embedded_scalar(basetype_t type)
	{
		return type == basetype_t::void_ || type == basetype_t::bool_ ||
			integer_format_of(type) || floating_format_of(type);
	}

	bool embedded_instruction(const jit_instruction &instruction)
	{
		switch (instruction.opcode)
		{
		case op::ldc_i32_: case op::ldc_true_: case op::ldc_false_: case op::ldc_wide_integer_: case op::ldc_floating_:
		case op::ldarg_: case op::starg_: case op::ldloc_: case op::stloc_: case op::dup_: case op::dup2_: case op::swap_:
		case op::pop_: case op::jmp_: case op::jz_: case op::ret_: case op::eq_: case op::ne_: case op::lt_: case op::le_:
		case op::gt_: case op::ge_: case op::conv_i32_: case op::convert_integer_: case op::convert_floating_: case op::neg_i32_:
		case op::not_: case op::add_i32_: case op::sub_i32_: case op::mul_i32_: case op::div_i32_: case op::mod_i32_:
		case op::and_: case op::or_: case op::xor_: case op::shl_: case op::shr_: case op::wide_integer_unary_:
		case op::wide_integer_binary_: case op::floating_negate_: case op::floating_binary_: return true;
		case op::call_std_: return math_index(instruction).has_value();
		default: return false;
		}
	}

	std::vector<std::optional<bytecode_function>> embedded_functions(const x::module &source, native_types &types)
	{
		std::vector<std::optional<bytecode_function>> functions(source._function.entries.size());
		for (std::uint32_t index = 0; index < functions.size(); ++index)
		{
			try
			{
				const auto &signature = function_type(source, index);
				const auto numeric = [&source](auto type) {
					const auto value = scalar_type(source, type);
					return value && embedded_scalar(*value);
				};
				if (!std::ranges::all_of(signature.params, numeric) || !std::ranges::all_of(signature.results, numeric))
					continue;
				auto function = read_bytecode_function(source, types, index);
				if (std::ranges::all_of(function.instructions, embedded_instruction) &&
					analyze(function.instructions, function.locals, function.parameters.size(), function.result, {}, {}))
					functions[index] = std::move(function);
			}
			catch (const std::runtime_error &) {}
		}
		return functions;
	}

	void define_embedded_main(LLVMContextRef context, LLVMModuleRef module, const x::module &source,
		std::span<const call_target> calls)
	{
		const auto bytes = x::module::save_to_memory(source);
		if (bytes.size() > x::module::max_file_size)
			throw std::runtime_error("embedded xlang bytecode exceeds the module size limit");
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto i64 = LLVMInt64TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto constant = [module](const char *name, LLVMValueRef value) {
			const auto global = LLVMAddGlobal(module, LLVMTypeOf(value), name);
			LLVMSetLinkage(global, LLVMPrivateLinkage);
			LLVMSetGlobalConstant(global, true);
			LLVMSetInitializer(global, value);
			return global;
		};
		const auto program = constant("xlang_bytecode", LLVMConstStringInContext2(context,
			reinterpret_cast<const char *>(bytes.data()), bytes.size(), true));
		LLVMTypeRef entry_fields[] = {i32, pointer};
		const auto entry_type = LLVMStructTypeInContext(context, entry_fields, std::size(entry_fields), false);
		std::vector<LLVMValueRef> entries;
		for (std::uint32_t index = 0; index < calls.size(); ++index)
			if (calls[index].function)
			{
				LLVMValueRef entry[] = {LLVMConstInt(i32, index, false), calls[index].function};
				entries.push_back(LLVMConstNamedStruct(entry_type, entry, std::size(entry)));
			}
		const auto table = entries.empty() ? LLVMConstNull(pointer) :
			constant("xlang_compiled_entries", LLVMConstArray2(entry_type, entries.data(), entries.size()));
		LLVMTypeRef args[] = {pointer, i64, pointer, i32, pointer};
		const auto launch = LLVMAddFunction(module, "xlang_run_embedded", LLVMFunctionType(i32, args, std::size(args), false));
		LLVMTypeRef main_args[] = {i32, pointer};
		const auto main = LLVMAddFunction(module, "main", LLVMFunctionType(i32, main_args, std::size(main_args), false));
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> builder(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		LLVMPositionBuilderAtEnd(builder.get(), LLVMAppendBasicBlockInContext(context, main, "entry"));
		LLVMValueRef values[] = {program, LLVMConstInt(i64, bytes.size(), false), table,
			LLVMConstInt(i32, entries.size(), false), LLVMGetParam(main, 1)};
		LLVMBuildRet(builder.get(), LLVMBuildCall2(builder.get(), LLVMGlobalGetValueType(launch), launch,
			values, std::size(values), ""));
	}

	void define_main(LLVMContextRef context, LLVMModuleRef module, const call_target &entry, const native_support &strings)
	{
		const auto i32 = LLVMInt32TypeInContext(context);
		const auto pointer = LLVMPointerTypeInContext(context, 0);
		const auto slot = slot_type(context);
		const auto main = LLVMAddFunction(module, "main", LLVMFunctionType(i32, nullptr, 0, false));
		const auto block = LLVMAppendBasicBlockInContext(context, main, "entry");
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> builder(
			LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
		LLVMPositionBuilderAtEnd(builder.get(), block);
		const auto result = LLVMBuildAlloca(builder.get(), slot, "result");
		LLVMBuildStore(builder.get(), LLVMConstNull(slot), result);
		LLVMValueRef used = LLVMConstNull(pointer);
		if (strings.assign)
		{
			const auto memory_usage = memory_usage_type(context);
			used = LLVMBuildAlloca(builder.get(), memory_usage, "memory.usage");
			LLVMBuildStore(builder.get(), LLVMConstNull(memory_usage), used);
		}
		LLVMValueRef arguments[] = {LLVMConstNull(pointer), result, LLVMConstInt(i32, 0, false),
			LLVMConstInt(i32, native_slot_limit, false), LLVMConstNull(pointer), used, LLVMConstNull(pointer)};
		const auto status = run_native_entry(context, builder.get(), entry.function, strings, arguments);
		if (strings.release_arena)
			LLVMBuildCall2(builder.get(), LLVMGlobalGetValueType(strings.release_arena), strings.release_arena, &used, 1, "");
		const auto succeeded = LLVMBuildICmp(builder.get(), LLVMIntEQ, status, LLVMConstInt(i32, 0, false), "");
		const auto encoded = LLVMBuildLoad2(builder.get(), slot, result, "");
		const auto exit_code = LLVMBuildTrunc(builder.get(), LLVMBuildExtractValue(builder.get(), encoded, 0, ""), i32, "");
		LLVMBuildRet(builder.get(), LLVMBuildSelect(builder.get(), succeeded, exit_code, LLVMConstInt(i32, 1, false), ""));
	}
}

x::compile_target x::select_compile_target(std::string_view requested)
{
	if (requested.empty() || requested.find('\0') != std::string_view::npos)
		throw std::runtime_error("invalid native target triple");
	const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> normalized(
		LLVMNormalizeTargetTriple(std::string(requested).c_str()), LLVMDisposeMessage);
	const std::string_view triple(normalized.get());
	const auto first = triple.find('-');
	const auto architecture_name = triple.substr(0, first);
	arch_t architecture;
	if (architecture_name == "x86_64" || architecture_name == "amd64") architecture = arch_t::x64;
	else if (architecture_name == "aarch64" || architecture_name == "arm64") architecture = arch_t::arm64;
	else if (architecture_name == "mips64" || architecture_name == "mips64el") architecture = arch_t::mips64;
	else if (architecture_name == "riscv64") architecture = arch_t::risc64;
	else throw std::runtime_error("unsupported native target architecture: " + std::string(architecture_name));
	const auto vendor = first == std::string_view::npos ? first : triple.find('-', first + 1);
	if (vendor == std::string_view::npos) throw std::runtime_error("native target triple requires a platform");
	const auto system_and_environment = triple.substr(vendor + 1);
	const auto system = system_and_environment.substr(0, system_and_environment.find('-'));
	platform_t platform;
	if (system.starts_with("windows")) platform = platform_t::windows;
	else if (system.starts_with("darwin") || system.starts_with("macos")) platform = platform_t::macos;
	else if (system.starts_with("ios")) platform = platform_t::ios;
	else if (system.starts_with("linux"))
		platform = system_and_environment.find("-android") == std::string_view::npos ? platform_t::linux : platform_t::android;
	else throw std::runtime_error("unsupported native target platform: " + std::string(system));
	return {std::string(triple), architecture, platform};
}

std::vector<std::byte> x::emit_native_object(const module &source, std::string_view requested_target, bool with_vm)
{
	const auto entry = module_function_record(source, entry_section_name);
	if (!entry || !source._import.modules.empty())
		throw std::runtime_error("native compilation requires an application without binary module imports");

	const auto names = module_function_names(source);
	native_types types(source);
	native_methods methods;
	const auto &entry_signature = function_type(source, *entry);
	if (!entry_signature.params.empty() || entry_signature.results.size() > 1 ||
		(!entry_signature.results.empty() && scalar_type(source, entry_signature.results.front()) != basetype_t::int32_))
		throw std::runtime_error("native entry must take no arguments and return int32 or void");
	const auto functions = with_vm ? embedded_functions(source, types) : read_call_graph(source, types, *entry, methods);

	static const bool initialized = [] {
		LLVMInitializeAllTargetInfos();
		LLVMInitializeAllTargets();
		LLVMInitializeAllTargetMCs();
		LLVMInitializeAllAsmPrinters();
		return true;
	}();
	(void)initialized;
	const std::unique_ptr<LLVMOpaqueContext, decltype(&LLVMContextDispose)> context(LLVMContextCreate(), LLVMContextDispose);
	const std::unique_ptr<LLVMOpaqueModule, decltype(&LLVMDisposeModule)> module(
		LLVMModuleCreateWithNameInContext("xlang_aot", context.get()), LLVMDisposeModule);
	const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> host(
		requested_target.empty() ? LLVMGetDefaultTargetTriple() : nullptr, LLVMDisposeMessage);
	const auto triple = requested_target.empty() ? std::string(host.get()) : std::string(requested_target);
	LLVMSetTarget(module.get(), triple.c_str());

	LLVMTargetRef target;
	char *error = nullptr;
	if (LLVMGetTargetFromTriple(triple.c_str(), &target, &error))
	{
		const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> message(error, LLVMDisposeMessage);
		throw std::runtime_error(std::string("could not find native LLVM target: ") + message.get());
	}
	const std::unique_ptr<LLVMOpaqueTargetMachine, decltype(&LLVMDisposeTargetMachine)> machine(
		LLVMCreateTargetMachine(target, triple.c_str(), "generic", "", LLVMCodeGenLevelDefault, LLVMRelocPIC,
			LLVMCodeModelDefault), LLVMDisposeTargetMachine);
	if (!machine)
		throw std::runtime_error("could not create a native LLVM target machine");
	const std::unique_ptr<LLVMOpaqueTargetData, decltype(&LLVMDisposeTargetData)> data_layout(
		LLVMCreateTargetDataLayout(machine.get()), LLVMDisposeTargetData);
	if (!requested_target.empty() && LLVMPointerSize(data_layout.get()) != 8)
		throw std::runtime_error("the native target must use 64-bit pointers");
	LLVMSetModuleDataLayout(module.get(), data_layout.get());

	const auto slot = slot_type(context.get());
	std::vector<global_slot> globals(with_vm ? 0 : source._global.entries.size());
	for (std::size_t i = 0; i < globals.size(); ++i)
	{
		const auto &entry = source._global.entries[i];
		if (const auto type = native_global_type(types, entry))
		{
			const auto name = "xlang_global_" + std::to_string(i);
			const auto storage = LLVMAddGlobal(module.get(), slot, name.c_str());
			LLVMSetLinkage(storage, LLVMInternalLinkage);
			LLVMSetInitializer(storage, LLVMConstNull(slot));
			globals[i] = {storage, *type, entry.is_mutable};
		}
	}

	const auto calls = declare_call_graph(context.get(), module.get(), functions);
	const auto strings = declare_native_support(context.get(), module.get(), source, types, functions, std::move(methods), false);
	if (!with_vm && !strings.run_tasks && triple.find("windows-msvc") != std::string::npos)
	{
		constexpr std::string_view option = "/DEFAULTLIB:libcmt";
		auto library = LLVMMDStringInContext2(context.get(), option.data(), option.size());
		const auto directives = LLVMMDNodeInContext2(context.get(), &library, 1);
		LLVMAddNamedMetadataOperand(module.get(), "llvm.linker.options", LLVMMetadataAsValue(context.get(), directives));
	}
	if (const auto unsupported = emit_call_graph(context.get(), functions, calls, strings, globals))
		throw std::runtime_error("unsupported native bytecode in function '" + std::string(names[*unsupported]) + "'");
	if (with_vm) define_embedded_main(context.get(), module.get(), source, calls);
	else define_main(context.get(), module.get(), calls[*entry], strings);

	error = nullptr;
	const auto invalid = LLVMVerifyModule(module.get(), LLVMReturnStatusAction, &error);
	const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> diagnostic(error, LLVMDisposeMessage);
	if (invalid)
		throw std::runtime_error(std::string("invalid LLVM AOT IR: ") + diagnostic.get());
	const auto options = LLVMCreatePassBuilderOptions();
	const auto failed = LLVMRunPasses(module.get(), optimization_pipeline, machine.get(), options);
	LLVMDisposePassBuilderOptions(options);
	if (failed)
	{
		const std::unique_ptr<char, decltype(&LLVMDisposeErrorMessage)> message(LLVMGetErrorMessage(failed), LLVMDisposeErrorMessage);
		throw std::runtime_error(std::string("LLVM AOT optimization failed: ") + message.get());
	}
	error = nullptr;
	LLVMMemoryBufferRef output = nullptr;
	const auto failed_emit = LLVMTargetMachineEmitToMemoryBuffer(machine.get(), module.get(), LLVMObjectFile, &error, &output);
	const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> message(error, LLVMDisposeMessage);
	const std::unique_ptr<LLVMOpaqueMemoryBuffer, decltype(&LLVMDisposeMemoryBuffer)> buffer(output, LLVMDisposeMemoryBuffer);
	if (failed_emit)
		throw std::runtime_error(std::string("could not emit a native object: ") + message.get());
	const auto *bytes = reinterpret_cast<const std::byte *>(LLVMGetBufferStart(buffer.get()));
	return {bytes, bytes + LLVMGetBufferSize(buffer.get())};
}
#else
x::compile_target x::select_compile_target(std::string_view)
{
	throw std::runtime_error("native compilation requires a build with XLANG_ENABLE_AOT");
}

std::vector<std::byte> x::emit_native_object(const module &, std::string_view, bool)
{
	throw std::runtime_error("native compilation requires a build with XLANG_ENABLE_AOT");
}
#endif

#ifdef XLANG_ENABLE_JIT
struct x::jit_compiler::state
{
	LLVMContextRef context = LLVMContextCreate();
	LLVMExecutionEngineRef engine = nullptr;
	bool memory_symbols_mapped = false;
	bool task_symbols_mapped = false;
	bool generator_symbols_mapped = false;
	std::array<bool, std::size(math_functions)> math_symbols_mapped{};
	bool output_symbols_mapped = false;

	~state()
	{
		if (engine)
			LLVMDisposeExecutionEngine(engine);
		LLVMContextDispose(context);
	}
};

x::jit_compiler::jit_compiler() : _state(std::make_unique<state>())
{
	static const bool initialized = [] {
		LLVMLinkInMCJIT();
		return !LLVMInitializeNativeTarget() && !LLVMInitializeNativeAsmPrinter();
	}();
	if (!initialized)
		throw std::runtime_error("could not initialize the native LLVM target");
	LLVMMCJITCompilerOptions options;
	LLVMInitializeMCJITCompilerOptions(&options, sizeof(options));
	options.OptLevel = 2;
	auto module = LLVMModuleCreateWithNameInContext("xlang_jit", _state->context);
	char *error = nullptr;
	if (LLVMCreateMCJITCompilerForModule(&_state->engine, module, &options, sizeof(options), &error))
	{
		std::unique_ptr<char, decltype(&LLVMDisposeMessage)> detail(error, LLVMDisposeMessage);
		throw std::runtime_error(std::string("could not create LLVM JIT: ") + detail.get());
	}
}

x::jit_entry x::jit_compiler::compile(const module &source, std::uint32_t id)
{
	native_types types(source);
	native_methods methods;
	std::vector<std::optional<bytecode_function>> functions;
	try
	{
		functions = read_call_graph(source, types, id, methods);
	}
	catch (const std::runtime_error &)
	{
		return {};
	}
	const auto name = "xlang_function_" + std::to_string(id);
	std::unique_ptr<LLVMOpaqueModule, decltype(&LLVMDisposeModule)> module(
		LLVMModuleCreateWithNameInContext(name.c_str(), _state->context), LLVMDisposeModule);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> triple(LLVMGetDefaultTargetTriple(), LLVMDisposeMessage);
	LLVMSetTarget(module.get(), triple.get());
	auto data_layout = LLVMGetExecutionEngineTargetData(_state->engine);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> data(LLVMCopyStringRepOfTargetData(data_layout), LLVMDisposeMessage);
	LLVMSetDataLayout(module.get(), data.get());
	const auto calls = declare_call_graph(_state->context, module.get(), functions, id);
	std::vector<global_slot> globals(source._global.entries.size());
	jit_entry compiled;
	for (const auto &function : functions)
		if (function)
			for (const auto &instruction : function->instructions)
				if (instruction.opcode == op::ldglobal_ || instruction.opcode == op::stglobal_)
				{
					const auto index = instruction.operand;
					if (index >= globals.size())
						return {};
					auto &slot = globals[index];
					if (slot.argument != no_module_index)
						continue;
					const auto &entry = source._global.entries[index];
					const auto type = native_global_type(types, entry);
					if (!type)
						return {};
					slot = {nullptr, *type, entry.is_mutable, static_cast<std::uint32_t>(compiled.globals.size())};
					compiled.globals.push_back(index);
				}
	const auto strings = declare_native_support(_state->context, module.get(), source, types, functions, std::move(methods), true);
	if (emit_call_graph(_state->context, functions, calls, strings, globals))
		return {};
	if (strings.run_tasks)
	{
		compiled.schedules_tasks = true;
		const auto entry = calls[id].function;
		const auto task_entry = "xlang_task_entry_" + std::to_string(id);
		LLVMSetValueName2(entry, task_entry.data(), task_entry.size());
		LLVMSetLinkage(entry, LLVMInternalLinkage);
		const auto wrapper = LLVMAddFunction(module.get(), name.c_str(), native_abi(_state->context));
		const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> builder(
			LLVMCreateBuilderInContext(_state->context), LLVMDisposeBuilder);
		LLVMPositionBuilderAtEnd(builder.get(), LLVMAppendBasicBlockInContext(_state->context, wrapper, "entry"));
		LLVMValueRef arguments[7];
		LLVMGetParams(wrapper, arguments);
		LLVMBuildRet(builder.get(), run_native_entry(_state->context, builder.get(), entry, strings, arguments));
	}

	char *error = nullptr;
	const auto invalid = LLVMVerifyModule(module.get(), LLVMReturnStatusAction, &error);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> detail(error, LLVMDisposeMessage);
	if (invalid)
		throw std::runtime_error(std::string("invalid LLVM JIT IR: ") + detail.get());
	const auto options = LLVMCreatePassBuilderOptions();
	const auto failed = LLVMRunPasses(module.get(), optimization_pipeline, nullptr, options);
	LLVMDisposePassBuilderOptions(options);
	if (failed)
	{
		std::unique_ptr<char, decltype(&LLVMDisposeErrorMessage)> message(LLVMGetErrorMessage(failed), LLVMDisposeErrorMessage);
		throw std::runtime_error(std::string("LLVM JIT optimization failed: ") + message.get());
	}
	LLVMAddModule(_state->engine, module.release());
	if (strings.allocate && !_state->memory_symbols_mapped)
	{
		LLVMAddGlobalMapping(_state->engine, strings.allocate, reinterpret_cast<void *>(&std::malloc));
		LLVMAddGlobalMapping(_state->engine, strings.deallocate, reinterpret_cast<void *>(&std::free));
		LLVMAddGlobalMapping(_state->engine, strings.copy, reinterpret_cast<void *>(&std::memcpy));
		_state->memory_symbols_mapped = true;
	}
	if (strings.print && !_state->output_symbols_mapped)
	{
		LLVMAddGlobalMapping(_state->engine, strings.print, reinterpret_cast<void *>(&append_native_output));
		_state->output_symbols_mapped = true;
	}
	for (std::size_t index = 0; index < strings.math.size(); ++index)
		if (strings.math[index] && !_state->math_symbols_mapped[index])
		{
			LLVMAddGlobalMapping(_state->engine, strings.math[index], math_functions[index].host);
			_state->math_symbols_mapped[index] = true;
		}
	if (strings.run_tasks && !_state->task_symbols_mapped)
	{
		LLVMAddGlobalMapping(_state->engine, strings.run_tasks, reinterpret_cast<void *>(&xlang_native_run_tasks));
		LLVMAddGlobalMapping(_state->engine, strings.spawn_task, reinterpret_cast<void *>(&xlang_native_spawn_task));
		LLVMAddGlobalMapping(_state->engine, strings.sleep_task, reinterpret_cast<void *>(&xlang_native_sleep_task));
		LLVMAddGlobalMapping(_state->engine, strings.await_task, reinterpret_cast<void *>(&xlang_native_await_task));
		LLVMAddGlobalMapping(_state->engine, strings.yield_task, reinterpret_cast<void *>(&xlang_native_yield_task));
		_state->task_symbols_mapped = true;
	}
	if (strings.create_generator && !_state->generator_symbols_mapped)
	{
		LLVMAddGlobalMapping(_state->engine, strings.create_generator, reinterpret_cast<void *>(&xlang_native_create_generator));
		LLVMAddGlobalMapping(_state->engine, strings.resume_generator, reinterpret_cast<void *>(&xlang_native_resume_generator));
		LLVMAddGlobalMapping(_state->engine, strings.generator_current, reinterpret_cast<void *>(&xlang_native_generator_current));
		LLVMAddGlobalMapping(_state->engine, strings.yield_generator, reinterpret_cast<void *>(&xlang_native_yield_generator));
		_state->generator_symbols_mapped = true;
	}
	const auto address = LLVMGetFunctionAddress(_state->engine, name.c_str());
	if (address == 0)
		throw std::runtime_error("LLVM JIT could not resolve generated function");
	compiled.invoke = reinterpret_cast<jit_function>(static_cast<std::uintptr_t>(address));
	return compiled;
}

#else
struct x::jit_compiler::state {};

x::jit_compiler::jit_compiler()
{
	throw std::runtime_error("LLVM JIT requires an x runner built with XLANG_ENABLE_JIT");
}

x::jit_entry x::jit_compiler::compile(const module &, std::uint32_t)
{
	return {};
}
#endif

x::jit_compiler::~jit_compiler() = default;
