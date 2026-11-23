#include "interpreter.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <deque>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

#include "common/bytecode.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "common/numeric.h"
#include "async_file_io.h"
#include "foreign.h"
#include "gc.h"
#include "jit_compiler.h"
#include "standard_library.h"

namespace
{
	using namespace x;
	using opcode = bytecode_t;
	struct array_storage;
	struct object_storage;
	struct tuple_storage;
	struct closure_storage;
	struct task_storage;
	using array_ref = array_storage *;
	using object_ref = object_storage *;
	using tuple_ref = tuple_storage *;
	using closure_ref = closure_storage *;
	using task_ref = task_storage *;
	struct generator_ref
	{
		task_ref context;
		bool operator==(const generator_ref &) const = default;
	};
	struct string_storage : gc_node
	{
		std::string text;

		string_storage(std::string_view left, std::string_view right, std::size_t &used)
			: gc_node(used, left.size() + right.size())
		{
			text.reserve(left.size() + right.size());
			text.append(left);
			text.append(right);
		}
	};
	struct string_value
	{
		std::string_view text;
		// Literals borrow module storage. Allocated strings keep their heap node.
		string_storage *storage = nullptr;

		bool operator==(const string_value &other) const { return text == other.text; }
	};
	struct enum_value
	{
		std::uint32_t type_index;
		std::int32_t number;
		bool operator==(const enum_value &) const = default;
	};
	struct wide_integer
	{
		basetype_t type;
		std::uint64_t bits;
		bool operator==(const wide_integer &) const = default;
	};
	struct floating_value
	{
		basetype_t type;
		double number;
		bool operator==(const floating_value &) const = default;
	};
	using value = std::variant<std::monostate, std::int32_t, bool, string_value, array_ref, enum_value,
		object_ref, tuple_ref, closure_ref, wide_integer, floating_value, task_ref, generator_ref>;

	void trace_values(std::span<const value> values, const gc_visitor &visit);

	struct object_storage : gc_node
	{
		std::uint32_t type_index;
		std::vector<value> fields;
		object_storage(std::uint32_t type, std::size_t count, std::size_t &used)
			: gc_node(used, count + 1), type_index(type) { fields.reserve(count); }
		void trace(const gc_visitor &visit) const override { trace_values(fields, visit); }
	};

	struct tuple_storage : gc_node
	{
		std::uint32_t type_index;
		std::vector<value> elements;

		tuple_storage(std::uint32_t type, std::span<const value> values, std::size_t &used)
			: gc_node(used, values.size()), type_index(type), elements(values.begin(), values.end()) {}
		void trace(const gc_visitor &visit) const override { trace_values(elements, visit); }
	};

	struct closure_storage : gc_node
	{
		std::uint32_t type_index;
		std::uint32_t target_index;
		std::vector<value> captures;

		closure_storage(std::uint32_t type, std::uint32_t target, std::span<const value> values, std::size_t &used)
			: gc_node(used, values.size() + 1), type_index(type), target_index(target), captures(values.begin(), values.end()) {}
		void trace(const gc_visitor &visit) const override { trace_values(captures, visit); }
	};

	struct value_type
	{
		basetype_t base = basetype_t::void_;
		std::optional<std::uint32_t> array_index;
		std::optional<std::uint32_t> enum_index;
		std::optional<std::uint32_t> object_index;
		std::optional<std::uint32_t> tuple_index;
		std::optional<std::uint32_t> function_index;
		std::optional<std::uint32_t> task_index;
		std::optional<std::uint32_t> generator_index;
		bool operator==(const value_type &) const = default;

		bool is_dynamic() const
		{
			return base == basetype_t::object_ && !array_index && !object_index &&
				!tuple_index && !function_index && !task_index && !generator_index;
		}
	};

	struct array_storage : gc_node
	{
		std::uint32_t type_index;
		value_type element_type;
		std::vector<value> elements;

		array_storage(std::uint32_t index, value_type type, std::size_t count, const value &initial, std::size_t &used)
			: gc_node(used, std::max(std::size_t{1}, count)), type_index(index), element_type(type), elements(count, initial) {}
		void trace(const gc_visitor &visit) const override { trace_values(elements, visit); }
	};

	gc_node *heap_reference(const value &input);

	void trace_values(std::span<const value> values, const gc_visitor &visit)
	{
		for (const auto &item : values)
			if (auto *node = heap_reference(item))
				visit(node);
	}

	constexpr std::size_t max_frames = 1024;
	constexpr std::size_t max_values = 1024 * 1024;
	constexpr int code_start = bytecode_header_size;

	[[noreturn]] void invalid(const char *reason)
	{
		throw std::runtime_error(reason);
	}

	const integer_format &checked_integer_format(std::uint32_t input)
	{
		if (const auto *format = integer_format_of(static_cast<basetype_t>(input)))
			return *format;
		invalid("invalid integer type in bytecode");
	}

	const floating_format &checked_floating_format(std::uint32_t input)
	{
		if (const auto *format = floating_format_of(static_cast<basetype_t>(input)))
			return *format;
		invalid("invalid floating-point type in bytecode");
	}

	floating_value checked_floating(const floating_format &format, double number)
	{
		if (const auto rounded = round_floating(format, number))
			return {format.type, *rounded};
		throw std::runtime_error(std::string(format.name) + " arithmetic overflow");
	}

	struct integer_parts
	{
		std::uint64_t magnitude;
		bool negative;
	};

	integer_parts split_integer(const integer_format &format, std::uint64_t bits)
	{
		const bool negative = format.is_signed && std::bit_cast<std::int64_t>(bits) < 0;
		return {negative ? std::uint64_t{0} - bits : bits, negative};
	}

	[[noreturn]] void integer_overflow(const integer_format &format)
	{
		throw std::runtime_error(std::string(format.name) + " arithmetic overflow");
	}

	value checked_integer(const integer_format &format, integer_parts parts)
	{
		if (parts.magnitude > format.max_magnitude(parts.negative))
			integer_overflow(format);
		const auto bits = parts.negative ? std::uint64_t{0} - parts.magnitude : parts.magnitude;
		if (format.type == basetype_t::int32_)
			return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(bits));
		return wide_integer{format.type, bits};
	}

	std::optional<integer_parts> integer_value(const value &input)
	{
		if (const auto *integer = std::get_if<std::int32_t>(&input))
			return split_integer(*integer_format_of(basetype_t::int32_),
				static_cast<std::uint64_t>(static_cast<std::int64_t>(*integer)));
		if (const auto *integer = std::get_if<wide_integer>(&input))
			return split_integer(*integer_format_of(integer->type), integer->bits);
		return {};
	}

	struct function
	{
		const std::vector<std::byte> *code;
		std::uint32_t local_count;
		std::vector<value_type> parameters;
		value_type result;
		std::optional<foreign_signature> foreign;
	};

	struct exception_handler
	{
		int pc;
		std::size_t stack_size;
		std::size_t cleanup_depth;
		bool is_cleanup;
	};

	struct cleanup_return
	{
		int pc;
		std::size_t stack_size;
		std::size_t handler_count;
		std::optional<value> exception;
	};

	struct frame
	{
		const function *target;
		std::size_t stack_base;
		std::vector<value> arguments;
		std::vector<value> locals;
		int pc = code_start;
		std::vector<exception_handler> handlers;
		std::vector<cleanup_return> cleanups;
	};

	enum class task_status { pending, finished, failed };

	struct generator_state
	{
		std::size_t &slots;
		task_ref caller = nullptr;
		std::optional<int> close_pc;
		std::optional<value> current;
		bool closing = false;
	};

	struct task_storage : gc_node
	{
		std::uint32_t type_index;
		std::uint64_t trace_id = 0;
		task_status status = task_status::pending;
		bool observed = false;
		std::vector<frame> frames;
		std::vector<value> stack;
		std::optional<value> result;
		task_ref awaiting = nullptr;
		std::vector<task_ref> waiters;
		std::optional<generator_state> generator;

		task_storage(std::uint32_t type, std::size_t &used) : gc_node(used, 1), type_index(type) {}

		~task_storage() override
		{
			if (generator)
				for (const auto &frame : frames)
					generator->slots -= frame.locals.size() + frame.arguments.size();
		}

		void trace(const gc_visitor &visit) const override
		{
			trace_values(stack, visit);
			for (const auto &frame : frames)
			{
				trace_values(frame.arguments, visit);
				trace_values(frame.locals, visit);
				for (const auto &cleanup : frame.cleanups)
					if (cleanup.exception)
						visit(heap_reference(*cleanup.exception));
			}
			if (result)
				visit(heap_reference(*result));
			visit(awaiting);
			for (auto *waiter : waiters)
				visit(waiter);
			if (generator)
			{
				visit(generator->caller);
				if (generator->current)
					visit(heap_reference(*generator->current));
			}
		}
	};

	gc_node *heap_reference(const value &input)
	{
		return std::visit([](const auto &item) -> gc_node * {
			using type = std::decay_t<decltype(item)>;
			if constexpr (std::is_pointer_v<type>)
				return item;
			else if constexpr (std::is_same_v<type, string_value>)
				return item.storage;
			else if constexpr (std::is_same_v<type, generator_ref>)
				return item.context;
			else
				return nullptr;
		}, input);
	}

	std::uint32_t read_u32(const std::vector<std::byte> &code, int &offset)
	{
		std::uint32_t word;
		offset += module::read_u32(code, offset, word);
		return word;
	}

	basetype_t scalar_type(const module &mod, std::uint32_t index)
	{
		if (index >= mod._type.entries.size())
			invalid("invalid scalar type index");
		const auto &entry = mod._type.entries[index];
		const auto *type = std::get_if<module::type_section::base_type>(&entry.info);
		if (!type || type->name >= mod._string.strings.size())
			invalid("invalid scalar type in module");

		const auto &name = mod._string.strings[type->name];
		for (const auto &format : integer_formats)
			if (name == format.name)
				return format.type;
		for (const auto &format : floating_formats)
			if (name == format.name)
				return format.type;
		if (name == "bool") return basetype_t::bool_;
		if (name == "string") return basetype_t::string_;
		if (name == "object") return basetype_t::object_;
		invalid("unsupported scalar type in module");
	}

	value_type read_type(const module &mod, std::uint32_t index)
	{
		if (index >= mod._type.entries.size())
			invalid("invalid type index");
		const auto &entry = mod._type.entries[index];
		if (std::holds_alternative<module::type_section::enum_type>(entry.info))
			return {.base = basetype_t::int32_, .enum_index = index};
		if (std::holds_alternative<module::type_section::class_type>(entry.info) ||
			std::holds_alternative<module::type_section::interface_type>(entry.info))
			return {.base = basetype_t::object_, .object_index = index};
		if (std::holds_alternative<module::type_section::tuple_type>(entry.info) ||
			std::holds_alternative<module::type_section::struct_type>(entry.info))
			return {.base = basetype_t::object_, .tuple_index = index};
		if (std::holds_alternative<module::type_section::function_type>(entry.info))
			return {.base = basetype_t::object_, .function_index = index};
		if (std::holds_alternative<module::type_section::task_type>(entry.info))
			return {.base = basetype_t::object_, .task_index = index};
		if (std::holds_alternative<module::type_section::generator_type>(entry.info))
			return {.base = basetype_t::object_, .generator_index = index};
		if (const auto *array = std::get_if<module::type_section::array_type>(&entry.info))
		{
			if (array->dimensions != 1)
				invalid("unsupported array dimensions");
			return {.base = basetype_t::object_, .array_index = index};
		}
		return {scalar_type(mod, index)};
	}

	bool standard_array(const module &mod, std::uint32_t index, standard_type type)
	{
		const auto *array = std::get_if<module::type_section::array_type>(&mod._type.entries.at(index).info);
		const auto expected = type == standard_type::bytes ? basetype_t::byte_ : basetype_t::string_;
		return array && read_type(mod, array->type_index) == value_type{expected};
	}

	const module::type_section::function_type &function_signature(const module &mod, std::uint32_t index)
	{
		if (index < mod._type.entries.size())
			if (const auto *type = std::get_if<module::type_section::function_type>(&mod._type.entries[index].info);
				type && type->results.size() <= 1 && type->params.size() <= max_values)
				return *type;
		invalid("invalid function signature");
	}

	const module::type_section::task_type &task_layout(const module &mod, std::uint32_t index)
	{
		if (index < mod._type.entries.size())
			if (const auto *type = std::get_if<module::type_section::task_type>(&mod._type.entries[index].info))
				return *type;
		invalid("invalid task type");
	}

	value_type task_result(const module &mod, std::uint32_t index)
	{
		const auto result = task_layout(mod, index).result;
		return result == no_module_index ? value_type{} : read_type(mod, result);
	}

	std::uint32_t generator_element(const module &mod, std::uint32_t index)
	{
		const auto *type = std::get_if<module::type_section::generator_type>(&mod._type.entries.at(index).info);
		if (!type || read_type(mod, type->element).base == basetype_t::void_)
			invalid("invalid generator type");
		return type->element;
	}

	const module::type_section::class_type &class_type(const module &mod, std::uint32_t index)
	{
		if (index < mod._type.entries.size())
			if (const auto *type = std::get_if<module::type_section::class_type>(&mod._type.entries[index].info))
				return *type;
		invalid("invalid class type index");
	}

	const module::type_section::interface_type &interface_type(const module &mod, std::uint32_t index)
	{
		if (index < mod._type.entries.size())
			if (const auto *type = std::get_if<module::type_section::interface_type>(&mod._type.entries[index].info))
				return *type;
		invalid("invalid interface type index");
	}

	bool class_is_a(const module &mod, std::uint32_t actual, std::uint32_t expected)
	{
		while (actual != no_module_index)
		{
			if (actual == expected)
				return true;
			const auto &layout = class_type(mod, actual);
			if (std::find(layout.interface_indices.begin(), layout.interface_indices.end(), expected) != layout.interface_indices.end())
				return true;
			actual = layout.base_index;
		}
		return false;
	}

	std::span<const std::uint32_t> class_table(const module &mod, std::uint32_t index)
	{
		const auto table_index = class_type(mod, index).vtable;
		if (table_index == no_module_index)
			return {};
		if (table_index >= mod._vtable.entries.size() || mod._vtable.entries[table_index].type_index != index)
			invalid("invalid class virtual table");
		return mod._vtable.entries[table_index].function_indices;
	}

	std::span<const std::uint32_t> virtual_table(const module &mod, std::uint32_t index)
	{
		const auto table = class_table(mod, index);
		auto size = table.size();
		for (auto contract : class_type(mod, index).interface_indices)
		{
			const auto methods = interface_type(mod, contract).function_indices.size();
			if (methods > size)
				invalid("invalid interface dispatch table");
			size -= methods;
		}
		return table.first(size);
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
		function result{&code, count, {}, {}};
		for (auto parameter : signature->params)
			result.parameters.push_back(read_type(mod, parameter));
		if (!signature->results.empty())
			result.result = read_type(mod, signature->results[0]);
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
			const auto [op, arg, extra, literal] = decode_instruction(code, offset);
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
			case opcode::ldglobal_: case opcode::stglobal_:
				if (arg >= mod._global.entries.size())
					invalid("invalid global index");
				break;
			case opcode::ldc_str_: case opcode::ld_dynamic_field_: case opcode::st_dynamic_field_:
				if (arg >= mod._string.strings.size())
					invalid("invalid string index");
				break;
			case opcode::call_: case opcode::callvirt_: case opcode::callinterface_:
				if (arg >= mod._function.entries.size())
					invalid("invalid call target");
				break;
			case opcode::newclosure_:
				if (arg >= mod._function.entries.size())
					invalid("invalid closure target");
				function_signature(mod, extra);
				break;
			case opcode::spawn_task_:
				if (arg >= mod._function.entries.size())
					invalid("invalid task function");
				task_result(mod, extra);
				break;
			case opcode::new_generator_:
				if (arg >= mod._function.entries.size())
					invalid("invalid generator function");
				generator_element(mod, extra);
				break;
			case opcode::sleep_task_:
				if (task_result(mod, arg).base != basetype_t::void_)
					invalid("timer requires a void task type");
				break;
			case opcode::read_text_task_:
				if (task_result(mod, arg) != value_type{basetype_t::string_})
					invalid("async file read requires a string task type");
				break;
			case opcode::write_text_task_:
				if (task_result(mod, arg) != value_type{})
					invalid("async file write requires a void task type");
				break;
			case opcode::call_indirect_:
				function_signature(mod, arg);
				break;
			case opcode::ldc_wide_integer_:
			{
				const auto &format = checked_integer_format(arg);
				const auto parts = split_integer(format, literal);
				if (format.type == basetype_t::int32_ || parts.magnitude > format.max_magnitude(parts.negative))
					invalid("invalid wide integer literal");
				break;
			}
			case opcode::wide_integer_binary_:
				if (arg >= static_cast<std::uint32_t>(numeric_operation::negate))
					invalid("invalid binary integer operation");
				break;
			case opcode::wide_integer_unary_:
				if (arg < static_cast<std::uint32_t>(numeric_operation::negate) ||
					arg > static_cast<std::uint32_t>(numeric_operation::complement))
					invalid("invalid unary integer operation");
				break;
			case opcode::convert_integer_:
				checked_integer_format(arg);
				break;
			case opcode::ldc_floating_:
			{
				const auto number = std::bit_cast<double>(literal);
				const auto rounded = round_floating(checked_floating_format(arg), number);
				if (!rounded || *rounded != number)
					invalid("invalid floating-point literal");
				break;
			}
			case opcode::floating_binary_:
				if (arg > static_cast<std::uint32_t>(numeric_operation::divide) &&
					(arg < static_cast<std::uint32_t>(numeric_operation::less) ||
					 arg > static_cast<std::uint32_t>(numeric_operation::greater_equal)))
					invalid("invalid floating-point operation");
				break;
			case opcode::convert_floating_:
				checked_floating_format(arg);
				break;
			case opcode::callnative_:
				if (arg != static_cast<std::uint32_t>(builtin_function::println))
					invalid("unsupported native function");
				break;
			case opcode::call_std_:
			{
				if (arg >= std::size(standard_functions))
					invalid("unknown standard library intrinsic");
				const auto result = standard_functions[arg].result;
				if (result == standard_type::bytes || result == standard_type::strings)
				{
					if (extra == no_module_index || !standard_array(mod, extra, result))
						invalid("invalid standard library array result");
				}
				else if (extra != no_module_index)
					invalid("unexpected standard library type index");
				break;
			}
			case opcode::newarr_:
				if (!read_type(mod, arg).array_index)
					invalid("array allocation requires an array type");
				break;
			case opcode::newtuple_:
				if (!read_type(mod, arg).tuple_index)
					invalid("tuple allocation requires a tuple type");
				break;
			case opcode::cast_:
			{
				const auto type = read_type(mod, arg);
				if (!type.enum_index && !type.object_index)
					invalid("cast requires an enum or reference type");
				break;
			}
			case opcode::isinst_: case opcode::trycast_:
				if (!read_type(mod, arg).object_index)
					invalid("reference type required by bytecode");
				break;
			case opcode::dynamic_cast_: case opcode::dynamic_is_:
				read_type(mod, arg);
				break;
			case opcode::dynamic_as_:
			{
				const auto type = read_type(mod, arg);
				if (!type.object_index && !type.is_dynamic())
					invalid("nullable target required by bytecode");
				break;
			}
			case opcode::newobj_:
				class_type(mod, arg);
				break;
			case opcode::ldfield_: case opcode::stfield_:
				if (arg >= mod._member.entries.size())
					invalid("invalid field index");
				break;
			case opcode::jmp_: case opcode::jz_:
			case opcode::enter_catch_: case opcode::enter_cleanup_: case opcode::call_cleanup_: case opcode::yield_generator_:
				jumps.push_back(arg);
				break;
			case opcode::exception_matches_:
				read_type(mod, arg);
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
		bool is_library = false;
		for (const auto &entry : mod._custom.entries)
		{
			if (entry.name == module_initializer_section_name)
				is_library = true;
			if (entry.name == entry_section_name)
			{
				if (metadata)
					invalid("multiple module entry records");
				metadata = &entry;
			}
		}
		if (is_library && !metadata)
			invalid("library module has no executable entry function");
		if (!metadata || metadata->data.size() != sizeof(std::uint32_t))
			invalid("missing or invalid module entry record");
		int offset = 0;
		const auto index = read_u32(metadata->data, offset);
		if (index >= mod._function.entries.size())
			invalid("invalid module entry function");
		return index;
	}

	value_type type_of(const value &input)
	{
		if (std::holds_alternative<std::int32_t>(input)) return {basetype_t::int32_};
		if (const auto *number = std::get_if<wide_integer>(&input)) return {number->type};
		if (const auto *number = std::get_if<floating_value>(&input)) return {number->type};
		if (std::holds_alternative<bool>(input)) return {basetype_t::bool_};
		if (std::holds_alternative<string_value>(input)) return {basetype_t::string_};
		if (const auto *array = std::get_if<array_ref>(&input))
			return {.base = basetype_t::object_, .array_index = (*array)->type_index};
		if (const auto *enumeration = std::get_if<enum_value>(&input))
			return {.base = basetype_t::int32_, .enum_index = enumeration->type_index};
		if (const auto *object = std::get_if<object_ref>(&input))
			return *object ? value_type{.base = basetype_t::object_, .object_index = (*object)->type_index}
				: value_type{basetype_t::object_};
		if (const auto *tuple = std::get_if<tuple_ref>(&input))
			return {.base = basetype_t::object_, .tuple_index = (*tuple)->type_index};
		if (const auto *closure = std::get_if<closure_ref>(&input))
			return {.base = basetype_t::object_, .function_index = (*closure)->type_index};
		if (const auto *task = std::get_if<task_ref>(&input))
			return {.base = basetype_t::object_, .task_index = (*task)->type_index};
		if (const auto *generator = std::get_if<generator_ref>(&input))
			return {.base = basetype_t::object_, .generator_index = generator->context->type_index};
		invalid("unexpected uninitialized value");
	}

	bool equal_values(const value &left, const value &right)
	{
		if (left == right)
			return true;
		const auto *first = std::get_if<tuple_ref>(&left);
		const auto *second = std::get_if<tuple_ref>(&right);
		if (!first || !second)
			return false;

		using pair = std::pair<const tuple_storage *, const tuple_storage *>;
		std::set<pair> visited;
		std::vector<pair> pending{{*first, *second}};
		while (!pending.empty())
		{
			const auto [a, b] = pending.back();
			pending.pop_back();
			if (a->type_index != b->type_index)
				return false;
			if (a == b || !visited.emplace(a, b).second)
				continue;
			for (std::size_t i = 0; i < a->elements.size(); ++i)
			{
				const auto &x = a->elements[i];
				const auto &y = b->elements[i];
				if (x == y)
					continue;
				const auto *x_tuple = std::get_if<tuple_ref>(&x);
				const auto *y_tuple = std::get_if<tuple_ref>(&y);
				if (!x_tuple || !y_tuple)
					return false;
				pending.emplace_back(*x_tuple, *y_tuple);
			}
		}
		return true;
	}

	void expect_type(const module &mod, const value &input, value_type type)
	{
		if (type.is_dynamic() && !std::holds_alternative<std::monostate>(input))
			return;
		if (const auto *object = std::get_if<object_ref>(&input); object && type.object_index)
		{
			if (!*object || class_is_a(mod, (*object)->type_index, *type.object_index))
				return;
		}
		if (type_of(input) != type)
			invalid("unexpected value type in bytecode");
	}

	value default_value(value_type type)
	{
		if (type.object_index || type.is_dynamic())
			return static_cast<object_ref>(nullptr);
		if (type.array_index || type.enum_index || type.tuple_index || type.function_index || type.task_index || type.generator_index)
			return std::monostate{};
		switch (type.base)
		{
		case basetype_t::int32_: return std::int32_t{0};
		case basetype_t::bool_: return false;
		case basetype_t::string_: return string_value{};
		default:
			if (integer_format_of(type.base))
				return wide_integer{type.base, 0};
			if (floating_format_of(type.base))
				return floating_value{type.base, 0.0};
			invalid("unsupported type for default initialization");
		}
	}

	value &element_at(const array_ref &array, std::int32_t index)
	{
		if (index < 0 || static_cast<std::size_t>(index) >= array->elements.size())
			invalid("array index out of bounds");
		return array->elements[index];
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
		interpreter(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
			execution_mode mode, std::ostream *trace = nullptr)
			: _module(mod), _output(output), _trace(trace), _foreign(module_directory), _standard_library(output)
		{
			if (mod._version != module_version)
				invalid("unsupported bytecode module version");
			if (!mod._import.modules.empty() || !mod._data.entries.empty())
				invalid("unsupported module section in the interpreter");
			if (mod._function.entries.size() != mod._code.entries.size())
				invalid("function and code section sizes differ");
			if (_trace)
				_function_names = module_function_names(mod);
			if (mod._global.entries.size() > max_values)
				invalid("global slot limit exceeded");
			for (const auto &declaration : mod._global.entries)
			{
				if (declaration.is_thread || declaration.data_index != no_module_index)
					invalid("unsupported global metadata");
				_global_types.push_back(read_type(mod, declaration.type_index));
			}
			_globals.resize(_global_types.size());
			read_abstract_classes();
			read_public_fields();
			std::vector<std::uint16_t> aggregate_depths(mod._type.entries.size());
			for (std::uint32_t index = 0; index < mod._type.entries.size(); ++index)
			{
				const auto &entry = mod._type.entries[index];
				if (const auto *type = std::get_if<module::type_section::enum_type>(&entry.info);
					type && (type->name >= mod._string.strings.size() || type->values.empty()
					|| !std::is_sorted(type->values.begin(), type->values.end())))
					invalid("invalid enum type in module");
				if (const auto *object = std::get_if<module::type_section::class_type>(&entry.info))
					validate_class(index, *object);
				if (std::holds_alternative<module::type_section::tuple_type>(entry.info) ||
					std::holds_alternative<module::type_section::struct_type>(entry.info) ||
					std::holds_alternative<module::type_section::array_type>(entry.info))
					validate_aggregate(index, aggregate_depths, 0);
				if (std::holds_alternative<module::type_section::generator_type>(entry.info))
					generator_element(mod, index);
				if (const auto *contract = std::get_if<module::type_section::interface_type>(&entry.info))
				{
					if (contract->name >= mod._string.strings.size() ||
						std::any_of(contract->function_indices.begin(), contract->function_indices.end(),
							[&](auto method) { return method >= mod._function.entries.size(); }))
						invalid("invalid interface type metadata");
				}
			}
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
			read_foreign_functions();

			const auto &entry = _functions[entry_index(mod)];
			if (entry.foreign || !entry.parameters.empty() || entry.result.array_index || entry.result.enum_index || entry.result.object_index
				|| (entry.result.base != basetype_t::int32_ && entry.result.base != basetype_t::void_))
				invalid("entry function must take no arguments and return int32 or void");
			if (mode != execution_mode::interpreted)
			{
				_jit = std::make_unique<jit_compiler>();
				_jit_cache.resize(_functions.size());
				_require_native_entry = mode == execution_mode::jit_only;
			}
			_root = keep(std::make_unique<task_storage>(no_module_index, _task_slots));
			_active = _root;
			_pending_tasks.insert(_root);
			call(entry);
		}

		std::int32_t run()
		{
			for (;;)
			{
				if (!_active)
				{
					wake_timers();
					complete_file_tasks();
					if (_ready_tasks.empty())
					{
						if (_timers.empty() && _file_tasks.empty())
							return finish_run();
						if (!_file_tasks.empty())
							_file_io->wait(_timers.empty() ? std::nullopt : std::optional(_timers.begin()->first));
						else
							std::this_thread::sleep_until(_timers.begin()->first);
						continue;
					}
					_active = _ready_tasks.front();
					_ready_tasks.pop_front();
					if (auto *awaited = std::exchange(_active->awaiting, nullptr))
						deliver_task(*awaited);
					if (!_active)
						continue;
				}
				auto &frame = _active->frames.back();
				const auto offset = frame.pc;
				const auto instruction = decode_instruction(*frame.target->code, frame.pc);
				const auto [op, arg, extra, literal] = instruction;
				if (_trace)
					write_trace(frame, offset, instruction);
				switch (op)
				{
				case opcode::ldc_true_: push(true); break;
				case opcode::ldc_false_: push(false); break;
				case opcode::ldc_null_: push(static_cast<object_ref>(nullptr)); break;
				case opcode::ldc_i32_: push(std::bit_cast<std::int32_t>(arg)); break;
				case opcode::ldc_wide_integer_: push(wide_integer{static_cast<basetype_t>(arg), literal}); break;
				case opcode::ldc_floating_: push(floating_value{static_cast<basetype_t>(arg), std::bit_cast<double>(literal)}); break;
				case opcode::ldc_str_: push(string_value{_module._string.strings[arg]}); break;
				case opcode::ldloc_:
					if (std::holds_alternative<std::monostate>(frame.locals[arg]))
						invalid("read of uninitialized local slot");
					push(frame.locals[arg]);
					break;
				case opcode::stloc_: frame.locals[arg] = pop(); break;
				case opcode::ldglobal_:
					if (std::holds_alternative<std::monostate>(_globals[arg]))
						invalid("read of uninitialized global variable");
					push(_globals[arg]);
					break;
				case opcode::stglobal_:
				{
					auto input = pop();
					expect_type(_module, input, _global_types[arg]);
					if (!_module._global.entries[arg].is_mutable &&
						!std::holds_alternative<std::monostate>(_globals[arg]))
						invalid("cannot update a const global variable");
					_globals[arg] = std::move(input);
					break;
				}
				case opcode::ldarg_: push(frame.arguments[arg]); break;
				case opcode::starg_:
				{
					auto input = pop();
					expect_type(_module, input, frame.target->parameters[arg]);
					frame.arguments[arg] = input;
					break;
				}
				case opcode::jmp_: frame.pc = static_cast<int>(arg); break;
				case opcode::jz_:
					if (!pop_as<bool>())
						frame.pc = static_cast<int>(arg);
					break;
				case opcode::call_: call(_functions[arg]); break;
				case opcode::halt_: invalid("cannot execute an abstract method");
				case opcode::callvirt_: case opcode::callinterface_:
				{
					const auto &target = _functions[arg];
					const auto count = target.parameters.size();
					if (count == 0 || !target.parameters[0].object_index || count > _active->stack.size() - frame.stack_base)
						invalid("invalid instance call");
					const auto *object = std::get_if<object_ref>(&_active->stack[_active->stack.size() - count]);
					if (!object || !*object)
						invalid("method call requires a non-null object");
					call(op == opcode::callvirt_ ? dispatch_method(arg, **object) : dispatch_interface(arg, **object));
					break;
				}
				case opcode::callnative_:
					_output << pop_as<string_value>().text << '\n';
					if (!_output)
						invalid("cannot write standard output");
					break;
				case opcode::call_std_: call_standard(arg, extra); break;
				case opcode::newarr_:
					allocate_array(arg);
					break;
				case opcode::newobj_:
					push(allocate_object(arg));
					break;
				case opcode::ldfield_:
				{
					auto &field = field_at(pop_as<object_ref>(), arg);
					if (std::holds_alternative<std::monostate>(field))
						invalid("read of uninitialized field");
					push(field);
					break;
				}
				case opcode::stfield_:
				{
					const auto input = pop();
					auto *object = pop_as<object_ref>();
					auto &field = field_at(object, arg);
					const auto &declaration = _module._member.entries[arg];
					expect_type(_module, input, read_type(_module, declaration.type_index));
					if (!declaration.is_mutable && !std::holds_alternative<std::monostate>(field))
						invalid("cannot overwrite a const field");
					write_managed(*object, field, input);
					break;
				}
				case opcode::ld_dynamic_field_:
				{
					auto *object = pop_dynamic_object();
					const auto index = dynamic_field(*object, arg);
					const auto &field = field_at(object, index);
					if (std::holds_alternative<std::monostate>(field))
						invalid("read of uninitialized field");
					push(field);
					break;
				}
				case opcode::st_dynamic_field_:
				{
					auto input = pop();
					auto *object = pop_dynamic_object();
					const auto index = dynamic_field(*object, arg);
					const auto &declaration = _module._member.entries[index];
					if (!declaration.is_mutable)
						invalid("cannot overwrite a const field");
					const auto type = read_type(_module, declaration.type_index);
					const auto *reference = std::get_if<object_ref>(&input);
					const bool accepts_null = (type.object_index || type.is_dynamic()) && reference && !*reference;
					if (!accepts_null && !matches_type(input, type))
						invalid("value does not match the dynamic field type");
					write_managed(*object, field_at(object, index), std::move(input));
					break;
				}
				case opcode::cast_:
				{
					if (const auto *type = std::get_if<module::type_section::enum_type>(&_module._type.entries[arg].info))
					{
						const auto number = pop_as<std::int32_t>();
						if (!std::binary_search(type->values.begin(), type->values.end(), number))
							invalid("integer does not correspond to a member of the enum");
						push(enum_value{arg, number});
					}
					else
					{
						const auto object = pop_as<object_ref>();
						if (object && !class_is_a(_module, object->type_index, arg))
							invalid("object does not match the requested cast type");
						push(object);
					}
					break;
				}
				case opcode::isinst_: case opcode::trycast_:
				{
					const auto object = pop_as<object_ref>();
					const bool matches = object && class_is_a(_module, object->type_index, arg);
					if (op == opcode::isinst_)
						push(matches);
					else
						push(matches ? object : static_cast<object_ref>(nullptr));
					break;
				}
				case opcode::conv_i32_:
					push(pop_as<enum_value>().number);
					break;
				case opcode::dynamic_cast_: case opcode::dynamic_is_: case opcode::dynamic_as_:
					dynamic_cast_value(op, read_type(_module, arg));
					break;
				case opcode::typeof_:
					reflect_type(pop());
					break;
				case opcode::convert_integer_: convert_integer(checked_integer_format(arg)); break;
				case opcode::wide_integer_binary_: wide_binary(static_cast<numeric_operation>(arg)); break;
				case opcode::wide_integer_unary_: wide_unary(static_cast<numeric_operation>(arg)); break;
				case opcode::convert_floating_: convert_floating(checked_floating_format(arg)); break;
				case opcode::floating_binary_: floating_binary(static_cast<numeric_operation>(arg)); break;
				case opcode::floating_negate_:
				{
					auto operand = pop_as<floating_value>();
					operand.number = -operand.number;
					push(operand);
					break;
				}
				case opcode::arrlen_:
					push(static_cast<std::int32_t>(pop_as<array_ref>()->elements.size()));
					break;
				case opcode::ldelem_:
				{
					const auto index = pop_as<std::int32_t>();
					const auto array = pop_as<array_ref>();
					const auto &element = element_at(array, index);
					if (std::holds_alternative<std::monostate>(element))
						invalid("read of uninitialized array element");
					push(element);
					break;
				}
				case opcode::stelem_:
				{
					const auto input = pop();
					const auto index = pop_as<std::int32_t>();
					const auto array = pop_as<array_ref>();
					expect_type(_module, input, array->element_type);
					write_managed(*array, element_at(array, index), input);
					break;
				}
				case opcode::newtuple_: allocate_tuple(arg); break;
				case opcode::newclosure_: allocate_closure(arg, extra); break;
				case opcode::spawn_task_: case opcode::new_generator_:
					create_coroutine(arg, extra, op == opcode::new_generator_);
					break;
				case opcode::next_generator_: resume_generator(false); break;
				case opcode::close_generator_: resume_generator(true); break;
				case opcode::generator_current_:
				{
					const auto &state = *pop_as<generator_ref>().context->generator;
					if (!state.current)
						invalid("generator has no current value");
					push(*state.current);
					break;
				}
				case opcode::yield_generator_: yield_generator(static_cast<int>(arg)); break;
				case opcode::sleep_task_: sleep_task(arg); break;
				case opcode::read_text_task_: case opcode::write_text_task_:
					submit_file_task(arg, op == opcode::write_text_task_);
					break;
				case opcode::await_task_: await_task(); break;
				case opcode::yield_task_:
					if (_active->generator)
						invalid("a generator cannot suspend as a task");
					_ready_tasks.push_back(_active);
					_active = nullptr;
					break;
				case opcode::call_indirect_: call_indirect(arg); break;
				case opcode::ldtuple_:
				{
					const auto tuple = pop_as<tuple_ref>();
					if (arg >= tuple->elements.size())
						invalid("invalid tuple element index");
					push(tuple->elements[arg]);
					break;
				}
				case opcode::ret_:
				{
					if (!frame.handlers.empty() || !frame.cleanups.empty())
						invalid("return with active exception handlers");
					const auto result = frame.target->result;
					const auto expects_value = result.base != basetype_t::void_;
					if (_active->stack.size() - frame.stack_base != static_cast<std::size_t>(expects_value))
						invalid("invalid operand stack at return");
					value returned;
					if (expects_value)
					{
						returned = pop();
						expect_type(_module, returned, result);
					}
					_slot_count -= frame.locals.size() + frame.arguments.size();
					_active->frames.pop_back();
					if (_active->frames.empty())
						complete_task(expects_value ? std::optional<value>(std::move(returned)) : std::nullopt,
							task_status::finished);
					else if (expects_value)
						push(returned);
					break;
				}
				case opcode::enter_catch_: case opcode::enter_cleanup_:
					if (frame.handlers.size() >= max_frames)
						invalid("exception handler limit exceeded");
					frame.handlers.push_back({static_cast<int>(arg), _active->stack.size(), frame.cleanups.size(),
						op == opcode::enter_cleanup_});
					break;
				case opcode::leave_handler_:
					if (frame.handlers.empty() || frame.handlers.back().cleanup_depth != frame.cleanups.size())
						invalid("no active handler to leave");
					frame.handlers.pop_back();
					break;
				case opcode::throw_:
					throw_exception(pop());
					break;
				case opcode::call_cleanup_:
					enter_cleanup(frame, static_cast<int>(arg), std::nullopt);
					break;
				case opcode::ret_cleanup_:
				{
					if (frame.cleanups.empty() || frame.cleanups.back().stack_size != _active->stack.size() ||
						frame.cleanups.back().handler_count != frame.handlers.size())
						invalid("invalid cleanup return");
					auto resume = std::move(frame.cleanups.back());
					frame.cleanups.pop_back();
					frame.pc = resume.pc;
					if (resume.exception)
						throw_exception(std::move(*resume.exception));
					break;
				}
				case opcode::exception_matches_:
				{
					const auto input = pop();
					const auto type = read_type(_module, arg);
					push(matches_type(input, type) || type.is_dynamic());
					break;
				}
				case opcode::eq_: case opcode::ne_:
				{
					const auto right = pop();
					const auto left = pop();
					push(equal_values(left, right) == (op == opcode::eq_));
					break;
				}
				case opcode::neg_i32_: push(checked_int(-static_cast<std::int64_t>(pop_as<std::int32_t>()))); break;
				case opcode::not_: push(~pop_as<std::int32_t>()); break;
				case opcode::concat_str_: concatenate(); break;
				case opcode::stringify_: stringify(); break;
				default: arithmetic(op); break;
				}
			}
		}

	private:
		void write_trace(const frame &frame, int offset, const decoded_instruction &instruction)
		{
			const auto index = static_cast<std::size_t>(frame.target - _functions.data());
			const auto name = _function_names[index];
			*_trace << std::format("task={} depth={} fn=#{}{}{} {:04}  {}\n", _active->trace_id,
				_active->frames.size(), index, name.empty() ? "" : " ", name, offset, format_instruction(instruction));
			if (!*_trace)
				invalid("cannot write instruction trace");
		}

		void read_foreign_functions()
		{
			bool found_dynamic = false;
			bool found_static = false;
			for (const auto &metadata : _module._custom.entries)
			{
				const auto is_static = metadata.name == static_foreign_functions_section_name;
				if (!is_static && metadata.name != foreign_functions_section_name)
					continue;
				auto &found = is_static ? found_static : found_dynamic;
				if (std::exchange(found, true) || metadata.data.size() % (3 * sizeof(std::uint32_t)) != 0)
					invalid("invalid foreign function metadata");
				int offset = 0;
				while (static_cast<std::size_t>(offset) < metadata.data.size())
				{
					const auto index = read_u32(metadata.data, offset);
					const auto library_index = read_u32(metadata.data, offset);
					const auto symbol_index = read_u32(metadata.data, offset);
					if (index >= _functions.size() || _functions[index].foreign ||
						library_index >= _module._string.strings.size() || symbol_index >= _module._string.strings.size())
						invalid("invalid foreign function index");
					auto &function = _functions[index];
					const auto &library = _module._string.strings[library_index];
					const auto &symbol = _module._string.strings[symbol_index];
					if (library.empty() || symbol.empty() || library.find('\0') != std::string::npos ||
						symbol.find('\0') != std::string::npos)
						invalid("invalid foreign library or symbol name");
					if (is_static)
					{
						if (!valid_static_library_name(library))
							invalid("invalid static foreign library name");
					}
					else
					{
						const auto path = utf8_path(library);
						const auto extension = path.extension();
						if (path.has_root_path() || (extension != ".dll" && extension != ".so" && extension != ".dylib"))
							invalid("invalid foreign library path");
					}
					foreign_signature signature{library, symbol, {}, function.result.base, is_static};
					if (function.result.base != basetype_t::void_ &&
						(!foreign_scalar(function.result.base) || function.result != value_type{function.result.base}))
						invalid("unsupported foreign result type");
					for (const auto &parameter : function.parameters)
					{
						if (!foreign_scalar(parameter.base) || parameter != value_type{parameter.base})
							invalid("unsupported foreign parameter type");
						signature.parameters.push_back(parameter.base);
					}
					function.foreign = std::move(signature);
				}
			}
		}

		void prepare_allocation(std::size_t cost, const std::size_t &used, std::size_t limit,
			const char *failure, std::span<const value> extra_roots = {})
		{
			if (cost > limit)
				invalid(failure);
			const bool near_limit = cost > limit - used;
			if (near_limit || _allocation_debt >= _collection_threshold)
			{
				// Running and suspended task contexts own their slots and pending exceptions.
				_heap.collect([&](const gc_visitor &visit) {
					trace_values(_globals, visit);
					trace_values(extra_roots, visit);
					visit(_root);
					for (auto *producer = _active; producer && producer->generator; producer = producer->generator->caller)
					{
						visit(producer);
						producer->trace(visit);
					}
					for (auto *task : _pending_tasks)
					{
						visit(task);
						// Contexts are mutable on every instruction, so scan them even after promotion.
						task->trace(visit);
					}
					for (auto *task : _failed_tasks)
						visit(task);
				}, near_limit);
				const auto live = _object_slots + _array_slots + _tuple_slots + _closure_slots + _string_bytes + _task_slots;
				_collection_threshold = std::max(std::size_t{1024}, live / 2);
				_allocation_debt = 0;
			}
			if (cost > limit - used)
				invalid(failure);
			_allocation_debt += cost;
		}

		template<class Storage>
		Storage *keep(std::unique_ptr<Storage> node)
		{
			auto *result = node.get();
			_heap.add(std::move(node));
			return result;
		}

		void write_managed(gc_node &owner, value &destination, value input)
		{
			_heap.write_barrier(owner, heap_reference(input));
			destination = std::move(input);
		}

		string_storage *allocate_string(std::string_view left, std::string_view right,
			std::span<const value> extra_roots = {})
		{
			prepare_allocation(left.size() + right.size(), _string_bytes, module::max_file_size,
				"string allocation limit exceeded", extra_roots);
			return keep(std::make_unique<string_storage>(left, right, _string_bytes));
		}

		object_ref pop_dynamic_object()
		{
			const auto input = pop();
			if (const auto *reference = std::get_if<object_ref>(&input); reference && *reference)
				return *reference;
			invalid("dynamic field access requires a non-null class instance");
		}

		std::uint32_t dynamic_field(const object_storage &object, std::uint32_t name) const
		{
			const auto &text = _module._string.strings[name];
			for (auto index : class_type(_module, object.type_index).member_indices)
				if (_public_fields[index] && _module._string.strings[_module._member.entries[index].name] == text)
					return index;
			throw std::runtime_error("no public instance field named '" + text + "'");
		}

		bool matches_type(const value &input, const value_type &type) const
		{
			const auto *object = std::get_if<object_ref>(&input);
			if (object && !*object)
				return false;
			if (type.is_dynamic())
				return !std::holds_alternative<std::monostate>(input);
			if (object && type.object_index)
				return class_is_a(_module, (*object)->type_index, *type.object_index);
			return type_of(input) == type;
		}

		void dynamic_cast_value(opcode op, const value_type &type)
		{
			auto input = pop();
			if (op == opcode::dynamic_is_)
				push(matches_type(input, type));
			else if (op == opcode::dynamic_as_)
				push(matches_type(input, type) ? std::move(input) : value(static_cast<object_ref>(nullptr)));
			else
			{
				const auto *object = std::get_if<object_ref>(&input);
				const bool nullable = type.is_dynamic() || type.object_index.has_value();
				if (!(nullable && object && !*object) && !matches_type(input, type))
					invalid("object value does not match the requested cast type");
				push(std::move(input));
			}
		}

		std::string_view nominal_name(std::uint32_t index) const
		{
			const auto &info = _module._type.entries[index].info;
			std::uint32_t name;
			if (const auto *object = std::get_if<module::type_section::class_type>(&info))
				name = object->name;
			else if (const auto *enumeration = std::get_if<module::type_section::enum_type>(&info))
				name = enumeration->name;
			else if (const auto *record = std::get_if<module::type_section::struct_type>(&info))
				name = record->name;
			else
				name = std::get<module::type_section::interface_type>(info).name;
			auto text = std::string_view(_module._string.strings.at(name));
			const auto separator = text.find(':');
			if (separator != std::string_view::npos && separator > 0 &&
				text.substr(0, separator).find_first_not_of("0123456789") == std::string_view::npos)
				text.remove_prefix(separator + 1);
			return text;
		}

		void append_type_name(std::string &text, const value_type &type, std::size_t depth) const
		{
			if (depth >= max_inheritance_depth)
				invalid("reflected type nesting limit exceeded");
			const auto append = [&](std::string_view part) {
				if (part.size() > module::max_file_size - text.size())
					invalid("string allocation limit exceeded");
				text.append(part);
			};
			const auto append_elements = [&](const std::vector<std::uint32_t> &elements) {
				for (std::size_t i = 0; i < elements.size(); ++i)
				{
					if (i)
						append(", ");
					append_type_name(text, read_type(_module, elements[i]), depth + 1);
				}
			};
			if (type.enum_index)
				append(nominal_name(*type.enum_index));
			else if (type.object_index)
				append(nominal_name(*type.object_index));
			else if (type.array_index)
			{
				const auto &array = std::get<module::type_section::array_type>(_module._type.entries[*type.array_index].info);
				const auto element = read_type(_module, array.type_index);
				if (element.function_index)
					append("(");
				append_type_name(text, element, depth + 1);
				append(element.function_index ? ")[]" : "[]");
			}
			else if (type.tuple_index)
			{
				const auto index = *type.tuple_index;
				const auto &info = _module._type.entries[index].info;
				if (std::holds_alternative<module::type_section::struct_type>(info))
					append(nominal_name(index));
				else
				{
					append("(");
					append_elements(aggregate_elements(index));
					append(")");
				}
			}
			else if (type.function_index)
			{
				const auto &signature = function_signature(_module, *type.function_index);
				append("func(");
				append_elements(signature.params);
				append(") -> ");
				if (signature.results.empty())
					append("void");
				else
					append_type_name(text, read_type(_module, signature.results.front()), depth + 1);
			}
			else if (type.task_index)
			{
				const auto result = task_layout(_module, *type.task_index).result;
				append("task<");
				if (result == no_module_index)
					append("void");
				else
					append_type_name(text, read_type(_module, result), depth + 1);
				append(">");
			}
			else if (type.generator_index)
			{
				const auto element = generator_element(_module, *type.generator_index);
				append("generator<");
				append_type_name(text, read_type(_module, element), depth + 1);
				append(">");
			}
			else if (const auto *integer = integer_format_of(type.base))
				append(integer->name);
			else if (const auto *floating = floating_format_of(type.base))
				append(floating->name);
			else if (type.is_dynamic())
				append("object");
			else if (type.base == basetype_t::bool_)
				append("bool");
			else if (type.base == basetype_t::string_)
				append("string");
			else
				invalid("cannot reflect this type");
		}

		void reflect_type(const value &input)
		{
			const auto *object = std::get_if<object_ref>(&input);
			if (object && !*object)
			{
				push(string_value{"null"});
				return;
			}
			std::string text;
			append_type_name(text, type_of(input), 0);
			auto *storage = allocate_string(text, {});
			push(string_value{storage->text, storage});
		}

		const std::vector<std::uint32_t> &aggregate_elements(std::uint32_t index) const
		{
			const auto &info = _module._type.entries.at(index).info;
			if (const auto *record = std::get_if<module::type_section::struct_type>(&info))
				return record->element_types;
			return std::get<module::type_section::tuple_type>(info).element_types;
		}

		std::uint16_t validate_aggregate(std::uint32_t index, std::vector<std::uint16_t> &depths, std::size_t level)
		{
			constexpr auto visiting = std::numeric_limits<std::uint16_t>::max();
			auto &depth = depths[index];
			if (depth == visiting || level >= max_inheritance_depth)
				invalid("invalid or excessively nested array or tuple type");
			if (depth != 0)
				return depth;
			depth = visiting;
			std::uint16_t height = 1;
			const auto add_element = [&](std::uint32_t element) {
				const auto type = read_type(_module, element);
				if (type.array_index || type.tuple_index)
					height = std::max(height, static_cast<std::uint16_t>(1 + validate_aggregate(element, depths, level + 1)));
			};
			const auto &info = _module._type.entries[index].info;
			if (const auto *array = std::get_if<module::type_section::array_type>(&info))
			{
				if (array->dimensions != 1)
					invalid("unsupported array dimensions");
				add_element(array->type_index);
			}
			else
			{
				const auto &elements = aggregate_elements(index);
				const auto *record = std::get_if<module::type_section::struct_type>(&info);
				if (record && (record->name >= _module._string.strings.size() || record->fields.size() != elements.size()))
					invalid("invalid struct layout");
				if (elements.size() < (record ? 1u : 2u) || elements.size() > max_values)
					invalid(record ? "invalid struct size" : "invalid tuple size");
				for (auto element : elements)
					add_element(element);
			}
			if (height > max_inheritance_depth)
				invalid("array and tuple nesting limit exceeded");
			return depth = height;
		}

		void read_abstract_classes()
		{
			_abstract_classes.resize(_module._type.entries.size());
			bool found = false;
			for (const auto &metadata : _module._custom.entries)
			{
				if (metadata.name != abstract_classes_section_name)
					continue;
				if (found || metadata.data.size() % sizeof(std::uint32_t) != 0)
					invalid("invalid abstract class metadata");
				found = true;
				int offset = 0;
				while (static_cast<std::size_t>(offset) < metadata.data.size())
				{
					const auto index = read_u32(metadata.data, offset);
					class_type(_module, index);
					if (_abstract_classes[index])
						invalid("duplicate abstract class index");
					_abstract_classes[index] = true;
				}
			}
		}

		void read_public_fields()
		{
			_public_fields.resize(_module._member.entries.size());
			bool found = false;
			for (const auto &metadata : _module._custom.entries)
			{
				if (metadata.name != public_fields_section_name)
					continue;
				if (found || metadata.data.size() % sizeof(std::uint32_t) != 0)
					invalid("invalid public field metadata");
				found = true;
				int offset = 0;
				while (static_cast<std::size_t>(offset) < metadata.data.size())
				{
					const auto index = read_u32(metadata.data, offset);
					if (index >= _public_fields.size() || _public_fields[index])
						invalid("invalid public field index");
					_public_fields[index] = true;
				}
			}
		}

		void validate_class(std::uint32_t index, const module::type_section::class_type &object)
		{
			if (object.name >= _module._string.strings.size() || !object.global_indices.empty())
				invalid("unsupported class metadata");
			auto ancestor = object.base_index;
			for (std::uint32_t depth = 1; ancestor != no_module_index; ++depth)
			{
				if (depth >= max_inheritance_depth)
					invalid("invalid class inheritance chain");
				ancestor = class_type(_module, ancestor).base_index;
			}
			const auto table = class_table(_module, index);
			const auto virtual_methods = virtual_table(_module, index);
			for (auto method : table)
				if (method >= _module._function.entries.size())
					invalid("invalid virtual method index");
			if (object.base_index != no_module_index)
			{
				const auto &base = class_type(_module, object.base_index);
				if (object.member_indices.size() < base.member_indices.size() ||
					!std::equal(base.member_indices.begin(), base.member_indices.end(), object.member_indices.begin()) ||
					object.interface_indices.size() < base.interface_indices.size() ||
					!std::equal(base.interface_indices.begin(), base.interface_indices.end(), object.interface_indices.begin()) ||
					virtual_methods.size() < virtual_table(_module, object.base_index).size())
					invalid("invalid inherited layout");
			}
			for (std::size_t offset = 0; offset < object.member_indices.size(); ++offset)
			{
				const auto index = object.member_indices[offset];
				if (index >= _module._member.entries.size())
					invalid("invalid class field index");
				const auto &field = _module._member.entries[index];
				if (field.offset != offset || field.name >= _module._string.strings.size() || field.is_thread)
					invalid("invalid class field layout");
				read_type(_module, field.type_index);
			}
		}

		const function &dispatch_method(std::uint32_t index, const object_storage &object)
		{
			const auto &declared = _functions[index];
			const auto owner = *declared.parameters.front().object_index;
			if (!class_is_a(_module, object.type_index, owner))
				invalid("instance has the wrong class for this method");
			const auto base_table = virtual_table(_module, owner);
			const auto slot = std::find(base_table.begin(), base_table.end(), index);
			if (slot == base_table.end())
				return declared;
			const auto runtime_table = virtual_table(_module, object.type_index);
			const auto offset = static_cast<std::size_t>(slot - base_table.begin());
			return checked_implementation(declared, runtime_table[offset]);
		}

		const function &dispatch_interface(std::uint32_t index, const object_storage &object)
		{
			const auto &declared = _functions[index];
			const auto owner = *declared.parameters.front().object_index;
			const auto &signatures = interface_type(_module, owner).function_indices;
			const auto slot = std::find(signatures.begin(), signatures.end(), index);
			if (slot == signatures.end())
				invalid("invalid interface method reference");
			const auto table = class_table(_module, object.type_index);
			auto offset = virtual_table(_module, object.type_index).size();
			for (auto contract : class_type(_module, object.type_index).interface_indices)
			{
				if (contract == owner)
					return checked_implementation(declared, table[offset + static_cast<std::size_t>(slot - signatures.begin())]);
				offset += interface_type(_module, contract).function_indices.size();
			}
			invalid("object does not implement the requested interface");
		}

		const function &checked_implementation(const function &declared, std::uint32_t index)
		{
			const auto &implementation = _functions[index];
			if (implementation.result != declared.result || implementation.parameters.size() != declared.parameters.size() ||
				!std::equal(declared.parameters.begin() + 1, declared.parameters.end(), implementation.parameters.begin() + 1))
				invalid("invalid dispatched method signature");
			return implementation;
		}

		object_ref allocate_object(std::uint32_t index)
		{
			if (_abstract_classes[index])
				invalid("cannot instantiate abstract class");
			const auto &layout = class_type(_module, index).member_indices;
			const auto slots = layout.size() + 1;
			prepare_allocation(slots, _object_slots, max_values, "object allocation limit exceeded");
			auto object = std::make_unique<object_storage>(index, layout.size(), _object_slots);
			for (auto member : layout)
			{
				const auto &field = _module._member.entries[member];
				const auto type = read_type(_module, field.type_index);
				if (!field.is_mutable)
					object->fields.emplace_back(std::monostate{});
				else
					object->fields.push_back(default_value(type));
			}
			return keep(std::move(object));
		}

		value &field_at(object_ref object, std::uint32_t index)
		{
			if (!object)
				invalid("field access requires a non-null object");
			const auto &layout = class_type(_module, object->type_index).member_indices;
			const auto offset = _module._member.entries[index].offset;
			if (offset >= layout.size() || layout[offset] != index)
				invalid("field does not belong to the object's class");
			return object->fields[offset];
		}

		void enter_cleanup(frame &target, int address, std::optional<value> exception)
		{
			if (target.cleanups.size() >= max_frames)
				invalid("cleanup stack limit exceeded");
			target.cleanups.push_back({target.pc, _active->stack.size(), target.handlers.size(), std::move(exception)});
			target.pc = address;
		}

		void throw_exception(value exception)
		{
			while (!_active->frames.empty())
			{
				auto &current = _active->frames.back();
				if (!current.handlers.empty())
				{
					const auto handler = current.handlers.back();
					current.handlers.pop_back();
					if (_active->stack.size() < handler.stack_size || current.cleanups.size() < handler.cleanup_depth)
						invalid("invalid exception handler state");
					_active->stack.resize(handler.stack_size);
					current.cleanups.resize(handler.cleanup_depth);
					if (handler.is_cleanup)
						enter_cleanup(current, handler.pc, std::move(exception));
					else
					{
						current.pc = handler.pc;
						push(std::move(exception));
					}
					return;
				}
				_active->stack.resize(current.stack_base);
				_slot_count -= current.locals.size() + current.arguments.size();
				_active->frames.pop_back();
			}
			if (_active == _root)
				report_uncaught("uncaught exception", exception);
			complete_task(std::move(exception), task_status::failed);
		}

		[[noreturn]] static void report_uncaught(std::string_view prefix, const value &exception)
		{
			if (const auto *text = std::get_if<string_value>(&exception))
				throw std::runtime_error(std::string(prefix) + ": " + std::string(text->text));
			throw std::runtime_error(std::string(prefix));
		}

		std::int32_t finish_run()
		{
			if (!_pending_tasks.empty())
				invalid("task deadlock: no task can make progress");
			if (!_failed_tasks.empty())
				report_uncaught("uncaught task exception", *(*_failed_tasks.begin())->result);
			return _root->result ? std::get<std::int32_t>(*_root->result) : 0;
		}

		void complete_task(std::optional<value> result, task_status status)
		{
			if (_active->generator)
			{
				auto &state = *_active->generator;
				_active->status = task_status::finished;
				state.current.reset();
				const bool closing = state.closing;
				_active = std::exchange(state.caller, nullptr);
				--_generator_depth;
				if (status == task_status::failed)
					throw_exception(std::move(*result));
				else if (!closing)
					push(false);
				return;
			}
			finish_task(std::exchange(_active, nullptr), std::move(result), status);
		}

		void finish_task(task_ref task, std::optional<value> result, task_status status)
		{
			if (result)
				_heap.write_barrier(*task, heap_reference(*result));
			task->result = std::move(result);
			task->status = status;
			if (status == task_status::failed && !task->observed)
				_failed_tasks.insert(task);
			for (auto *waiter : task->waiters)
				_ready_tasks.push_back(waiter);
			task->waiters.clear();
			_pending_tasks.erase(task);
		}

		void wake_timers()
		{
			const auto now = std::chrono::steady_clock::now();
			while (!_timers.empty() && _timers.begin()->first <= now)
			{
				auto *task = _timers.begin()->second;
				_timers.erase(_timers.begin());
				finish_task(task, std::nullopt, task_status::finished);
			}
		}

		void sleep_task(std::uint32_t type_index)
		{
			const auto milliseconds = pop_as<std::int32_t>();
			if (milliseconds < 0)
				invalid("sleep duration cannot be negative");
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			_pending_tasks.insert(task);
			_timers.emplace(std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds), task);
			push(task);
		}

		void submit_file_task(std::uint32_t type_index, bool write)
		{
			constexpr std::size_t max_pending_tasks = 32;
			if (_file_tasks.size() >= max_pending_tasks)
				invalid("too many pending async file operations");
			std::optional<std::string> contents;
			if (write)
				contents.emplace(pop_as<string_value>().text);
			auto path = std::string(pop_as<string_value>().text);
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			if (!_file_io)
				_file_io = std::make_unique<async_file_io>();
			_pending_tasks.insert(task);
			_file_tasks.emplace(_file_io->submit(std::move(path), std::move(contents)), task);
			push(task);
		}

		void complete_file_tasks()
		{
			if (_file_tasks.empty())
				return;
			for (const auto &result : _file_io->take_completed())
			{
				const auto task = _file_tasks.find(result.id);
				std::optional<value> payload;
				if (result.text)
				{
					auto *storage = allocate_string(*result.text, {});
					payload = string_value{storage->text, storage};
				}
				finish_task(task->second, std::move(payload),
					result.failed ? task_status::failed : task_status::finished);
				_file_tasks.erase(task);
			}
		}

		void deliver_task(const task_storage &task)
		{
			if (task.status == task_status::failed)
				throw_exception(*task.result);
			else if (task.result)
				push(*task.result);
		}

		void await_task()
		{
			if (_active->generator)
				invalid("a generator cannot await a task");
			auto *task = pop_as<task_ref>();
			if (task == _active)
				invalid("task cannot await itself");
			task->observed = true;
			if (task->status == task_status::pending)
			{
				_active->awaiting = task;
				task->waiters.push_back(_active);
				_active = nullptr;
			}
			else
			{
				_failed_tasks.erase(task);
				deliver_task(*task);
			}
		}

		void create_coroutine(std::uint32_t function_index, std::uint32_t type_index, bool generator)
		{
			const auto &target = _functions[function_index];
			if (target.foreign)
				invalid("cannot spawn a native function directly");
			if (generator)
			{
				if (target.result != value_type{})
					invalid("generator body must have a void result");
			}
			else if (target.result != task_result(_module, type_index))
				invalid("task type does not match function result");
			const auto count = target.parameters.size();
			const auto slots = count + target.local_count;
			if (count > _active->stack.size() - _active->frames.back().stack_base)
				invalid("not enough task arguments on the operand stack");
			if (generator)
				prepare_allocation(slots, _slot_count, max_values, "generator frame limit exceeded");
			else if (slots > max_values - _slot_count)
				invalid("call stack limit exceeded");
			const auto base = _active->stack.size() - count;
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_module, _active->stack[base + i], target.parameters[i]);
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			if (_trace)
				task->trace_id = _next_trace_id++;
			task->frames.push_back({&target, 0,
				{_active->stack.begin() + base, _active->stack.end()}, std::vector<value>(target.local_count)});
			_slot_count += slots;
			_active->stack.resize(base);
			if (generator)
			{
				task->generator.emplace(generator_state{_slot_count});
				push(generator_ref{task});
				return;
			}
			_pending_tasks.insert(task);
			_ready_tasks.push_back(task);
			push(task);
		}

		void resume_generator(bool closing)
		{
			auto *producer = pop_as<generator_ref>().context;
			auto &state = *producer->generator;
			if (producer->status == task_status::finished)
			{
				if (!closing)
					push(false);
				return;
			}
			if (state.caller)
				invalid("generator is already running");
			if (closing && !state.close_pc)
			{
				for (const auto &frame : producer->frames)
					_slot_count -= frame.locals.size() + frame.arguments.size();
				producer->frames.clear();
				producer->status = task_status::finished;
				return;
			}
			if (_generator_depth >= max_inheritance_depth)
				invalid("generator nesting limit exceeded");
			++_generator_depth;
			state.caller = _active;
			state.closing = closing;
			if (closing)
				producer->frames.back().pc = *state.close_pc;
			state.close_pc.reset();
			state.current.reset();
			_active = producer;
		}

		void yield_generator(int close_pc)
		{
			if (!_active->generator || _active->generator->closing || _active->frames.size() != 1)
				invalid("generator cannot yield here");
			auto &state = *_active->generator;
			auto current = pop();
			expect_type(_module, current, read_type(_module, generator_element(_module, _active->type_index)));
			state.current = std::move(current);
			state.close_pc = close_pc;
			auto *caller = std::exchange(state.caller, nullptr);
			// A suspended generator keeps its frame when it is no longer an active GC root.
			_active->trace([&](gc_node *child) { _heap.write_barrier(*_active, child); });
			_active = caller;
			--_generator_depth;
			push(true);
		}

		void allocate_array(std::uint32_t index)
		{
			const auto length = pop_as<std::int32_t>();
			if (length < 0)
				invalid("array length cannot be negative");
			const auto count = static_cast<std::size_t>(length);
			prepare_allocation(std::max(std::size_t{1}, count), _array_slots, max_values, "array allocation limit exceeded");
			const auto &layout = std::get<module::type_section::array_type>(_module._type.entries[index].info);
			const auto type = read_type(_module, layout.type_index);
			push(keep(std::make_unique<array_storage>(index, type, count, default_value(type), _array_slots)));
		}

		void allocate_tuple(std::uint32_t index)
		{
			const auto &layout = aggregate_elements(index);
			const auto count = layout.size();
			if (count > _active->stack.size() - _active->frames.back().stack_base)
				invalid("not enough operands to construct tuple");
			prepare_allocation(count, _tuple_slots, max_values, "tuple allocation limit exceeded");
			const auto base = _active->stack.size() - count;
			const auto elements = std::span<const value>(_active->stack).subspan(base);
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_module, elements[i], read_type(_module, layout[i]));
			auto *tuple = keep(std::make_unique<tuple_storage>(index, elements, _tuple_slots));
			_active->stack.resize(base);
			push(tuple);
		}

		void allocate_closure(std::uint32_t target_index, std::uint32_t type_index)
		{
			const auto &target = _functions[target_index];
			const auto &exposed = function_signature(_module, type_index);
			const auto result = exposed.results.empty() ? value_type{} : read_type(_module, exposed.results.front());
			if (target.parameters.size() < exposed.params.size() || target.result != result)
				invalid("closure target does not match the function signature");
			const auto count = target.parameters.size() - exposed.params.size();
			for (std::size_t i = 0; i < exposed.params.size(); ++i)
				if (target.parameters[count + i] != read_type(_module, exposed.params[i]))
					invalid("closure target does not match the function signature");
			if (count > _active->stack.size() - _active->frames.back().stack_base)
				invalid("not enough operands to capture");
			prepare_allocation(count + 1, _closure_slots, max_values, "closure allocation limit exceeded");
			const auto base = _active->stack.size() - count;
			const auto captures = std::span<const value>(_active->stack).subspan(base);
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_module, captures[i], target.parameters[i]);
			auto *closure = keep(std::make_unique<closure_storage>(type_index, target_index, captures, _closure_slots));
			_active->stack.resize(base);
			push(closure);
		}

		void call_indirect(std::uint32_t type_index)
		{
			const auto count = function_signature(_module, type_index).params.size();
			if (count >= _active->stack.size() - _active->frames.back().stack_base)
				invalid("not enough operands for an indirect call");
			const auto base = _active->stack.size() - count - 1;
			const auto *callee = std::get_if<closure_ref>(&_active->stack[base]);
			if (!callee || (*callee)->type_index != type_index)
				invalid("indirect call requires a matching function value");
			const auto closure = *callee;
			if (closure->captures.size() > max_values - (_active->stack.size() - 1))
				invalid("operand stack limit exceeded");
			_active->stack.erase(_active->stack.begin() + base);
			_active->stack.insert(_active->stack.begin() + base, closure->captures.begin(), closure->captures.end());
			call(_functions[closure->target_index]);
		}

		void call(const function &target)
		{
			const auto count = target.parameters.size();
			const auto stack_base = _active->frames.empty() ? 0 : _active->frames.back().stack_base;
			if (count > _active->stack.size() - stack_base)
				invalid("not enough arguments on the operand stack");
			const auto base = _active->stack.size() - count;
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_module, _active->stack[base + i], target.parameters[i]);
			if (target.foreign)
			{
				call_foreign(*target.foreign, base);
				return;
			}
			const auto slots = count + target.local_count;
			if (_active->frames.size() >= max_frames || slots > max_values - _slot_count)
				invalid("call stack limit exceeded");
			if (_jit && call_jit(target, base))
				return;
			if (_require_native_entry && _active == _root && _active->frames.empty())
				invalid("entry function is not supported by LLVM JIT");
			_active->frames.push_back({&target, base,
				{_active->stack.begin() + base, _active->stack.end()}, std::vector<value>(target.local_count)});
			_active->stack.resize(base);
			_slot_count += slots;
		}

		jit_function compile_jit(const function &target, std::uint32_t index)
		{
			const auto is_scalar = [](const value_type &type) {
				return type == value_type{type.base} && (type.base == basetype_t::int32_ || type.base == basetype_t::bool_);
			};
			if ((!is_scalar(target.result) && target.result != value_type{basetype_t::void_}) ||
				!std::all_of(target.parameters.begin(), target.parameters.end(), is_scalar))
				return nullptr;

			std::vector<jit_instruction> instructions;
			for (int pc = code_start; pc < static_cast<int>(target.code->size());)
			{
				if (instructions.size() == jit_instruction_limit)
					return nullptr;
				const auto offset = static_cast<std::uint32_t>(pc);
				const auto inst = decode_instruction(*target.code, pc);
				instructions.push_back({offset, inst.op, inst.operand});
			}
			std::vector<basetype_t> parameters;
			for (const auto &parameter : target.parameters)
				parameters.push_back(parameter.base);
			return _jit->compile(index, instructions, target.local_count, parameters, target.result.base);
		}

		bool call_jit(const function &target, std::size_t base)
		{
			const auto index = static_cast<std::uint32_t>(&target - _functions.data());
			auto &compiled = _jit_cache[index];
			if (!compiled)
				compiled = compile_jit(target, index);
			if (!*compiled)
				return false;

			std::vector<std::uint64_t> arguments;
			arguments.reserve(target.parameters.size());
			for (std::size_t i = base; i < _active->stack.size(); ++i)
			{
				const auto &argument = _active->stack[i];
				if (const auto *integer = std::get_if<std::int32_t>(&argument))
					arguments.push_back(jit_integer_tag | std::bit_cast<std::uint32_t>(*integer));
				else
					arguments.push_back(jit_boolean_tag | static_cast<std::uint32_t>(std::get<bool>(argument)));
			}
			std::uint64_t encoded = 0;
			switch ((*compiled)(arguments.data(), &encoded))
			{
			case jit_status::success: break;
			case jit_status::uninitialized_local: invalid("read of uninitialized local slot");
			case jit_status::operand_type: invalid("unexpected operand type");
			case jit_status::value_type: invalid("unexpected value type in bytecode");
			case jit_status::overflow: invalid("int32 arithmetic overflow");
			case jit_status::division_by_zero: invalid("division by zero");
			case jit_status::remainder_by_zero: invalid("remainder by zero");
			case jit_status::bad_shift: invalid("shift count must be between 0 and 31");
			default: invalid("unknown LLVM JIT result status");
			}
			_active->stack.resize(base);
			const auto bits = static_cast<std::uint32_t>(encoded);
			std::optional<value> result;
			if (target.result.base == basetype_t::int32_)
				result = std::bit_cast<std::int32_t>(bits);
			else if (target.result.base == basetype_t::bool_)
				result = bits != 0;
			if (_active->frames.empty())
				complete_task(std::move(result), task_status::finished);
			else if (result)
				push(*result);
			return true;
		}

		void call_foreign(const foreign_signature &signature, std::size_t base)
		{
			std::vector<foreign_value> arguments;
			for (std::size_t i = base; i < _active->stack.size(); ++i)
			{
				const auto &input = _active->stack[i];
				if (const auto *small = std::get_if<std::int32_t>(&input))
					arguments.push_back({.integer = static_cast<std::uint64_t>(static_cast<std::int64_t>(*small))});
				else if (const auto *wide = std::get_if<wide_integer>(&input))
					arguments.push_back({.integer = wide->bits});
				else if (const auto *boolean = std::get_if<bool>(&input))
					arguments.push_back({.integer = *boolean});
				else if (const auto *floating = std::get_if<floating_value>(&input))
					arguments.push_back({.number = floating->number});
				else
				{
					const auto text = std::get<string_value>(input).text;
					if (text.find('\0') != std::string_view::npos)
						invalid("native C string arguments cannot contain NUL bytes");
					arguments.push_back({.text = std::string(text)});
				}
			}
			const auto returned = _foreign.call(signature, arguments);
			_active->stack.resize(base);
			if (signature.result == basetype_t::void_)
				return;
			if (signature.result == basetype_t::bool_)
				push(returned.integer != 0);
			else if (const auto *integer = integer_format_of(signature.result))
				push(checked_integer(*integer, split_integer(*integer, returned.integer)));
			else if (const auto *floating = floating_format_of(signature.result))
				push(checked_floating(*floating, returned.number));
			else
			{
				auto *storage = allocate_string(returned.text, {});
				push(string_value{storage->text, storage});
			}
		}

		void push(value input)
		{
			if (_active->stack.size() == max_values)
				invalid("operand stack limit exceeded");
			_active->stack.push_back(input);
		}

		value pop()
		{
			if (_active->stack.size() == _active->frames.back().stack_base)
				invalid("operand stack underflow");
			const auto input = _active->stack.back();
			_active->stack.pop_back();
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

		standard_value pop_standard(standard_type type)
		{
			switch (type)
			{
			case standard_type::bool_: return pop_as<bool>();
			case standard_type::int32_: return pop_as<std::int32_t>();
			case standard_type::int64_:
			{
				const auto number = pop_as<wide_integer>();
				if (number.type != basetype_t::int64_)
					invalid("standard library expected int64");
				return std::bit_cast<std::int64_t>(number.bits);
			}
			case standard_type::float64_:
			{
				const auto number = pop_as<floating_value>();
				if (number.type != basetype_t::float64_)
					invalid("standard library expected float64");
				return number.number;
			}
			case standard_type::string_: return std::string(pop_as<string_value>().text);
			case standard_type::bytes:
			{
				const auto *array = pop_as<array_ref>();
				if (array->element_type != value_type{basetype_t::byte_})
					invalid("standard library expected byte[]");
				std::vector<std::byte> bytes;
				bytes.reserve(array->elements.size());
				for (const auto &element : array->elements)
					bytes.push_back(static_cast<std::byte>(std::get<wide_integer>(element).bits));
				return bytes;
			}
			case standard_type::strings:
			{
				const auto *array = pop_as<array_ref>();
				if (array->element_type != value_type{basetype_t::string_})
					invalid("standard library expected string[]");
				std::vector<std::string> strings;
				strings.reserve(array->elements.size());
				for (const auto &element : array->elements)
					strings.emplace_back(std::get<string_value>(element).text);
				return strings;
			}
			default: invalid("unexpected standard library argument");
			}
		}

		string_value standard_string(std::string_view text)
		{
			auto *storage = allocate_string(text, {});
			return {storage->text, storage};
		}

		void push_standard(const standard_value &result, std::uint32_t array_type)
		{
			std::visit([&](const auto &item) {
				using T = std::decay_t<decltype(item)>;
				if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::int32_t>)
					push(item);
				else if constexpr (std::is_same_v<T, std::int64_t>)
					push(wide_integer{basetype_t::int64_, std::bit_cast<std::uint64_t>(item)});
				else if constexpr (std::is_same_v<T, double>)
					push(floating_value{basetype_t::float64_, item});
				else if constexpr (std::is_same_v<T, std::string>)
					push(standard_string(item));
				else if constexpr (!std::is_same_v<T, std::monostate>)
				{
					if (item.size() > max_values)
						invalid("standard library array exceeds element limit");
					push(static_cast<std::int32_t>(item.size()));
					allocate_array(array_type);
					const auto array = std::get<array_ref>(_active->stack.back());
					for (std::size_t i = 0; i < item.size(); ++i)
					{
						if constexpr (std::is_same_v<T, std::vector<std::byte>>)
							array->elements[i] = wide_integer{basetype_t::byte_, std::to_integer<unsigned char>(item[i])};
						else
							write_managed(*array, array->elements[i], standard_string(item[i]));
					}
				}
			}, result);
		}

		void call_standard(std::uint32_t id, std::uint32_t array_type)
		{
			const auto signature = standard_functions[id].arguments();
			std::array<standard_value, 3> arguments;
			for (auto i = signature.size(); i != 0; --i)
				arguments[i - 1] = pop_standard(signature[i - 1]);
			standard_value result;
			try
			{
				result = _standard_library.invoke(static_cast<standard_function>(id), std::span(arguments).first(signature.size()));
			}
			catch (const std::runtime_error &error)
			{
				throw_exception(standard_string(error.what()));
				return;
			}
			push_standard(result, array_type);
		}

		void stringify()
		{
			auto input = pop();
			if (std::holds_alternative<string_value>(input))
			{
				push(std::move(input));
				return;
			}
			std::string text;
			if (const auto integer = integer_value(input))
				text = std::format("{}{}", integer->negative ? "-" : "", integer->magnitude);
			else if (const auto *number = std::get_if<floating_value>(&input))
				text = number->type == basetype_t::float32_ ? std::format("{}", static_cast<float>(number->number))
					: std::format("{}", number->number);
			else if (const auto *flag = std::get_if<bool>(&input))
				text = *flag ? "true" : "false";
			else if (const auto *item = std::get_if<enum_value>(&input))
				text = std::to_string(item->number);
			else
				invalid("unsupported value in string interpolation");
			auto *storage = allocate_string(text, {});
			push(string_value{storage->text, storage});
		}

		void concatenate()
		{
			const auto right = pop_as<string_value>();
			const auto left = pop_as<string_value>();
			if (left.text.empty() || right.text.empty())
			{
				push(left.text.empty() ? right : left);
				return;
			}
			const std::array<value, 2> operands{left, right};
			auto *storage = allocate_string(left.text, right.text, operands);
			push(string_value{storage->text, storage});
		}

		void convert_integer(const integer_format &target)
		{
			const auto source = pop();
			if (const auto parts = integer_value(source))
				push(checked_integer(target, *parts));
			else if (const auto *floating = std::get_if<floating_value>(&source))
			{
				const auto truncated = std::trunc(floating->number);
				const auto magnitude = std::abs(truncated);
				const bool negative = truncated < 0.0;
				const auto limit = std::ldexp(1.0, target.bits - target.is_signed);
				if (magnitude >= limit && (!target.is_signed || !negative || magnitude != limit))
					integer_overflow(target);
				push(checked_integer(target, {static_cast<std::uint64_t>(magnitude), negative}));
			}
			else
				invalid("integer conversion requires a numeric value");
		}

		void convert_floating(const floating_format &target)
		{
			const auto source = pop();
			if (const auto *number = std::get_if<floating_value>(&source))
				push(checked_floating(target, number->number));
			else if (const auto parts = integer_value(source))
				push(checked_floating(target, integer_to_floating(target, parts->magnitude, parts->negative)));
			else
				invalid("floating-point conversion requires a numeric value");
		}

		void floating_binary(numeric_operation op)
		{
			const auto right = pop_as<floating_value>();
			const auto left = pop_as<floating_value>();
			if (left.type != right.type)
				invalid("floating-point operands must have the same type");
			const auto &format = *floating_format_of(left.type);
			const auto a = left.number;
			const auto b = right.number;
			switch (op)
			{
			case numeric_operation::add: push(checked_floating(format, a + b)); return;
			case numeric_operation::subtract: push(checked_floating(format, a - b)); return;
			case numeric_operation::multiply: push(checked_floating(format, a * b)); return;
			case numeric_operation::divide:
				if (b == 0.0)
					invalid("division by zero");
				push(checked_floating(format, a / b));
				return;
			case numeric_operation::less: push(a < b); return;
			case numeric_operation::less_equal: push(a <= b); return;
			case numeric_operation::greater: push(a > b); return;
			case numeric_operation::greater_equal: push(a >= b); return;
			default:
				invalid("invalid floating-point operation");
			}
		}

		void wide_unary(numeric_operation op)
		{
			const auto input = pop_as<wide_integer>();
			const auto &format = *integer_format_of(input.type);
			if (op == numeric_operation::complement)
			{
				push(wide_integer{input.type, ~input.bits & (format.is_signed ? UINT64_MAX : format.mask())});
				return;
			}
			if (!format.is_signed)
				invalid("negation requires a signed integer");
			auto parts = split_integer(format, input.bits);
			parts.negative = !parts.negative;
			push(checked_integer(format, parts));
		}

		void wide_binary(numeric_operation op)
		{
			const auto rhs = pop_as<wide_integer>();
			const auto lhs = pop_as<wide_integer>();
			if (lhs.type != rhs.type)
				invalid("integer operands must have the same type");
			const auto &format = *integer_format_of(lhs.type);
			auto a = split_integer(format, lhs.bits);
			auto b = split_integer(format, rhs.bits);
			switch (op)
			{
			case numeric_operation::subtract:
				b.negative = !b.negative;
				[[fallthrough]];
			case numeric_operation::add:
				if (a.negative == b.negative)
				{
					const auto limit = format.max_magnitude(a.negative);
					if (a.magnitude > limit || b.magnitude > limit - a.magnitude)
						integer_overflow(format);
					push(checked_integer(format, {a.magnitude + b.magnitude, a.negative}));
				}
				else if (a.magnitude >= b.magnitude)
					push(checked_integer(format, {a.magnitude - b.magnitude, a.negative}));
				else
					push(checked_integer(format, {b.magnitude - a.magnitude, b.negative}));
				return;
			case numeric_operation::multiply:
			{
				const bool negative = a.negative != b.negative;
				if (a.magnitude && b.magnitude > format.max_magnitude(negative) / a.magnitude)
					integer_overflow(format);
				push(checked_integer(format, {a.magnitude * b.magnitude, negative}));
				return;
			}
			case numeric_operation::divide: case numeric_operation::remainder:
				if (!b.magnitude)
					invalid(op == numeric_operation::divide ? "division by zero" : "remainder by zero");
				if (op == numeric_operation::divide)
					push(checked_integer(format, {a.magnitude / b.magnitude, a.negative != b.negative}));
				else
					push(checked_integer(format, {a.magnitude % b.magnitude, a.negative}));
				return;
			case numeric_operation::and_bits: push(wide_integer{lhs.type, lhs.bits & rhs.bits}); return;
			case numeric_operation::or_bits: push(wide_integer{lhs.type, lhs.bits | rhs.bits}); return;
			case numeric_operation::xor_bits: push(wide_integer{lhs.type, lhs.bits ^ rhs.bits}); return;
			case numeric_operation::shift_left: case numeric_operation::shift_right:
				if (b.negative || b.magnitude >= format.bits)
					invalid("shift count is out of range for integer width");
				if (op == numeric_operation::shift_left)
				{
					if (a.magnitude > (format.max_magnitude(a.negative) >> b.magnitude))
						integer_overflow(format);
					push(checked_integer(format, {a.magnitude << b.magnitude, a.negative}));
				}
				else if (format.is_signed)
					push(wide_integer{lhs.type, static_cast<std::uint64_t>(std::bit_cast<std::int64_t>(lhs.bits) >> b.magnitude)});
				else
					push(wide_integer{lhs.type, lhs.bits >> b.magnitude});
				return;
			case numeric_operation::less: case numeric_operation::less_equal:
			case numeric_operation::greater: case numeric_operation::greater_equal:
			{
				const bool less = format.is_signed ? std::bit_cast<std::int64_t>(lhs.bits) < std::bit_cast<std::int64_t>(rhs.bits)
					: lhs.bits < rhs.bits;
				const bool equal = lhs.bits == rhs.bits;
				if (op == numeric_operation::less) push(less);
				else if (op == numeric_operation::less_equal) push(less || equal);
				else if (op == numeric_operation::greater) push(!less && !equal);
				else push(!less);
				return;
			}
			default:
				invalid("invalid binary integer operation");
			}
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
			case opcode::and_: push(static_cast<std::int32_t>(left & right)); return;
			case opcode::or_: push(static_cast<std::int32_t>(left | right)); return;
			case opcode::xor_: push(static_cast<std::int32_t>(left ^ right)); return;
			case opcode::shl_: case opcode::shr_:
				if (right < 0 || right >= 32)
					invalid("shift count must be between 0 and 31");
				push(op == opcode::shl_ ? checked_int(left * (std::int64_t{1} << right))
					: static_cast<std::int32_t>(left >> right));
				return;
			default: invalid("unsupported arithmetic instruction");
			}
		}

		const module &_module;
		std::ostream &_output;
		std::ostream *_trace;
		std::vector<std::string_view> _function_names;
		std::uint64_t _next_trace_id = 1;
		foreign_runtime _foreign;
		standard_library _standard_library;
		std::vector<function> _functions;
		std::unique_ptr<jit_compiler> _jit;
		std::vector<std::optional<jit_function>> _jit_cache;
		bool _require_native_entry = false;
		std::vector<bool> _abstract_classes;
		std::vector<bool> _public_fields;
		std::size_t _object_slots = 0;
		std::size_t _array_slots = 0;
		std::size_t _string_bytes = 0;
		std::size_t _tuple_slots = 0;
		std::size_t _closure_slots = 0;
		std::size_t _task_slots = 0;
		std::size_t _slot_count = 0;
		std::size_t _generator_depth = 0;
		gc_heap _heap;
		std::size_t _allocation_debt = 0;
		std::size_t _collection_threshold = 1024;
		std::vector<value_type> _global_types;
		std::vector<value> _globals;
		task_ref _root = nullptr;
		task_ref _active = nullptr;
		std::set<task_ref> _pending_tasks;
		std::set<task_ref> _failed_tasks;
		std::deque<task_ref> _ready_tasks;
		std::multimap<std::chrono::steady_clock::time_point, task_ref> _timers;
		std::unique_ptr<async_file_io> _file_io;
		std::map<std::uint64_t, task_ref> _file_tasks;
	};
}

std::int32_t x::execute(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
	execution_mode mode)
{
	return interpreter(mod, output, module_directory, mode).run();
}

std::int32_t x::trace_execution(const module &mod, std::ostream &output, std::ostream &trace,
	const std::filesystem::path &module_directory)
{
	return interpreter(mod, output, module_directory, execution_mode::interpreted, &trace).run();
}
