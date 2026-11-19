#include "interpreter.h"

#include <bit>
#include <limits>
#include <ostream>
#include <stdexcept>

#include "common/bytecode.h"

namespace
{
	using namespace x;
	using opcode = bytecode_t;
	using value = std::variant<std::monostate, std::int32_t, bool, std::string_view>;

	constexpr std::size_t max_frames = 1024;
	constexpr std::size_t max_values = 1024 * 1024;
	constexpr int code_start = sizeof(std::uint32_t);

	[[noreturn]] void invalid(const char *reason)
	{
		throw std::runtime_error(reason);
	}

	struct function
	{
		const std::vector<std::byte> *code;
		std::uint32_t local_count;
		std::vector<basetype_t> parameters;
		basetype_t result = basetype_t::void_;
	};

	std::uint32_t read_u32(const std::vector<std::byte> &code, int &offset)
	{
		std::uint32_t word;
		offset += module::read_u32(code, offset, word);
		return word;
	}

	struct instruction
	{
		opcode op;
		std::uint32_t operand = 0;
	};

	instruction decode(const std::vector<std::byte> &code, int &offset)
	{
		std::uint8_t byte;
		offset += module::read_u8(code, offset, byte);
		const auto op = static_cast<opcode>(byte);
		switch (op)
		{
		case opcode::ldc_i32_: case opcode::ldc_str_:
		case opcode::ldloc_: case opcode::stloc_: case opcode::ldarg_: case opcode::starg_:
		case opcode::jmp_: case opcode::jz_: case opcode::call_: case opcode::callnative_:
			return {op, read_u32(code, offset)};
		case opcode::ret_: case opcode::ldc_true_: case opcode::ldc_false_:
		case opcode::add_i32_: case opcode::sub_i32_: case opcode::mul_i32_:
		case opcode::div_i32_: case opcode::mod_i32_: case opcode::neg_i32_:
		case opcode::eq_: case opcode::ne_: case opcode::lt_: case opcode::le_: case opcode::gt_: case opcode::ge_:
			return {op};
		default:
			invalid("unsupported bytecode instruction");
		}
	}

	basetype_t scalar_type(const module &mod, std::uint32_t index)
	{
		if (index >= mod._type.entries.size())
			invalid("invalid scalar type index");
		const auto &entry = mod._type.entries[index];
		const auto *type = std::get_if<module::type_section::base_type>(&entry.info);
		if (!type || type->name >= mod._string.strings.size())
			invalid("invalid scalar type in function signature");

		const auto &name = mod._string.strings[type->name];
		if (name == "int32") return basetype_t::int32_;
		if (name == "bool") return basetype_t::bool_;
		if (name == "string") return basetype_t::string_;
		invalid("unsupported scalar type in function signature");
	}

	function read_function(const module &mod, const module::function_section::entry &entry, std::size_t remaining_parameters)
	{
		if (entry.type_index >= mod._type.entries.size() || entry.code_index >= mod._code.entries.size())
			invalid("invalid function section index");

		const auto *signature = std::get_if<module::type_section::function_type>(&mod._type.entries[entry.type_index].info);
		if (!signature || signature->results.size() > 1 || signature->params.size() > remaining_parameters)
			invalid("invalid function signature");

		const auto &code = mod._code.entries[entry.code_index].code;
		if (code.size() <= code_start)
			invalid("missing bytecode in function");

		int offset = 0;
		const auto count = read_u32(code, offset);
		if (count > (code.size() - code_start) / 5 || count > max_values)
			invalid("invalid local slot count");
		function result{&code, count, {}};
		for (auto parameter : signature->params)
			result.parameters.push_back(scalar_type(mod, parameter));
		if (!signature->results.empty())
			result.result = scalar_type(mod, signature->results[0]);
		return result;
	}

	void validate_function(const module &mod, const function &fn)
	{
		const auto &code = *fn.code;
		std::vector<bool> boundaries(code.size());
		std::vector<std::uint32_t> jumps;
		int offset = code_start;
		while (static_cast<std::size_t>(offset) < code.size())
		{
			boundaries[offset] = true;
			const auto [op, arg] = decode(code, offset);
			switch (op)
			{
			case opcode::ldloc_: case opcode::stloc_:
				if (arg >= fn.local_count)
					invalid("invalid local slot index");
				break;
			case opcode::ldarg_: case opcode::starg_:
				if (arg >= fn.parameters.size())
					invalid("invalid argument index");
				break;
			case opcode::ldc_str_:
				if (arg >= mod._string.strings.size())
					invalid("invalid string index");
				break;
			case opcode::call_:
				if (arg >= mod._function.entries.size())
					invalid("invalid call target");
				break;
			case opcode::callnative_:
				if (arg != static_cast<std::uint32_t>(builtin_function::println))
					invalid("unsupported native function");
				break;
			case opcode::jmp_: case opcode::jz_:
				jumps.push_back(arg);
				break;
			default: break;
			}
		}
		for (auto target : jumps)
		{
			if (target >= boundaries.size() || !boundaries[target])
				invalid("jump does not point to an instruction");
		}
	}

	std::uint32_t entry_index(const module &mod)
	{
		const module::custom_section::entry *metadata = nullptr;
		for (const auto &entry : mod._custom.entries)
		{
			if (entry.name == entry_section_name)
			{
				if (metadata)
					invalid("multiple module entry records");
				metadata = &entry;
			}
		}
		if (!metadata || metadata->data.size() != sizeof(std::uint32_t))
			invalid("missing or invalid module entry record");
		int offset = 0;
		const auto index = read_u32(metadata->data, offset);
		if (index >= mod._function.entries.size())
			invalid("invalid module entry function");
		return index;
	}

	void expect_type(const value &input, basetype_t type)
	{
		const bool valid =
			(type == basetype_t::int32_ && std::holds_alternative<std::int32_t>(input)) ||
			(type == basetype_t::bool_ && std::holds_alternative<bool>(input)) ||
			(type == basetype_t::string_ && std::holds_alternative<std::string_view>(input));
		if (!valid)
			invalid("unexpected value type in bytecode");
	}

	std::int32_t checked_int(std::int64_t number)
	{
		if (number < std::numeric_limits<std::int32_t>::min() || number > std::numeric_limits<std::int32_t>::max())
			invalid("int32 arithmetic overflow");
		return static_cast<std::int32_t>(number);
	}

	class interpreter
	{
	public:
		interpreter(const module &mod, std::ostream &output) : _module(mod), _output(output)
		{
			if (mod._version != module_version)
				invalid("unsupported bytecode module version");
			if (!mod._import.modules.empty() || !mod._vtable.entries.empty() || !mod._global.entries.empty()
				|| !mod._member.entries.empty() || !mod._data.entries.empty())
				invalid("unsupported module section in the interpreter");
			if (mod._function.entries.size() != mod._code.entries.size())
				invalid("function and code section sizes differ");
			std::vector<bool> seen_code(mod._code.entries.size());
			std::size_t remaining_parameters = max_values;
			for (const auto &entry : mod._function.entries)
			{
				if (entry.code_index >= seen_code.size() || seen_code[entry.code_index])
					invalid("invalid or duplicate function code index");
				seen_code[entry.code_index] = true;
				auto fn = read_function(mod, entry, remaining_parameters);
				remaining_parameters -= fn.parameters.size();
				validate_function(mod, fn);
				_functions.push_back(std::move(fn));
			}

			const auto &entry = _functions[entry_index(mod)];
			if (!entry.parameters.empty() || (entry.result != basetype_t::int32_ && entry.result != basetype_t::void_))
				invalid("entry function must take no arguments and return int32 or void");
			call(entry);
		}

		std::int32_t run()
		{
			for (;;)
			{
				auto &frame = _frames.back();
				const auto [op, arg] = decode(*frame.target->code, frame.pc);
				switch (op)
				{
				case opcode::ldc_true_: push(true); break;
				case opcode::ldc_false_: push(false); break;
				case opcode::ldc_i32_: push(std::bit_cast<std::int32_t>(arg)); break;
				case opcode::ldc_str_: push(std::string_view(_module._string.strings[arg])); break;
				case opcode::ldloc_:
					if (std::holds_alternative<std::monostate>(frame.locals[arg]))
						invalid("read of uninitialized local slot");
					push(frame.locals[arg]);
					break;
				case opcode::stloc_: frame.locals[arg] = pop(); break;
				case opcode::ldarg_: push(frame.arguments[arg]); break;
				case opcode::starg_:
				{
					auto input = pop();
					expect_type(input, frame.target->parameters[arg]);
					frame.arguments[arg] = input;
					break;
				}
				case opcode::jmp_: frame.pc = static_cast<int>(arg); break;
				case opcode::jz_:
					if (!pop_as<bool>())
						frame.pc = static_cast<int>(arg);
					break;
				case opcode::call_: call(_functions[arg]); break;
				case opcode::callnative_:
					_output << pop_as<std::string_view>() << '\n';
					if (!_output)
						invalid("cannot write standard output");
					break;
				case opcode::ret_:
				{
					const auto result = frame.target->result;
					const auto expects_value = result != basetype_t::void_;
					if (_stack.size() - frame.stack_base != static_cast<std::size_t>(expects_value))
						invalid("invalid operand stack at return");
					value returned;
					if (expects_value)
					{
						returned = pop();
						expect_type(returned, result);
					}
					_slot_count -= frame.locals.size() + frame.arguments.size();
					_frames.pop_back();
					if (_frames.empty())
						return expects_value ? std::get<std::int32_t>(returned) : 0;
					if (expects_value)
						push(returned);
					break;
				}
				case opcode::eq_: case opcode::ne_:
				{
					const auto right = pop();
					const auto left = pop();
					if (left.index() != right.index())
						invalid("cannot compare different types");
					push(op == opcode::eq_ ? left == right : left != right);
					break;
				}
				case opcode::neg_i32_: push(checked_int(-static_cast<std::int64_t>(pop_as<std::int32_t>()))); break;
				default: arithmetic(op); break;
				}
			}
		}

	private:
		struct frame
		{
			const function *target;
			std::size_t stack_base;
			std::vector<value> arguments;
			std::vector<value> locals;
			int pc = code_start;
		};

		void call(const function &target)
		{
			const auto count = target.parameters.size();
			const auto stack_base = _frames.empty() ? 0 : _frames.back().stack_base;
			if (count > _stack.size() - stack_base)
				invalid("not enough arguments on the operand stack");
			const auto slots = count + target.local_count;
			if (_frames.size() >= max_frames || slots > max_values - _slot_count)
				invalid("call stack limit exceeded");
			const auto base = _stack.size() - count;
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_stack[base + i], target.parameters[i]);
			_frames.push_back({&target, base,
				{_stack.begin() + base, _stack.end()}, std::vector<value>(target.local_count)});
			_stack.resize(base);
			_slot_count += slots;
		}

		void push(value input)
		{
			if (_stack.size() == max_values)
				invalid("operand stack limit exceeded");
			_stack.push_back(input);
		}

		value pop()
		{
			if (_stack.size() == _frames.back().stack_base)
				invalid("operand stack underflow");
			const auto input = _stack.back();
			_stack.pop_back();
			return input;
		}

		template<typename T>
		T pop_as()
		{
			const auto input = pop();
			if (const auto *typed = std::get_if<T>(&input))
				return *typed;
			invalid("unexpected operand type");
		}

		void arithmetic(opcode op)
		{
			const std::int64_t right = pop_as<std::int32_t>();
			const std::int64_t left = pop_as<std::int32_t>();
			switch (op)
			{
			case opcode::add_i32_: push(checked_int(left + right)); return;
			case opcode::sub_i32_: push(checked_int(left - right)); return;
			case opcode::mul_i32_: push(checked_int(left * right)); return;
			case opcode::div_i32_:
				if (right == 0)
					invalid("division by zero");
				push(checked_int(left / right));
				return;
			case opcode::mod_i32_:
				if (right == 0)
					invalid("remainder by zero");
				push(checked_int(left % right));
				return;
			case opcode::lt_: push(left < right); return;
			case opcode::le_: push(left <= right); return;
			case opcode::gt_: push(left > right); return;
			case opcode::ge_: push(left >= right); return;
			default: invalid("unsupported arithmetic instruction");
			}
		}

		const module &_module;
		std::ostream &_output;
		std::vector<function> _functions;
		std::vector<frame> _frames;
		std::vector<value> _stack;
		std::size_t _slot_count = 0;
	};
}

std::int32_t x::execute(const module &mod, std::ostream &output)
{
	return interpreter(mod, output).run();
}
