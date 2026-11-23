#include "jit_compiler.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_JIT
#include <algorithm>
#include <limits>
#include <optional>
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

namespace
{
	using namespace x;
	using op = bytecode_t;

	struct stack_effect
	{
		int pop;
		int push;
	};

	std::optional<stack_effect> effect(op operation, basetype_t result)
	{
		switch (operation)
		{
		case op::ldc_i32_: case op::ldc_true_: case op::ldc_false_: case op::ldloc_: case op::ldarg_:
			return stack_effect{0, 1};
		case op::stloc_: case op::starg_: case op::jz_:
			return stack_effect{1, 0};
		case op::jmp_: return stack_effect{0, 0};
		case op::ret_: return stack_effect{result == basetype_t::void_ ? 0 : 1, 0};
		case op::neg_i32_: case op::not_: return stack_effect{1, 1};
		case op::add_i32_: case op::sub_i32_: case op::mul_i32_: case op::div_i32_: case op::mod_i32_:
		case op::and_: case op::or_: case op::xor_: case op::shl_: case op::shr_:
		case op::eq_: case op::ne_: case op::lt_: case op::le_: case op::gt_: case op::ge_:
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

	struct stack_layout
	{
		std::vector<int> depths;
		int max_depth = 0;
	};

	std::optional<stack_layout> analyze(std::span<const jit_instruction> instructions,
		std::uint32_t locals, std::size_t parameters, basetype_t result)
	{
		constexpr std::size_t max_slots = 1024;
		if (instructions.empty() || instructions.size() > jit_instruction_limit || locals + parameters > max_slots)
			return {};
		for (const auto &inst : instructions)
		{
			if (!effect(inst.opcode, result))
				return {};
			if ((inst.opcode == op::ldloc_ || inst.opcode == op::stloc_) && inst.operand >= locals)
				return {};
			if ((inst.opcode == op::ldarg_ || inst.opcode == op::starg_) && inst.operand >= parameters)
				return {};
		}
		stack_layout layout{std::vector<int>(instructions.size(), -1)};
		std::vector<std::size_t> pending{0};
		layout.depths[0] = 0;
		while (!pending.empty())
		{
			const auto index = pending.back();
			pending.pop_back();
			const auto &inst = instructions[index];
			const auto [pop, push] = *effect(inst.opcode, result);
			const auto before = layout.depths[index];
			const auto after = before - pop + push;
			if (before < pop || (inst.opcode == op::ret_ && before != pop))
				return {};
			layout.max_depth = std::max(layout.max_depth, after);
			if (locals + parameters + layout.max_depth > max_slots)
				return {};
			const auto merge = [&](std::size_t next) {
				if (next >= instructions.size())
					return false;
				if (layout.depths[next] == -1)
				{
					layout.depths[next] = after;
					pending.push_back(next);
				}
				return layout.depths[next] == after;
			};
			if ((inst.opcode == op::jmp_ || inst.opcode == op::jz_) &&
				!merge(find_offset(instructions, inst.operand)))
				return {};
			if (inst.opcode != op::jmp_ && inst.opcode != op::ret_ && !merge(index + 1))
				return {};
		}
		return layout;
	}

	class ir_function
	{
	public:
		ir_function(LLVMContextRef context, LLVMModuleRef module, const char *name,
			std::span<const jit_instruction> instructions, const stack_layout &layout,
			std::uint32_t locals, std::span<const basetype_t> parameters, basetype_t result)
			: _context(context), _builder(LLVMCreateBuilderInContext(context), LLVMDisposeBuilder),
			  _i32(LLVMInt32TypeInContext(context)), _i64(LLVMInt64TypeInContext(context)),
			  _instructions(instructions), _parameters(parameters), _result(result),
			  _operand_base(static_cast<std::uint32_t>(parameters.size()) + locals)
		{
			const auto pointer = LLVMPointerTypeInContext(context, 0);
			LLVMTypeRef signature[] = {pointer, pointer};
			_function = LLVMAddFunction(module, name, LLVMFunctionType(_i32, signature, 2, false));
			const auto entry = block("entry");
			for (auto depth : layout.depths)
				_blocks.push_back(depth < 0 ? nullptr : block("instruction"));

			at(entry);
			const auto count = std::max(std::uint32_t{1}, _operand_base + static_cast<std::uint32_t>(layout.max_depth));
			_slots = LLVMBuildArrayAlloca(builder(), _i64, constant(_i32, count), "slots");
			for (std::uint32_t i = 0; i < parameters.size(); ++i)
				store(i, LLVMBuildLoad2(builder(), _i64, address(LLVMGetParam(_function, 0), i), ""));
			for (std::uint32_t i = static_cast<std::uint32_t>(parameters.size()); i < _operand_base; ++i)
				store(i, constant(_i64, 0));
			LLVMBuildBr(builder(), _blocks.front());

			for (std::size_t i = 0; i < instructions.size(); ++i)
				if (_blocks[i])
				{
					at(_blocks[i]);
					emit(i, _operand_base + static_cast<std::uint32_t>(layout.depths[i]));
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
			return LLVMBuildInBoundsGEP2(builder(), _i64, start, &offset, 1, "");
		}

		LLVMValueRef load(std::uint32_t slot) const
		{
			return LLVMBuildLoad2(builder(), _i64, address(_slots, slot), "");
		}

		void store(std::uint32_t slot, LLVMValueRef value) const
		{
			LLVMBuildStore(builder(), value, address(_slots, slot));
		}

		LLVMValueRef compare(LLVMIntPredicate predicate, LLVMValueRef left, LLVMValueRef right) const
		{
			return LLVMBuildICmp(builder(), predicate, left, right, "");
		}

		void guard(LLVMValueRef condition, jit_status status) const
		{
			const auto success = block("checked");
			const auto failed = block("error");
			LLVMBuildCondBr(builder(), condition, success, failed);
			at(failed);
			LLVMBuildRet(builder(), constant(_i32, static_cast<std::uint32_t>(status)));
			at(success);
		}

		static std::uint64_t tag(basetype_t type)
		{
			return type == basetype_t::bool_ ? jit_boolean_tag : jit_integer_tag;
		}

		void require_tag(LLVMValueRef slot, basetype_t type, jit_status status) const
		{
			auto actual = LLVMBuildAnd(builder(), slot, constant(_i64, UINT64_C(0xffffffff00000000)), "");
			guard(compare(LLVMIntEQ, actual, constant(_i64, tag(type))), status);
		}

		LLVMValueRef pack(LLVMValueRef number, basetype_t type) const
		{
			return LLVMBuildOr(builder(), LLVMBuildZExt(builder(), number, _i64, ""), constant(_i64, tag(type)), "");
		}

		LLVMValueRef number(LLVMValueRef slot, basetype_t type) const
		{
			require_tag(slot, type, jit_status::operand_type);
			return LLVMBuildTrunc(builder(), slot, _i32, "");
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

		LLVMValueRef binary(op operation, LLVMValueRef left, LLVMValueRef right) const
		{
			if (operation == op::eq_ || operation == op::ne_)
				return pack(compare(operation == op::eq_ ? LLVMIntEQ : LLVMIntNE, left, right), basetype_t::bool_);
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
			const auto [offset, operation, arg] = _instructions[index];
			switch (operation)
			{
			case op::ldc_i32_: store(top, constant(_i64, jit_integer_tag | arg)); break;
			case op::ldc_true_: case op::ldc_false_:
				store(top, constant(_i64, jit_boolean_tag | static_cast<unsigned>(operation == op::ldc_true_)));
				break;
			case op::ldarg_: store(top, load(arg)); break;
			case op::ldloc_:
			{
				const auto value = load(static_cast<std::uint32_t>(_parameters.size()) + arg);
				guard(compare(LLVMIntNE, value, constant(_i64, 0)), jit_status::uninitialized_local);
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
			case op::jmp_:
				LLVMBuildBr(builder(), _blocks[find_offset(_instructions, arg)]);
				return;
			case op::jz_:
			{
				const auto condition = number(load(top - 1), basetype_t::bool_);
				LLVMBuildCondBr(builder(), compare(LLVMIntNE, condition, constant(_i32, 0)),
					_blocks[index + 1], _blocks[find_offset(_instructions, arg)]);
				return;
			}
			case op::ret_:
				if (_result != basetype_t::void_)
				{
					const auto value = load(top - 1);
					require_tag(value, _result, jit_status::value_type);
					LLVMBuildStore(builder(), value, LLVMGetParam(_function, 1));
				}
				LLVMBuildRet(builder(), constant(_i32, static_cast<std::uint32_t>(jit_status::success)));
				return;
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
			LLVMBuildBr(builder(), _blocks[index + 1]);
		}

		LLVMContextRef _context;
		std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> _builder;
		LLVMTypeRef _i32;
		LLVMTypeRef _i64;
		std::span<const jit_instruction> _instructions;
		std::span<const basetype_t> _parameters;
		basetype_t _result;
		std::uint32_t _operand_base;
		LLVMValueRef _function;
		LLVMValueRef _slots;
		std::vector<LLVMBasicBlockRef> _blocks;
	};
}

struct x::jit_compiler::state
{
	LLVMContextRef context = LLVMContextCreate();
	LLVMExecutionEngineRef engine = nullptr;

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

x::jit_function x::jit_compiler::compile(std::uint32_t id, std::span<const jit_instruction> instructions,
	std::uint32_t locals, std::span<const basetype_t> parameters, basetype_t result)
{
	const auto layout = analyze(instructions, locals, parameters.size(), result);
	if (!layout)
		return nullptr;
	const auto name = "xlang_function_" + std::to_string(id);
	std::unique_ptr<LLVMOpaqueModule, decltype(&LLVMDisposeModule)> module(
		LLVMModuleCreateWithNameInContext(name.c_str(), _state->context), LLVMDisposeModule);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> triple(LLVMGetDefaultTargetTriple(), LLVMDisposeMessage);
	LLVMSetTarget(module.get(), triple.get());
	auto data_layout = LLVMGetExecutionEngineTargetData(_state->engine);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> data(LLVMCopyStringRepOfTargetData(data_layout), LLVMDisposeMessage);
	LLVMSetDataLayout(module.get(), data.get());
	ir_function body(_state->context, module.get(), name.c_str(), instructions, *layout, locals, parameters, result);

	char *error = nullptr;
	const auto invalid = LLVMVerifyModule(module.get(), LLVMReturnStatusAction, &error);
	std::unique_ptr<char, decltype(&LLVMDisposeMessage)> detail(error, LLVMDisposeMessage);
	if (invalid)
		throw std::runtime_error(std::string("invalid LLVM JIT IR: ") + detail.get());
	const auto options = LLVMCreatePassBuilderOptions();
	const auto failed = LLVMRunPasses(module.get(), "function(sroa,instcombine,simplifycfg)", nullptr, options);
	LLVMDisposePassBuilderOptions(options);
	if (failed)
	{
		std::unique_ptr<char, decltype(&LLVMDisposeErrorMessage)> message(LLVMGetErrorMessage(failed), LLVMDisposeErrorMessage);
		throw std::runtime_error(std::string("LLVM JIT optimization failed: ") + message.get());
	}
	LLVMAddModule(_state->engine, module.release());
	const auto address = LLVMGetFunctionAddress(_state->engine, name.c_str());
	if (address == 0)
		throw std::runtime_error("LLVM JIT could not resolve generated function");
	return reinterpret_cast<jit_function>(static_cast<std::uintptr_t>(address));
}

#else
struct x::jit_compiler::state {};

x::jit_compiler::jit_compiler()
{
	throw std::runtime_error("LLVM JIT requires an x runner built with XLANG_ENABLE_JIT");
}

x::jit_function x::jit_compiler::compile(std::uint32_t, std::span<const jit_instruction>, std::uint32_t,
	std::span<const basetype_t>, basetype_t)
{
	return nullptr;
}
#endif

x::jit_compiler::~jit_compiler() = default;
