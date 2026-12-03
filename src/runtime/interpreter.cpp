#include "interpreter.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <format>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <ostream>
#include <set>
#include <shared_mutex>
#include <span>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <system_error>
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
#include "loader.h"
#include "parallel_shared.h"
#include "parallel_workers.h"
#include "standard_http.h"
#include "standard_library.h"

namespace
{
	using namespace x;
	using opcode = bytecode_t;
	struct debugger_stopped {};
	struct debug_session
	{
		const debug_hook &hook;
		std::mutex mutex;
		std::atomic_uint64_t next_task{1};
		std::atomic_bool stopped{false};
	};
	struct array_storage;
	struct object_storage;
	struct tuple_storage;
	struct closure_storage;
	struct string_storage;
	struct task_storage;
	using array_ref = gc_ref<array_storage>;
	using object_ref = gc_ref<object_storage>;
	using tuple_ref = gc_ref<tuple_storage>;
	using closure_ref = gc_ref<closure_storage>;
	using string_ref = gc_ref<string_storage>;
	using task_ref = task_storage *;
	struct generator_ref
	{
		task_ref context;
		bool operator==(const generator_ref &) const = default;
	};
	struct string_storage
	{
		std::string_view text;

		string_storage(std::span<std::byte> bytes, std::string_view left, std::string_view right) noexcept
			: text(reinterpret_cast<const char *>(bytes.data()), bytes.size())
		{
			if (!left.empty())
				std::memcpy(bytes.data(), left.data(), left.size());
			if (!right.empty())
				std::memcpy(bytes.data() + left.size(), right.data(), right.size());
		}
		string_storage(std::span<std::byte> bytes, string_storage &&old) noexcept : string_storage(bytes, old.text, {}) {}
		void trace(const gc_visitor &) const {}
	};
	struct string_value
	{
		std::string_view literal;
		string_ref storage;

		string_value() = default;
		explicit string_value(std::string_view text) : literal(text) {}
		explicit string_value(string_ref managed) : storage(managed) {}
		std::string_view text() const { return storage ? storage->text : literal; }
		bool operator==(const string_value &other) const { return text() == other.text(); }
	};
	struct c_pointer
	{
		void *address;
		bool operator==(const c_pointer &) const = default;
	};
	using value = std::variant<std::monostate, std::int32_t, bool, string_value, array_ref, enum_value,
		object_ref, tuple_ref, closure_ref, wide_integer, floating_value, task_ref, generator_ref,
		parallel_channel_ref, parallel_atomic_ref, c_pointer>;

	struct foreign_callback_exception { value error; };
	struct retained_foreign_callback
	{
		closure_ref function;
		std::shared_ptr<foreign_callback_type> type;
		std::uint64_t serial;
	};

	void trace_values(std::span<const value> values, const gc_visitor &visit);

	class managed_slots
	{
	public:
		static std::size_t bytes_for(std::size_t count) { return count * sizeof(value); }

		managed_slots(std::span<std::byte> bytes, const value &initial)
			: _values(reinterpret_cast<value *>(bytes.data()), bytes.size() / sizeof(value))
		{
			std::uninitialized_fill_n(_values.data(), _values.size(), initial);
		}
		managed_slots(std::span<std::byte> bytes, std::span<const value> values) noexcept
			: _values(reinterpret_cast<value *>(bytes.data()), values.size())
		{
			static_assert(std::is_nothrow_copy_constructible_v<value>);
			std::uninitialized_copy_n(values.data(), values.size(), _values.data());
		}
		managed_slots(std::span<std::byte> bytes, managed_slots &&old) noexcept
			: _values(reinterpret_cast<value *>(bytes.data()), old.size())
		{
			static_assert(std::is_nothrow_move_constructible_v<value>);
			std::uninitialized_move_n(old._values.data(), old.size(), _values.data());
		}
		~managed_slots() { std::destroy_n(_values.data(), _values.size()); }

		std::size_t size() const noexcept { return _values.size(); }
		std::span<const value> view() const noexcept { return _values; }
		auto begin() const noexcept { return view().begin(); }
		auto end() const noexcept { return view().end(); }
		value &operator[](std::size_t index) noexcept { return _values[index]; }
		const value &operator[](std::size_t index) const noexcept { return _values[index]; }

	private:
		std::span<value> _values;
	};

	struct object_field_values
	{
		std::uint32_t type;
		std::span<const value> fields;
	};

	struct alignas(value) object_storage
	{
		std::uint32_t type_index;
		managed_slots fields;
		object_storage(std::span<std::byte> bytes, std::uint32_t type) : type_index(type), fields(bytes, value{}) {}
		object_storage(std::span<std::byte> bytes, const object_field_values &updated) noexcept
			: type_index(updated.type), fields(bytes, updated.fields) {}
		object_storage(std::span<std::byte> bytes, object_storage &&old) noexcept
			: type_index(old.type_index), fields(bytes, std::move(old.fields)) {}
		void trace(const gc_visitor &visit) const { trace_values(fields.view(), visit); }
	};

	struct alignas(value) tuple_storage
	{
		std::uint32_t type_index;
		managed_slots elements;

		tuple_storage(std::span<std::byte> bytes, std::uint32_t type) : type_index(type), elements(bytes, value{}) {}
		tuple_storage(std::span<std::byte> bytes, std::uint32_t type, std::span<const value> values)
			: type_index(type), elements(bytes, values) {}
		tuple_storage(std::span<std::byte> bytes, tuple_storage &&old) noexcept
			: type_index(old.type_index), elements(bytes, std::move(old.elements)) {}
		void trace(const gc_visitor &visit) const { trace_values(elements.view(), visit); }
	};

	struct alignas(value) closure_storage
	{
		std::uint32_t type_index;
		std::uint32_t target_index;
		managed_slots captures;

		closure_storage(std::span<std::byte> bytes, std::uint32_t type, std::uint32_t target)
			: type_index(type), target_index(target), captures(bytes, value{}) {}
		closure_storage(std::span<std::byte> bytes, std::uint32_t type, std::uint32_t target, std::span<const value> values)
			: type_index(type), target_index(target), captures(bytes, values) {}
		closure_storage(std::span<std::byte> bytes, closure_storage &&old) noexcept
			: type_index(old.type_index), target_index(old.target_index), captures(bytes, std::move(old.captures)) {}
		void trace(const gc_visitor &visit) const { trace_values(captures.view(), visit); }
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

	struct alignas(value) array_storage
	{
		std::uint32_t type_index;
		value_type element_type;
		managed_slots elements;

		array_storage(std::span<std::byte> bytes, std::uint32_t index, value_type type, const value &initial)
			: type_index(index), element_type(type), elements(bytes, initial) {}
		array_storage(std::span<std::byte> bytes, array_storage &&old) noexcept
			: type_index(old.type_index), element_type(old.element_type), elements(bytes, std::move(old.elements)) {}
		void trace(const gc_visitor &visit) const { trace_values(elements.view(), visit); }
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

	class worker_output : public std::streambuf
	{
	public:
		std::string take() { return std::move(_text); }

	private:
		std::streamsize xsputn(const char *text, std::streamsize size) override
		{
			const auto count = std::min(static_cast<std::size_t>(size), module::max_file_size - _text.size());
			_text.append(text, count);
			return static_cast<std::streamsize>(count);
		}

		int_type overflow(int_type ch) override
		{
			if (traits_type::eq_int_type(ch, traits_type::eof()))
				return traits_type::not_eof(ch);
			if (_text.size() == module::max_file_size)
				return traits_type::eof();
			_text.push_back(traits_type::to_char_type(ch));
			return ch;
		}

		std::string _text;
	};

	[[noreturn]] void invalid(const char *reason)
	{
		throw std::runtime_error(reason);
	}

	class allocation_limit_error : public std::runtime_error
	{
	public:
		using std::runtime_error::runtime_error;
	};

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
		const std::vector<std::byte> *code;
		std::shared_ptr<const module> image;
		std::size_t stack_base;
		std::vector<value> arguments;
		std::vector<value> locals;
		int pc = code_start;
		std::vector<exception_handler> handlers;
		std::vector<cleanup_return> cleanups;
		int debug_pc = code_start;
	};

	enum class task_status { pending, finished, failed, cancelled };
	constexpr char cancellation_message[] = "task cancelled";

	struct generator_state
	{
		std::size_t &slots;
		task_ref caller = nullptr;
		std::optional<int> close_pc;
		std::optional<value> current;
		bool closing = false;
		bool asynchronous = false;
	};

	struct task_storage : gc_node
	{
		std::uint32_t type_index;
		std::uint64_t trace_id = 0;
		task_status status = task_status::pending;
		bool observed = false;
		bool is_signal = false;
		bool cancellation_requested = false;
		bool shared_vm = false;
		bool resume_on_vm = false;
		std::uint32_t critical_depth = 0;
		std::vector<frame> frames;
		std::vector<value> stack;
		std::optional<value> result;
		task_ref awaiting = nullptr;
		task_ref producing = nullptr;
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
			visit(producing);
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
			else if constexpr (requires { item.node(); })
				return item.node();
			else if constexpr (std::is_same_v<type, string_value>)
				return item.storage.node();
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
		if (name == "cptr") return basetype_t::cptr_;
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
		const auto expected = type == standard_type::bytes ? basetype_t::byte_ : basetype_t::string_;
		if (!read_type(mod, index).array_index)
			return false;
		const auto &array = std::get<module::type_section::array_type>(mod._type.entries[index].info);
		return read_type(mod, array.type_index) == value_type{expected};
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

	bool standard_result(const module &mod, std::uint32_t index, standard_type type)
	{
		switch (type)
		{
		case standard_type::void_: return index == no_module_index;
		case standard_type::int32_: return read_type(mod, index) == value_type{basetype_t::int32_};
		case standard_type::string_: return read_type(mod, index) == value_type{basetype_t::string_};
		case standard_type::object_: return read_type(mod, index).is_dynamic();
		case standard_type::bytes: case standard_type::strings: return standard_array(mod, index, type);
		case standard_type::gc_statistics:
		{
			if (!read_type(mod, index).tuple_index)
				return false;
			const auto *tuple = std::get_if<module::type_section::tuple_type>(&mod._type.entries[index].info);
			return tuple && tuple->element_types.size() == standard_gc_statistic_fields &&
				std::ranges::all_of(tuple->element_types, [&](auto field) {
					return read_type(mod, field) == value_type{basetype_t::int64_};
				});
		}
		case standard_type::datagram: case standard_type::http_response: case standard_type::process_capture:
		{
			if (!read_type(mod, index).tuple_index)
				return false;
			const auto *tuple = std::get_if<module::type_section::tuple_type>(&mod._type.entries[index].info);
			const auto fields = type == standard_type::datagram
				? std::array{standard_type::bytes, standard_type::string_, standard_type::int32_}
				: std::array{standard_type::int32_,
					type == standard_type::http_response ? standard_type::strings : standard_type::bytes, standard_type::bytes};
			if (!tuple || tuple->element_types.size() != fields.size())
				return false;
			for (std::size_t i = 0; i < fields.size(); ++i)
				if (!standard_result(mod, tuple->element_types[i], fields[i]))
					return false;
			return true;
		}
		case standard_type::signal:
			return read_type(mod, index).task_index.has_value() && task_result(mod, index) == value_type{};
		case standard_type::worker_result:
			if (index != no_module_index)
				read_type(mod, index);
			return true;
		default: return false;
		}
	}

	std::uint32_t generator_element(const module &mod, std::uint32_t index)
	{
		const auto *type = std::get_if<module::type_section::generator_type>(&mod._type.entries.at(index).info);
		if (!type || read_type(mod, type->element).base == basetype_t::void_)
			invalid("invalid generator type");
		return type->element;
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
			case opcode::spawn_task_: case opcode::spawn_method_:
				if (arg >= mod._function.entries.size())
					invalid("invalid task function");
				task_result(mod, extra);
				break;
			case opcode::await_typed_task_:
				task_layout(mod, arg);
				break;
			case opcode::new_generator_: case opcode::new_async_generator_:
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
				const auto &signature = standard_functions[arg];
				if (signature.has_result_type_index())
				{
					if (extra == no_module_index)
						invalid("missing standard library result type");
					const auto result_type = signature.asynchronous ? task_layout(mod, extra).result : extra;
					if (!standard_result(mod, result_type, signature.result))
						invalid("invalid standard library result type");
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
		if (std::holds_alternative<c_pointer>(input)) return {basetype_t::cptr_};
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
		if (std::holds_alternative<parallel_channel_ref>(input) || std::holds_alternative<parallel_atomic_ref>(input))
			return {basetype_t::object_};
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

		using pair = std::pair<tuple_ref, tuple_ref>;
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
		if (const auto *object = std::get_if<object_ref>(&input); object && !*object && type.base == basetype_t::cptr_)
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
		if (type.object_index || type.is_dynamic() || type.base == basetype_t::cptr_)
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

	struct local_operands
	{
		std::vector<value> &stack;
		std::size_t base;
		std::size_t limit;

		void push(value input)
		{
			if (stack.size() == limit)
				invalid("operand stack limit exceeded");
			stack.push_back(std::move(input));
		}

		value pop()
		{
			if (stack.size() == base)
				invalid("operand stack underflow");
			auto input = std::move(stack.back());
			stack.pop_back();
			return input;
		}

		template<class T>
		T pop_as()
		{
			const auto input = pop();
			if (const auto *typed = std::get_if<T>(&input))
				return *typed;
			invalid("unexpected operand type");
		}

		template<class T>
		T peek_as(std::size_t offset = 0) const
		{
			if (offset >= stack.size() - base)
				invalid("operand stack underflow");
			if (const auto *typed = std::get_if<T>(&stack[stack.size() - offset - 1]))
				return *typed;
			invalid("unexpected operand type");
		}

		void replace(std::size_t count, value loaded)
		{
			stack.resize(stack.size() - count);
			push(std::move(loaded));
		}

		static std::int64_t atomic_integer(const wide_integer &item)
		{
			if (item.type != basetype_t::int64_)
				invalid("parallel atomic expected int64");
			return std::bit_cast<std::int64_t>(item.bits);
		}

		bool execute_atomic(standard_function function)
		{
			using fn = standard_function;
			const auto integer = [](std::int64_t item) {
				return wide_integer{basetype_t::int64_, std::bit_cast<std::uint64_t>(item)};
			};
			switch (function)
			{
			case fn::parallel_atomic_load:
				replace(1, integer(peek_as<parallel_atomic_ref>()->load()));
				return true;
			case fn::parallel_atomic_store:
			{
				const auto desired = atomic_integer(peek_as<wide_integer>());
				peek_as<parallel_atomic_ref>(1)->store(desired);
				stack.resize(stack.size() - 2);
				return true;
			}
			case fn::parallel_atomic_compare_exchange:
			{
				const auto desired = atomic_integer(peek_as<wide_integer>());
				const auto expected = atomic_integer(peek_as<wide_integer>(1));
				replace(3, peek_as<parallel_atomic_ref>(2)->compare_exchange(expected, desired));
				return true;
			}
			case fn::parallel_atomic_add:
			{
				const auto delta = atomic_integer(peek_as<wide_integer>());
				replace(2, integer(peek_as<parallel_atomic_ref>(1)->add(delta)));
				return true;
			}
			default: return false;
			}
		}

		bool execute(const decoded_instruction &instruction, std::span<value> locals, std::span<const value> arguments,
			int &pc)
		{
			const auto [op, arg, extra, literal] = instruction;
			switch (op)
			{
			case opcode::ldc_true_: push(true); return true;
			case opcode::ldc_false_: push(false); return true;
			case opcode::ldc_null_: push(static_cast<object_ref>(nullptr)); return true;
			case opcode::ldc_i32_: push(std::bit_cast<std::int32_t>(arg)); return true;
			case opcode::ldc_wide_integer_: push(wide_integer{static_cast<basetype_t>(arg), literal}); return true;
			case opcode::ldc_floating_: push(floating_value{static_cast<basetype_t>(arg), std::bit_cast<double>(literal)}); return true;
			case opcode::ldloc_:
				if (std::holds_alternative<std::monostate>(locals[arg]))
					invalid("read of uninitialized local slot");
				push(locals[arg]);
				return true;
			case opcode::stloc_: locals[arg] = pop(); return true;
			case opcode::ldarg_: push(arguments[arg]); return true;
			case opcode::jmp_: pc = static_cast<int>(arg); return true;
			case opcode::jz_:
				if (!pop_as<bool>())
					pc = static_cast<int>(arg);
				return true;
			case opcode::conv_i32_: push(pop_as<enum_value>().number); return true;
			case opcode::convert_integer_: convert_integer(checked_integer_format(arg)); return true;
			case opcode::wide_integer_binary_: wide_binary(static_cast<numeric_operation>(arg)); return true;
			case opcode::wide_integer_unary_: wide_unary(static_cast<numeric_operation>(arg)); return true;
			case opcode::convert_floating_: convert_floating(checked_floating_format(arg)); return true;
			case opcode::floating_binary_: floating_binary(static_cast<numeric_operation>(arg)); return true;
			case opcode::floating_negate_:
			{
				auto operand = pop_as<floating_value>();
				operand.number = -operand.number;
				push(operand);
				return true;
			}
			case opcode::neg_i32_: push(checked_int(-static_cast<std::int64_t>(pop_as<std::int32_t>()))); return true;
			case opcode::not_: push(~pop_as<std::int32_t>()); return true;
			case opcode::add_i32_: case opcode::sub_i32_: case opcode::mul_i32_: case opcode::div_i32_: case opcode::mod_i32_:
			case opcode::lt_: case opcode::le_: case opcode::gt_: case opcode::ge_:
			case opcode::and_: case opcode::or_: case opcode::xor_: case opcode::shl_: case opcode::shr_:
				arithmetic(op);
				return true;
			default: return false;
			}
		}

	private:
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
	};

	constexpr std::uint32_t instruction_slice_limit = 8192;

	struct instruction_slice
	{
		const std::vector<std::byte> *code;
		int pc;
		std::size_t stack_limit;
		std::uint32_t limit;
		std::vector<value> locals;
		std::vector<value> arguments;
		std::vector<value> stack;
		std::uint32_t executed = 0;
		bool resume_on_vm = false;
		std::exception_ptr error;

		template<class ExecuteShared>
		void run(std::stop_token stop, ExecuteShared execute_shared)
		{
			local_operands operands{stack, 0, stack_limit};
			try
			{
				for (; executed < limit && !stop.stop_requested(); ++executed)
				{
					auto next = pc;
					const auto instruction = decode_instruction(*code, next);
					if (!operands.execute(instruction, locals, arguments, next) && !execute_shared(instruction, operands))
					{
						resume_on_vm = true;
						break;
					}
					pc = next;
				}
			}
			catch (...) { error = std::current_exception(); }
		}
	};

	class interpreter
	{
	public:
		interpreter(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
			std::ostream *trace = nullptr, std::stop_token worker_stop = {},
			std::shared_ptr<parallel_worker_budget> worker_budget = {}, debug_session *debugger = nullptr,
			std::shared_ptr<const module> debug_image = {})
			: _module(mod), _module_directory(module_directory), _output(output), _trace(trace), _debugger(debugger),
			  _debug_image(std::move(debug_image)), _foreign(module_directory), _standard_library(output), _worker_stop(std::move(worker_stop)),
			  _worker_budget(std::move(worker_budget))
		{
			if (mod._version != module_version)
				invalid("unsupported bytecode module version");
			if (!mod._import.modules.empty() || !mod._data.entries.empty())
				invalid("unsupported module section in the interpreter");
			if (mod._function.entries.size() != mod._code.entries.size())
				invalid("function and code section sizes differ");
			if (_trace || _debugger)
				_function_names = module_function_names(mod);
			if (mod._global.entries.size() > max_values)
				invalid("global slot limit exceeded");
			for (const auto &declaration : mod._global.entries)
			{
				if (declaration.data_index != no_module_index)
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
		}

		~interpreter()
		{
			for (const auto &[id, operation] : _shared_tasks)
				operation.channel->cancel(_mailbox.get(), id);
		}

		std::int32_t run(std::unique_ptr<jit_engine> compiler = {}, bool require_native_entry = false,
			std::span<const embedded_native_entry> entries = {})
		{
			const auto &entry = _functions[entry_index(_module)];
			if (entry.foreign || !entry.parameters.empty() || entry.result.array_index || entry.result.enum_index || entry.result.object_index
				|| (entry.result.base != basetype_t::int32_ && entry.result.base != basetype_t::void_))
				invalid("entry function must take no arguments and return int32 or void");
			if (compiler)
			{
				_jit = std::move(compiler);
				_jit_cache.resize(_functions.size());
				_require_native_entry = require_native_entry;
			}
			else if (!entries.empty())
			{
				_jit_cache.resize(_functions.size());
				for (const auto &compiled : entries)
				{
					if (!compiled.invoke || compiled.index >= _functions.size() || _jit_cache[compiled.index] ||
						_functions[compiled.index].foreign)
						invalid("invalid embedded native function table");
					_jit_cache[compiled.index] = jit_entry{compiled.invoke};
				}
			}
			begin_root();
			call(entry);
			run_loop();
			return _root->result ? std::get<std::int32_t>(*_root->result) : 0;
		}

	private:
		const module &current_module() const { return _replacement ? *_replacement : _module; }

		bool reload_module(const std::string &path)
		{
			if (path.empty() || path.find('\0') != std::string::npos)
				invalid("invalid replacement module path");
			const auto replacement = load_module(_module_directory / utf8_path(path));
			const auto &current = current_module();
			const bool structural_change = reload_module_signature(*replacement) != reload_module_signature(current);
			if (structural_change && reload_module_signature(*replacement, true) != reload_module_signature(current, true))
				invalid("replacement module has an incompatible layout");
			if (!structural_change && replacement->_string.strings == current._string.strings &&
				std::ranges::equal(replacement->_code.entries, current._code.entries, {},
					&module::code_section::entry::code, &module::code_section::entry::code))
				return false;

			// Validate the complete candidate before any live call target or JIT entry changes.
			interpreter validated(*replacement, _output, _module_directory);
			auto jit = _jit ? _jit->fresh() : nullptr;
			const auto guard = lock_managed();
			migrate_object_layouts(current, validated);
			for (std::size_t i = 0; i < _functions.size(); ++i)
			{
				_functions[i].code = validated._functions[i].code;
				_functions[i].local_count = validated._functions[i].local_count;
			}
			_public_fields = std::move(validated._public_fields);
			_replacement = replacement;
			std::fill(_jit_cache.begin(), _jit_cache.end(), std::nullopt);
			if (_jit)
				_jit = std::move(jit);
			return true;
		}

		using class_field_offsets = std::vector<std::vector<std::size_t>>;

		struct field_revision
		{
			std::weak_ptr<const module> image;
			class_field_offsets offsets;
		};

		void migrate_object_layouts(const module &current, const interpreter &replacement)
		{
			const auto &updated = replacement._module;
			const auto count = current._type.entries.size();
			auto revisions = _field_revisions;
			std::erase_if(revisions, [&](const auto &entry) { return entry.first != &_module && entry.second.image.expired(); });
			if (&current == &_module || _replacement.use_count() > 1)
			{
				auto &outgoing = revisions.emplace(&current, field_revision{_replacement, class_field_offsets(count)}).first->second;
				for (std::size_t type = 0; type < count; ++type)
					if (const auto *layout = std::get_if<module::type_section::class_type>(&current._type.entries[type].info))
					{
						auto &offsets = outgoing.offsets[type];
						offsets.resize(layout->member_indices.size());
						std::iota(offsets.begin(), offsets.end(), std::size_t{0});
					}
			}

			struct field_move
			{
				std::optional<std::size_t> old_offset;
				value initial;
			};
			struct class_move
			{
				std::vector<field_move> fields;
				bool changed = false;
			};
			std::vector<class_move> moves(count);
			std::vector<std::vector<value>> retired(count);
			for (std::uint32_t type = 0; type < count; ++type)
			{
				const auto *old = std::get_if<module::type_section::class_type>(&current._type.entries[type].info);
				if (!old) continue;
				const auto &layout = class_type(updated, type).member_indices;
				const auto old_count = old->member_indices.size();
				const auto old_retired = _retired_field_defaults.empty() ? std::span<const value>{} :
					std::span<const value>(_retired_field_defaults[type]);
				std::vector<std::optional<std::size_t>> mapped(old_count + old_retired.size());
				std::map<std::string_view, std::uint32_t> original;
				for (auto member : old->member_indices)
					if (!original.emplace(current._string.strings[current._member.entries[member].name], member).second)
						invalid("class layout contains duplicate field names");
				auto &move = moves[type];
				auto &fields = move.fields;
				fields.reserve(layout.size());
				std::set<std::string_view> names;
				for (const auto member : layout)
				{
					const auto &field = updated._member.entries[member];
					const auto &name = updated._string.strings[field.name];
					if (!names.insert(name).second) invalid("replacement class layout contains duplicate field names");
					const auto found = original.find(name);
					if (found != original.end())
					{
						const auto &previous = current._member.entries[found->second];
						if (previous.is_mutable != field.is_mutable || _public_fields[found->second] != replacement._public_fields[member])
							invalid("replacement class changes an existing field access");
						if (previous.type_index == field.type_index)
						{
							mapped[previous.offset] = fields.size();
							fields.push_back({previous.offset, {}});
							continue;
						}
					}
					auto initial = default_value(read_type(updated, field.type_index));
					if (!field.is_mutable || std::holds_alternative<std::monostate>(initial))
						invalid("new or changed class fields require a mutable field with a default value for migration");
					fields.push_back({{}, std::move(initial)});
				}

				for (auto &[image, revision] : revisions)
					for (auto &slot : revision.offsets[type])
					{
						if (!mapped[slot])
						{
							const auto initial = [&]() -> value {
								if (slot >= old_count) return old_retired[slot - old_count];
								const auto &declaration = current._member.entries[old->member_indices[slot]];
								return declaration.is_mutable ? default_value(read_type(current, declaration.type_index)) : value{};
							}();
							mapped[slot] = fields.size();
							fields.push_back({slot, {}});
							retired[type].push_back(initial);
						}
						slot = *mapped[slot];
					}
				move.changed = fields.size() != mapped.size();
				for (std::size_t i = 0; !move.changed && i < fields.size(); ++i)
					move.changed = fields[i].old_offset != i;
			}

			if (std::ranges::any_of(moves, &class_move::changed))
			{
				collect_locked_heap(true);
				using object_update = gc_movable_update<object_storage, object_field_values>;
				std::vector<object_update> updates;
				std::vector<std::vector<value>> contents;
				auto slots = _object_slots;
				_heap.visit_movable<object_storage>([&](object_ref object) {
					const auto &move = moves[object->type_index];
					if (!move.changed) return;
					slots -= object->fields.size();
					if (move.fields.size() > max_values - slots)
						invalid("class layout migration exceeds the live object slot limit");
					slots += move.fields.size();
					auto &payload = contents.emplace_back();
					payload.reserve(move.fields.size());
					for (const auto &field : move.fields)
						payload.push_back(field.old_offset ? object->fields[*field.old_offset] : field.initial);
					updates.push_back({object, payload.size() + 1, managed_slots::bytes_for(payload.size()),
						{object->type_index, payload}});
				});
				_heap.update_movable<object_storage, object_field_values>(updates);
			}
			_field_revisions = std::move(revisions);
			_retired_field_defaults = std::move(retired);
		}

		const std::string &instruction_string(const frame &frame, std::uint32_t index) const
		{
			return (frame.image ? *frame.image : _module)._string.strings[index];
		}

		void begin_root()
		{
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			_root = keep(std::make_unique<task_storage>(no_module_index, _task_slots));
			if (_debugger && _worker_stop.stop_possible())
				_root->trace_id = _debugger->next_task.fetch_add(1, std::memory_order_relaxed);
			_root->observed = _worker_stop.stop_possible();
			_active = _root;
			_pending_tasks.insert(_root);
		}

		void run_loop(task_ref callback = nullptr)
		{
			std::uint32_t executed = 0;
			std::uint32_t gc_instructions = 0;
			for (;;)
			{
				if (_debugger && _debugger->stopped)
					throw debugger_stopped{};
				if (callback && callback->status != task_status::pending)
					return;
				if (!callback)
					interrupt_worker();
				if (!_active)
				{
					if (callback)
						invalid("a C callback cannot suspend");
					wake_timers();
					complete_foreign_callbacks();
					complete_file_tasks();
					complete_socket_tasks();
					complete_polled_tasks(_process_tasks, [this](const process_operation &operation) {
						return _standard_library.poll_process(*operation);
					});
					complete_http_tasks();
					complete_parallel_tasks();
					complete_instruction_slices();
					complete_shared_tasks();
					if (_ready_tasks.empty())
					{
						if (_timers.empty() && _file_tasks.empty() && _socket_tasks.empty() && _http_tasks.empty() &&
							_parallel_tasks.empty() && _instruction_slices.empty() && _shared_tasks.empty() && _process_tasks.empty() &&
							(_queued_foreign_callbacks == 0 || _pending_tasks.empty()))
							return finish_run();
						wait_for_pending_work();
						continue;
					}
					_active = _ready_tasks.front();
					_ready_tasks.pop_front();
					executed = 0;
					if (!check_task_cancellation())
						if (auto *awaited = std::exchange(_active->awaiting, nullptr))
							deliver_task(*awaited);
					if (!_active)
						continue;
				}
				const auto quantum = _task_quantum ? _task_quantum : (_active->shared_vm ? instruction_slice_limit : 0);
				if (!callback && quantum != 0)
				{
					if (executed >= quantum)
					{
						if (active_coroutine()->critical_depth == 0)
						{
							_ready_tasks.push_back(std::exchange(_active, nullptr));
							continue;
						}
					}
					else
						++executed;
				}
				if (_heap.collecting() && ++gc_instructions == 256)
				{
					gc_instructions = 0;
					advance_heap();
				}
				if (!callback && !_trace && !_debugger && _active->shared_vm && _active->critical_depth == 0 &&
					dispatch_instruction_slice(*_active, quantum - executed + 1))
				{
					_active = nullptr;
					continue;
				}
				auto &frame = _active->frames.back();
				const auto offset = frame.pc;
				const auto instruction = decode_instruction(*frame.code, frame.pc);
				const auto [op, arg, extra, ignored] = instruction;
				if (_trace)
					write_trace(frame, offset, instruction);
				if (_debugger)
				{
					frame.debug_pc = offset;
					debug_task(*_active, instruction);
				}
				if (local_operands{_active->stack, frame.stack_base, max_values}.
					execute(instruction, frame.locals, frame.arguments, frame.pc))
					continue;
				switch (op)
				{
				case opcode::ldc_str_:
				{
					const auto &text = instruction_string(frame, arg);
					if (!frame.image || (arg < _module._string.strings.size() && text == _module._string.strings[arg]))
						push(string_value{_module._string.strings[arg]});
					else
						push(standard_string(text));
					break;
				}
				case opcode::stglobal_:
				{
					auto input = pop();
					expect_type(_module, input, _global_types[arg]);
					if (!_module._global.entries[arg].is_mutable &&
						!std::holds_alternative<std::monostate>(_globals[arg]))
						invalid("cannot update a const global variable");
					const auto guard = lock_managed();
					_globals[arg] = std::move(input);
					break;
				}
				case opcode::starg_:
				{
					auto input = pop();
					expect_type(_module, input, frame.target->parameters[arg]);
					frame.arguments[arg] = input;
					break;
				}
				case opcode::call_: call(_functions[arg]); break;
				case opcode::halt_: invalid("cannot execute an abstract method");
				case opcode::callvirt_: case opcode::callinterface_: case opcode::spawn_method_:
				{
					const auto &target = _functions[arg];
					const auto count = target.parameters.size();
					if (count == 0 || !target.parameters[0].object_index || count > _active->stack.size() - frame.stack_base)
						invalid("invalid instance call");
					const auto *object = std::get_if<object_ref>(&_active->stack[_active->stack.size() - count]);
					if (!object || !*object)
						invalid("method call requires a non-null object");
					const bool interface = op == opcode::callinterface_ || (op == opcode::spawn_method_ &&
						std::holds_alternative<module::type_section::interface_type>(
							_module._type.entries[*target.parameters[0].object_index].info));
					const auto &resolved = interface ? dispatch_interface(arg, **object) : dispatch_method(arg, **object);
					if (op == opcode::spawn_method_)
						create_coroutine(static_cast<std::uint32_t>(&resolved - _functions.data()), extra, false, false);
					else
						call(resolved);
					break;
				}
				case opcode::callnative_:
					_output << pop_as<string_value>().text() << '\n';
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
				case opcode::stfield_:
				{
					const auto input = pop();
					const auto object = pop_as<object_ref>();
					const auto &image = frame.image ? *frame.image : _module;
					auto &field = field_at(object, arg, image);
					const auto &declaration = image._member.entries[arg];
					expect_type(_module, input, read_type(_module, declaration.type_index));
					if (!declaration.is_mutable && !std::holds_alternative<std::monostate>(field))
						invalid("cannot overwrite a const field");
					write_managed(*object.node(), field, input);
					break;
				}
				case opcode::ld_dynamic_field_:
				{
					const auto object = pop_dynamic_object();
					const auto index = dynamic_field(*object, instruction_string(frame, arg));
					const auto &field = field_at(object, index, current_module());
					if (std::holds_alternative<std::monostate>(field))
						invalid("read of uninitialized field");
					push(field);
					break;
				}
				case opcode::st_dynamic_field_:
				{
					auto input = pop();
					const auto object = pop_dynamic_object();
					const auto index = dynamic_field(*object, instruction_string(frame, arg));
					const auto &image = current_module();
					const auto &declaration = image._member.entries[index];
					if (!declaration.is_mutable)
						invalid("cannot overwrite a const field");
					const auto type = read_type(_module, declaration.type_index);
					const auto *reference = std::get_if<object_ref>(&input);
					const bool accepts_null = (type.object_index || type.is_dynamic() || type.base == basetype_t::cptr_) &&
						reference && !*reference;
					if (!accepts_null && !matches_type(input, type))
						invalid("value does not match the dynamic field type");
					write_managed(*object.node(), field_at(object, index, image), std::move(input));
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
				case opcode::dynamic_cast_: case opcode::dynamic_is_: case opcode::dynamic_as_:
					dynamic_cast_value(op, read_type(_module, arg));
					break;
				case opcode::typeof_:
					reflect_type(pop());
					break;
				case opcode::ldglobal_: case opcode::arrlen_: case opcode::ldelem_: case opcode::ldtuple_: case opcode::ldfield_:
				{
					local_operands operands{_active->stack, frame.stack_base, max_values};
					auto [loaded, count] = load_managed_operand(instruction, operands, frame.image ? *frame.image : _module);
					operands.replace(count, std::move(loaded));
					break;
				}
				case opcode::stelem_:
				{
					const auto input = pop();
					const auto index = pop_as<std::int32_t>();
					const auto array = pop_as<array_ref>();
					expect_type(_module, input, array->element_type);
					write_managed(*array.node(), element_at(array, index), input);
					break;
				}
				case opcode::newtuple_: allocate_tuple(arg); break;
				case opcode::newclosure_: allocate_closure(arg, extra); break;
				case opcode::spawn_task_: case opcode::new_generator_: case opcode::new_async_generator_:
					create_coroutine(arg, extra, op != opcode::spawn_task_, op == opcode::new_async_generator_);
					break;
				case opcode::next_generator_: case opcode::close_generator_:
					if (callback)
						invalid("a C callback cannot resume a generator");
					resume_generator(op == opcode::close_generator_);
					break;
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
				case opcode::await_task_: case opcode::await_typed_task_:
					if (callback)
						invalid("a C callback cannot await a task");
					await_task(op == opcode::await_task_ ? no_module_index : arg);
					break;
				case opcode::yield_task_:
					if (callback)
						invalid("a C callback cannot yield");
					if (_active->generator && !_active->generator->asynchronous)
						invalid("a generator cannot suspend as a task");
					if (check_task_cancellation())
						break;
					_ready_tasks.push_back(_active);
					_active = nullptr;
					break;
				case opcode::call_indirect_: call_indirect(arg); break;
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
				case opcode::concat_str_: concatenate(); break;
				case opcode::stringify_: stringify(); break;
				default: invalid("unsupported arithmetic instruction");
				}
			}
		}

		void write_trace(const frame &frame, int offset, const decoded_instruction &instruction)
		{
			const auto index = static_cast<std::size_t>(frame.target - _functions.data());
			const auto name = _function_names[index];
			*_trace << std::format("task={} depth={} fn=#{}{}{} {:04}  {}\n", _active->trace_id,
				_active->frames.size(), index, name.empty() ? "" : " ", name, offset, format_instruction(instruction));
			if (!*_trace)
				invalid("cannot write instruction trace");
		}

		static std::size_t debug_preview_length(std::string_view text)
		{
			auto size = std::min<std::size_t>(160, text.size());
			while (size < text.size() && size > 0 && (static_cast<unsigned char>(text[size]) & 0xc0) == 0x80)
				--size;
			return size;
		}

		static void write_debug_value(std::ostream &out, const value &item)
		{
			if (std::holds_alternative<std::monostate>(item))
				out << "<unset>";
			else if (const auto integer = integer_value(item))
				out << (integer->negative ? "-" : "") << integer->magnitude;
			else if (const auto *flag = std::get_if<bool>(&item))
				out << (*flag ? "true" : "false");
			else if (const auto *text = std::get_if<string_value>(&item))
			{
				const auto size = debug_preview_length(text->text());
				out << std::quoted(text->text().substr(0, size));
				if (size < text->text().size())
					out << "...";
			}
			else if (const auto *number = std::get_if<floating_value>(&item))
				out << std::format("{}", number->number);
			else if (const auto *enumeration = std::get_if<enum_value>(&item))
				out << enumeration->number;
			else if (const auto *object = std::get_if<object_ref>(&item); object && !*object)
				out << "null";
			else
				out << "<reference>";
		}

		debug_value describe_debug_value(const value &item) const
		{
			debug_value result;
			if (!std::holds_alternative<std::monostate>(item))
			{
				try { append_type_name(result.type, type_of(item), 0, 160); }
				catch (const std::runtime_error &) { result.type.clear(); }
			}
			const auto &image = current_module();
			std::span<const value> children;
			std::span<const std::uint32_t> members;
			std::span<const module::type_section::struct_type::field> fields;
			if (const auto *array = std::get_if<array_ref>(&item); array && *array)
			{
				children = (*array)->elements.view();
				result.identity = array->node();
				result.text = std::format("Array({})", children.size());
			}
			else if (const auto *tuple = std::get_if<tuple_ref>(&item); tuple && *tuple)
			{
				children = (*tuple)->elements.view();
				result.identity = tuple->node();
				if (const auto *record = std::get_if<module::type_section::struct_type>(&image._type.entries[(*tuple)->type_index].info))
				{
					fields = record->fields;
					result.text = std::format("{} ({} fields)", result.type.empty() ? "struct" : result.type, children.size());
				}
				else
					result.text = std::format("Tuple({})", children.size());
			}
			else if (const auto *object = std::get_if<object_ref>(&item); object && *object)
			{
				members = class_type(image, (*object)->type_index).member_indices;
				children = (*object)->fields.view().first(members.size());
				result.identity = object->node();
				result.text = std::format("{} ({} fields)", result.type.empty() ? "object" : result.type, children.size());
			}
			else if (const auto *closure = std::get_if<closure_ref>(&item); closure && *closure)
			{
				children = (*closure)->captures.view();
				result.identity = closure->node();
				result.text = std::format("Closure({} captures)", children.size());
			}
			else
			{
				std::ostringstream output;
				write_debug_value(output, item);
				result.text = std::move(output).str();
			}
			result.children = children.size();
			result.indexed = members.empty() && fields.empty();
			if (!children.empty())
				result.child_at = [this, image = &image, children, members, fields](std::size_t index) {
					auto child = describe_debug_value(children[index]);
					if (!members.empty() || !fields.empty())
					{
						const auto name = members.empty() ? fields[index].name : image->_member.entries[members[index]].name;
						const auto &text = image->_string.strings[name];
						child.name = text.substr(0, debug_preview_length(text));
					}
					else
						child.name = std::format("[{}]", index);
					return child;
				};
			return result;
		}

		void notify_debugger(const debug_instruction &state)
		{
			const std::lock_guard lock(_debugger->mutex);
			if (_debugger->stopped || !_debugger->hook(state))
			{
				_debugger->stopped = true;
				throw debugger_stopped{};
			}
		}

		void debug_task(const task_storage &task, const decoded_instruction &instruction, bool waiting = false)
		{
			const auto &current = task.frames.back();
			const auto frame_at_depth = [&](std::size_t depth) -> const frame & {
				const auto *stack = &task.frames;
				for (auto caller = _foreign_callback_callers.rbegin(); depth >= stack->size() &&
					caller != _foreign_callback_callers.rend(); ++caller)
				{
					depth -= stack->size();
					if (*caller)
						stack = &(*caller)->frames;
					else
						throw std::out_of_range("invalid debugger frame");
				}
				return stack->at(stack->size() - 1 - depth);
			};
			auto depth = task.frames.size();
			for (const auto *caller : _foreign_callback_callers)
				if (caller)
					depth += caller->frames.size();
			const auto frame_at = [&](std::size_t depth) {
				const auto &frame = frame_at_depth(depth);
				const auto index = static_cast<std::size_t>(frame.target - _functions.data());
				return debug_frame{index, _function_names[index], static_cast<std::uint32_t>(frame.debug_pc),
					frame.image ? frame.image : _debug_image, frame.arguments.size(), frame.locals.size()};
			};
			const auto slot_at = [&](std::size_t depth, debug_slots kind, std::size_t slot) -> const value & {
				const auto &frame = frame_at_depth(depth);
				const auto &slots = kind == debug_slots::arguments ? frame.arguments : frame.locals;
				return slots.at(slot);
			};
			const auto initialized = [&](std::size_t depth, debug_slots kind, std::size_t slot) {
				return !std::holds_alternative<std::monostate>(slot_at(depth, kind, slot));
			};
			const auto describe = [&](std::size_t depth, debug_slots kind, std::size_t slot) {
				return describe_debug_value(slot_at(depth, kind, slot));
			};
			const auto index = static_cast<std::size_t>(current.target - _functions.data());
			notify_debugger({task.trace_id, depth, index, _function_names[index], static_cast<std::uint32_t>(current.debug_pc),
				instruction, current.image ? current.image : _debug_image, frame_at, initialized, describe, waiting});
		}

		void debug_wait()
		{
			const task_storage *task = nullptr;
			for (const auto *pending : _pending_tasks)
				if (!pending->frames.empty() && (!task || pending->trace_id > task->trace_id))
					task = pending;

			// A waiting VM has no instruction to execute. Retain the last frame location for inspection.
			const decoded_instruction idle{};
			if (task)
				debug_task(*task, idle, true);
			else
				notify_debugger({0, 0, 0, {}, 0, idle, _debug_image, {}, {}, {}, true});
		}

		std::optional<foreign_type> foreign_abi_type(const value_type &type, bool parameter,
			std::size_t &remaining, std::size_t depth = 0) const
		{
			if (remaining == 0 || depth > max_inheritance_depth)
				return {};
			--remaining;
			if (type == value_type{type.base} && (depth ? foreign_struct_field(type.base) :
				foreign_scalar(type.base) || (!parameter && type.base == basetype_t::void_)))
				return foreign_type{.scalar = type.base};
			if (!depth && parameter && type.array_index && standard_array(_module, *type.array_index, standard_type::bytes))
				return foreign_type{.byte_buffer = true};
			if (!depth && parameter && type.function_index)
			{
				const auto &signature = function_signature(_module, *type.function_index);
				auto callback = std::make_shared<foreign_callback_type>();
				for (const auto index : signature.params)
				{
					auto argument = foreign_abi_type(read_type(_module, index), false, remaining);
					if (!argument || (!argument->struct_index && argument->scalar == basetype_t::void_))
						return {};
					callback->parameters.push_back(std::move(*argument));
				}
				const auto returned = signature.results.empty() ? value_type{} : read_type(_module, signature.results.front());
				auto result = foreign_abi_type(returned, false, remaining);
				if (!result || result->scalar == basetype_t::string_)
					return {};
				callback->result = std::move(*result);
				return foreign_type{.callback = std::move(callback)};
			}
			if (type.tuple_index)
			{
				const auto *structure = std::get_if<module::type_section::struct_type>(&_module._type.entries[*type.tuple_index].info);
				if (!structure || structure->element_types.empty())
					return {};
				foreign_type result{.struct_index = type.tuple_index};
				result.fields.reserve(structure->element_types.size());
				for (const auto index : structure->element_types)
				{
					auto field = foreign_abi_type(read_type(_module, index), parameter, remaining, depth + 1);
					if (!field)
						return {};
					result.fields.push_back(std::move(*field));
				}
				return result;
			}
			return {};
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
					auto remaining = max_foreign_layout_nodes;
					auto result = foreign_abi_type(function.result, false, remaining);
					if (!result)
						invalid("unsupported foreign result type");
					foreign_signature signature{library, symbol, {}, std::move(*result), is_static};
					for (const auto &parameter : function.parameters)
					{
						remaining = max_foreign_layout_nodes;
						auto type = foreign_abi_type(parameter, true, remaining);
						if (!type)
							invalid("unsupported foreign parameter type");
						signature.parameters.push_back(std::move(*type));
					}
					function.foreign = std::move(signature);
				}
			}
			bool has_variadic_section = false;
			bool has_threaded_section = false;
			for (const auto &metadata : _module._custom.entries)
			{
				if (metadata.name == foreign_threaded_section_name)
				{
					if (std::exchange(has_threaded_section, true) || metadata.data.size() % sizeof(std::uint32_t) != 0)
						invalid("invalid threaded foreign function metadata");
					for (int offset = 0; static_cast<std::size_t>(offset) < metadata.data.size();)
					{
						const auto index = read_u32(metadata.data, offset);
						if (index >= _functions.size() || !_functions[index].foreign || _functions[index].foreign->threaded ||
							std::ranges::any_of(_functions[index].foreign->parameters, [](const auto &p) { return p.callback != nullptr; }))
							invalid("invalid threaded foreign function signature");
						_functions[index].foreign->threaded = true;
					}
					continue;
				}
				if (metadata.name != foreign_variadic_section_name)
					continue;
				if (std::exchange(has_variadic_section, true) || metadata.data.size() % (2 * sizeof(std::uint32_t)) != 0)
					invalid("invalid variadic function metadata");
				int offset = 0;
				while (static_cast<std::size_t>(offset) < metadata.data.size())
				{
					const auto index = read_u32(metadata.data, offset);
					const auto fixed = read_u32(metadata.data, offset);
					if (index >= _functions.size() || !_functions[index].foreign || fixed == 0 ||
						fixed > _functions[index].parameters.size() || _functions[index].foreign->fixed_arguments != 0)
						invalid("invalid variadic function signature");
					_functions[index].foreign->fixed_arguments = fixed;
				}
			}
		}

		void trace_heap_roots(const gc_visitor &visit, std::span<const value> extra_roots) const
		{
			trace_values(_globals, visit);
			trace_values(extra_roots, visit);
			for (const auto &[address, callback] : _retained_foreign_callbacks) visit(callback.function.node());
			visit(_root);
			const auto trace_generators = [&](task_ref context) {
				for (auto *producer = context; producer && producer->generator; producer = producer->generator->caller)
				{
					visit(producer);
					producer->trace(visit);
				}
			};
			trace_generators(_active);
			for (auto *caller : _foreign_callback_callers)
			{
				if (!caller) continue;
				visit(caller);
				caller->trace(visit);
				trace_generators(caller);
			}
			for (auto *ready : _ready_tasks)
				trace_generators(ready);
			for (auto *task : _pending_tasks)
			{
				visit(task);
				// Contexts are mutable on every instruction, so scan them even after promotion.
				task->trace(visit);
				for (auto *producer = task->producing; producer; producer = producer->producing)
				{
					visit(producer);
					producer->trace(visit);
				}
			}
			for (auto *task : _failed_tasks)
				visit(task);
		}

		void reset_collection_pressure()
		{
			const auto live = _object_slots + _array_slots + _tuple_slots + _closure_slots + _string_bytes + _task_slots;
			_collection_threshold = std::max(std::size_t{1024}, live / 2);
			_allocation_debt = 0;
		}

		std::unique_lock<std::shared_mutex> lock_managed()
		{
			std::unique_lock guard(_managed_access, std::defer_lock);
			if (!_instruction_slices.empty())
				guard.lock();
			return guard;
		}

		void collect_locked_heap(bool full, std::span<const value> extra_roots = {})
		{
			_heap.collect([&](const gc_visitor &visit) { trace_heap_roots(visit, extra_roots); }, full);
			reset_collection_pressure();
		}

		void collect_heap(bool full, std::span<const value> extra_roots = {})
		{
			const auto guard = lock_managed();
			collect_locked_heap(full, extra_roots);
		}

		void advance_heap(std::span<const value> extra_roots = {})
		{
			const auto guard = lock_managed();
			constexpr std::size_t nodes_per_slice = 64;
			if (_heap.collect_slice([&](const gc_visitor &visit) { trace_heap_roots(visit, extra_roots); }, nodes_per_slice))
				reset_collection_pressure();
		}

		void prepare_allocation(std::size_t cost, const std::size_t &used, std::size_t limit,
			const char *failure, std::span<const value> extra_roots = {})
		{
			if (cost > limit)
				throw allocation_limit_error(failure);
			const bool near_limit = cost > limit - used;
			if (near_limit)
				collect_heap(true, extra_roots);
			else if (_heap.collecting() || _allocation_debt >= _collection_threshold)
				advance_heap(extra_roots);
			if (cost > limit - used)
				throw allocation_limit_error(failure);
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
			const auto guard = lock_managed();
			_heap.write_barrier(owner, heap_reference(input));
			destination = std::move(input);
		}

		string_ref allocate_string(std::string_view text, std::span<const value> extra_roots = {})
		{
			const auto bytes = std::max(std::size_t{1}, text.size());
			prepare_allocation(bytes, _string_bytes, module::max_file_size,
				"string allocation limit exceeded", extra_roots);
			return _heap.make_movable_with_tail<string_storage>(_string_bytes, bytes, text.size(), text, std::string_view{});
		}

		object_ref pop_dynamic_object()
		{
			const auto input = pop();
			if (const auto *reference = std::get_if<object_ref>(&input); reference && *reference)
				return *reference;
			invalid("dynamic field access requires a non-null class instance");
		}

		std::uint32_t dynamic_field(const object_storage &object, const std::string &name) const
		{
			const auto &image = current_module();
			for (auto index : class_type(image, object.type_index).member_indices)
				if (_public_fields[index] && image._string.strings[image._member.entries[index].name] == name)
					return index;
			throw std::runtime_error("no public instance field named '" + name + "'");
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
				const bool nullable = type.is_dynamic() || type.object_index.has_value() || type.base == basetype_t::cptr_;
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

		void append_type_name(std::string &text, const value_type &type, std::size_t depth, std::size_t limit = module::max_file_size) const
		{
			if (depth >= max_inheritance_depth)
				invalid("reflected type nesting limit exceeded");
			const auto append = [&](std::string_view part) {
				if (part.size() > limit - text.size())
					invalid("string allocation limit exceeded");
				text.append(part);
			};
			const auto append_elements = [&](const std::vector<std::uint32_t> &elements) {
				for (std::size_t i = 0; i < elements.size(); ++i)
				{
					if (i)
						append(", ");
					append_type_name(text, read_type(_module, elements[i]), depth + 1, limit);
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
				append_type_name(text, element, depth + 1, limit);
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
					append_type_name(text, read_type(_module, signature.results.front()), depth + 1, limit);
			}
			else if (type.task_index)
			{
				const auto result = task_layout(_module, *type.task_index).result;
				append("task<");
				if (result == no_module_index)
					append("void");
				else
					append_type_name(text, read_type(_module, result), depth + 1, limit);
				append(">");
			}
			else if (type.generator_index)
			{
				const auto element = generator_element(_module, *type.generator_index);
				append("generator<");
				append_type_name(text, read_type(_module, element), depth + 1, limit);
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
			else if (type.base == basetype_t::cptr_)
				append("cptr");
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
			push(string_value{allocate_string(text)});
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

		object_ref allocate_object(std::uint32_t index, std::span<const value> extra_roots = {})
		{
			if (_abstract_classes[index])
				invalid("cannot instantiate abstract class");
			const auto &image = current_module();
			const auto &layout = class_type(image, index).member_indices;
			const auto retired = _retired_field_defaults.empty() ? std::span<const value>{} :
				std::span<const value>(_retired_field_defaults[index]);
			const auto size = layout.size() + retired.size();
			const auto slots = size + 1;
			prepare_allocation(slots, _object_slots, max_values, "object allocation limit exceeded", extra_roots);
			const auto object = _heap.make_movable_with_tail<object_storage>(_object_slots, slots, managed_slots::bytes_for(size), index);
			for (std::size_t i = 0; i < layout.size(); ++i)
			{
				const auto &field = image._member.entries[layout[i]];
				if (field.is_mutable)
					object->fields[i] = default_value(read_type(image, field.type_index));
			}
			for (std::size_t i = 0; i < retired.size(); ++i)
				object->fields[layout.size() + i] = retired[i];
			return object;
		}

		value &field_at(object_ref object, std::uint32_t index, const module &code_image) const
		{
			if (!object)
				invalid("field access requires a non-null object");
			const auto &layout = class_type(code_image, object->type_index).member_indices;
			const auto &declaration = code_image._member.entries[index];
			const auto offset = declaration.offset;
			if (offset >= layout.size() || layout[offset] != index)
				invalid("field does not belong to the object's class");
			const auto &image = current_module();
			if (&code_image == &image)
				return object->fields[offset];
			const auto found = _field_revisions.find(&code_image);
			if (found == _field_revisions.end()) invalid("object field layout revision is unavailable");
			return object->fields[found->second.offsets[object->type_index][offset]];
		}

		struct managed_operand
		{
			value loaded;
			std::size_t count;
		};

		managed_operand load_managed_operand(const decoded_instruction &instruction, const local_operands &operands,
			const module &image) const
		{
			const auto initialized = [](const value &input, const char *error) {
				if (std::holds_alternative<std::monostate>(input))
					invalid(error);
				return input;
			};
			switch (instruction.op)
			{
			case opcode::ldglobal_:
				return {initialized(_globals[instruction.operand], "read of uninitialized global variable"), 0};
			case opcode::arrlen_:
				return {static_cast<std::int32_t>(operands.peek_as<array_ref>()->elements.size()), 1};
			case opcode::ldelem_:
			{
				const auto index = operands.peek_as<std::int32_t>();
				const auto array = operands.peek_as<array_ref>(1);
				return {initialized(element_at(array, index), "read of uninitialized array element"), 2};
			}
			case opcode::ldtuple_:
			{
				const auto tuple = operands.peek_as<tuple_ref>();
				if (instruction.operand >= tuple->elements.size())
					invalid("invalid tuple element index");
				return {tuple->elements[instruction.operand], 1};
			}
			case opcode::ldfield_:
				return {initialized(field_at(operands.peek_as<object_ref>(), instruction.operand, image),
					"read of uninitialized field"), 1};
			default: invalid("unsupported managed operand read");
			}
		}

		bool execute_shared_instruction(const decoded_instruction &instruction, local_operands &operands, const module &image) const
		{
			if (instruction.op == opcode::call_std_)
			{
				try { return operands.execute_atomic(static_cast<standard_function>(instruction.operand)); }
				// A failed atomic op changes neither its operands nor the counter. The VM handles it normally.
				catch (const std::runtime_error &) { return false; }
			}
			switch (instruction.op)
			{
			case opcode::ldglobal_: case opcode::arrlen_: case opcode::ldelem_: case opcode::ldtuple_: case opcode::ldfield_: break;
			default: return false;
			}
			const std::shared_lock guard(_managed_access);
			auto [loaded, count] = load_managed_operand(instruction, operands, image);
			// New heap references must be installed by the VM so every live slot is visible to GC.
			if (heap_reference(loaded))
				return false;
			operands.replace(count, std::move(loaded));
			return true;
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
			if (_active == _root && !_worker_stop.stop_possible())
				report_uncaught("uncaught exception", exception);
			const auto *text = std::get_if<string_value>(&exception);
			// A VM cancellation retains this borrowed string through cleanup and rethrow.
			const auto status = text && text->text().data() == cancellation_message ? task_status::cancelled : task_status::failed;
			complete_task(std::move(exception), status);
		}

		[[noreturn]] static void report_uncaught(std::string_view prefix, const value &exception)
		{
			if (const auto *text = std::get_if<string_value>(&exception))
				throw std::runtime_error(std::string(prefix) + ": " + std::string(text->text()));
			throw std::runtime_error(std::string(prefix));
		}

		void finish_run()
		{
			if (!_pending_tasks.empty())
				invalid("task deadlock: no task can make progress");
			if (!_failed_tasks.empty())
				report_uncaught("uncaught task exception", *(*_failed_tasks.begin())->result);
		}

		void complete_task(std::optional<value> result, task_status status)
		{
			if (_active->generator)
			{
				auto &state = *_active->generator;
				_active->status = task_status::finished;
				state.current.reset();
				const bool closing = state.closing;
				_active = generator_caller(state);
				if (status == task_status::failed || status == task_status::cancelled)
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

		void request_coroutine_cancel(task_ref task)
		{
			task->cancellation_requested = true;
			auto *resuming = task;
			while (resuming->producing)
				resuming = resuming->producing;
			if (auto *awaited = std::exchange(resuming->awaiting, nullptr); awaited && awaited->status == task_status::pending)
			{
				std::erase(awaited->waiters, resuming);
				_ready_tasks.push_back(resuming);
			}
		}

		bool cancel_task(task_ref task)
		{
			if (!task || task == _root || task->status != task_status::pending || task->is_signal || task->cancellation_requested)
				return false;
			if (!task->frames.empty())
			{
				request_coroutine_cancel(task);
				return true;
			}

			const auto timer = std::ranges::find_if(_timers, [task](const auto &entry) { return entry.second == task; });
			const auto socket = std::ranges::find_if(_socket_tasks, [task](const auto &entry) { return entry.first == task; });
			const auto process = std::ranges::find_if(_process_tasks, [task](const auto &entry) { return entry.first == task; });
			const auto file = std::ranges::find_if(_file_tasks, [task](const auto &entry) { return entry.second == task; });
			const auto web = std::ranges::find_if(_http_tasks, [task](const auto &entry) { return entry.second == task; });
			const auto parallel = std::ranges::find_if(_parallel_tasks, [task](const auto &entry) { return entry.second == task; });
			const auto shared = std::ranges::find_if(_shared_tasks, [task](const auto &entry) { return entry.second.task == task; });
			if (timer != _timers.end())
				_timers.erase(timer);
			else if (socket != _socket_tasks.end())
			{
				_standard_library.cancel_socket(socket->second);
				_socket_tasks.erase(socket);
			}
			else if (process != _process_tasks.end())
				_process_tasks.erase(process);
			else if (file != _file_tasks.end() && _file_io->discard_pending(file->first))
				_file_tasks.erase(file);
			else if (web != _http_tasks.end())
			{
				_http.cancel(web->first);
				_http_tasks.erase(web);
			}
			else if (parallel != _parallel_tasks.end() && _workers->cancel(parallel->first))
				_parallel_tasks.erase(parallel);
			else if (shared != _shared_tasks.end() && shared->second.channel->cancel(_mailbox.get(), shared->first))
				_shared_tasks.erase(shared);
			else
				return false;
			finish_task(task, string_value{cancellation_message}, task_status::cancelled);
			return true;
		}

		task_ref active_coroutine() const
		{
			auto *task = _active;
			while (task->generator)
				task = task->generator->caller;
			return task;
		}

		bool check_task_cancellation()
		{
			if (!std::exchange(active_coroutine()->cancellation_requested, false))
				return false;
			throw_exception(string_value{cancellation_message});
			return true;
		}

		void interrupt_worker()
		{
			if (!_worker_stop.stop_requested() || (_active && active_coroutine()->critical_depth != 0) ||
				std::exchange(_worker_interrupted, true))
				return;
			const std::vector<task_ref> pending(_pending_tasks.begin(), _pending_tasks.end());
			for (auto *task : pending)
			{
				if (task == _root)
					request_coroutine_cancel(task);
				else
					cancel_task(task);
			}
			if (_active)
				check_task_cancellation();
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
			std::optional<std::string> contents;
			if (write)
				contents.emplace(pop_as<string_value>().text());
			auto path = std::string(pop_as<string_value>().text());
			submit_file_task(type_index, async_file_io::text_operation(std::move(path), std::move(contents)));
		}

		void submit_file_task(std::uint32_t type_index, async_file_io::operation run)
		{
			constexpr std::size_t max_pending_tasks = 32;
			if (_file_tasks.size() >= max_pending_tasks)
				invalid("too many pending async file operations");
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			if (!_file_io)
				_file_io = std::make_unique<async_file_io>();
			_file_tasks.emplace(_file_io->submit(std::move(run)), task);
			_pending_tasks.insert(task);
			push(task);
		}

		void complete_file_tasks()
		{
			if (_file_tasks.empty())
				return;
			for (const auto &result : _file_io->take_completed())
			{
				const auto task = _file_tasks.find(result.id);
				const auto type = task_layout(_module, task->second->type_index).result;
				auto payload = std::visit([&](const auto &item) { return standard_result_value(item, type); }, result.payload);
				finish_task(task->second, std::move(payload),
					result.failed ? task_status::failed : task_status::finished);
				_file_tasks.erase(task);
			}
		}

		void check_socket_write(std::int32_t handle) const
		{
			if (std::ranges::any_of(_socket_tasks, [handle](const auto &pending) {
				return pending.second.handle == handle && pending.second.action == socket_action::send;
			}))
				throw std::runtime_error("another TCP send is pending on this socket");
		}

		void submit_socket_task(standard_function function, std::uint32_t type_index, std::span<standard_value> arguments)
		{
			if (_socket_tasks.size() >= 32)
				throw std::runtime_error("too many pending async socket operations");
			submit_polled_task(_socket_tasks, type_index, [&] {
				if (function == standard_function::tcp_send_async)
					check_socket_write(std::get<std::int32_t>(arguments[0]));
				return _standard_library.start_socket(function, arguments);
			});
		}

		void submit_process_task(standard_function function, std::uint32_t type_index, std::span<standard_value> arguments)
		{
			if (_process_tasks.size() >= 64)
				throw std::runtime_error("too many pending async process operations");
			submit_polled_task(_process_tasks, type_index, [&] { return _standard_library.start_process(function, arguments); });
		}

		template<typename Tasks, typename Start>
		void submit_polled_task(Tasks &tasks, std::uint32_t type_index, Start start)
		{
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			_pending_tasks.insert(task);
			try
			{
				tasks.emplace_back(task, start());
			}
			catch (const std::runtime_error &error)
			{
				finish_task(task, standard_string(error.what()), task_status::failed);
			}
			push(task);
		}

		void complete_socket_tasks()
		{
			complete_polled_tasks(_socket_tasks, [this](socket_operation &operation) {
				return _standard_library.poll_socket(operation);
			});
		}

		template<typename Tasks, typename Poll>
		void complete_polled_tasks(Tasks &tasks, Poll poll)
		{
			for (auto pending = tasks.begin(); pending != tasks.end();)
			{
				auto &[task, operation] = *pending;
				decltype(poll(operation)) result;
				try
				{
					result = poll(operation);
				}
				catch (const std::runtime_error &error)
				{
					finish_task(task, standard_string(error.what()), task_status::failed);
					pending = tasks.erase(pending);
					continue;
				}
				if (!result)
				{
					++pending;
					continue;
				}
				const auto result_type = task_layout(_module, task->type_index).result;
				const auto payload = std::visit([&](const auto &item) {
					return standard_result_value(item, result_type);
				}, *result);
				finish_task(task, payload, task_status::finished);
				pending = tasks.erase(pending);
			}
		}

		void wait_for_sockets(std::chrono::steady_clock::time_point deadline)
		{
			std::vector<const socket_operation *> operations;
			operations.reserve(_socket_tasks.size());
			for (const auto &pending : _socket_tasks)
				operations.push_back(&pending.second);
			_standard_library.wait_sockets(operations, deadline);
		}

		void wait_for_pending_work()
		{
			if (_debugger)
				debug_wait();
			using clock = std::chrono::steady_clock;
			const bool files = !_file_tasks.empty();
			const bool sockets = !_socket_tasks.empty();
			const bool http = !_http_tasks.empty();
			const bool parallel = !_parallel_tasks.empty();
			const bool instructions = !_instruction_slices.empty();
			const bool shared = !_shared_tasks.empty();
			auto deadline = _timers.empty() ? clock::time_point::max() : _timers.begin()->first;
			if (_debugger || _worker_stop.stop_possible() || !_process_tasks.empty() || _queued_foreign_callbacks != 0 ||
				static_cast<int>(files) + static_cast<int>(sockets) + static_cast<int>(http) +
					static_cast<int>(parallel) + static_cast<int>(instructions) + static_cast<int>(shared) > 1)
				deadline = std::min(deadline, clock::now() + std::chrono::milliseconds(2));
			if (files)
				_file_io->wait(deadline == clock::time_point::max() ? std::nullopt : std::optional(deadline));
			else if (sockets)
				wait_for_sockets(deadline);
			else if (http)
				_http.wait(deadline);
			else if (shared)
				_mailbox->wait(deadline == clock::time_point::max() ? std::nullopt : std::optional(deadline));
			else if (parallel)
				_workers->wait(deadline == clock::time_point::max() ? std::nullopt : std::optional(deadline));
			else if (instructions)
				_instruction_workers->wait(deadline == clock::time_point::max() ? std::nullopt : std::optional(deadline));
			else
				std::this_thread::sleep_until(deadline);
		}

		void submit_http_task(standard_function operation, std::uint32_t type_index, std::span<standard_value> arguments)
		{
			if (_http_tasks.size() >= 16)
				throw std::runtime_error("too many pending HTTP or TLS requests");
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			_pending_tasks.insert(task);
			try
			{
				const auto integer = [&](std::size_t slot) { return std::get<std::int32_t>(arguments[slot]); };
				const auto text = [&](std::size_t slot) { return std::get<std::string>(std::move(arguments[slot])); };
				const auto bytes = [&](std::size_t slot) { return std::get<std::vector<std::byte>>(std::move(arguments[slot])); };
				std::uint64_t id;
				switch (operation)
				{
				case standard_function::tls_connect: id = _http.connect_tls(text(0), integer(1), integer(2), text(3)); break;
				case standard_function::tls_read: id = _http.read_tls(integer(0), integer(1), integer(2)); break;
				case standard_function::tls_write: id = _http.write_tls(integer(0), bytes(1), integer(2)); break;
				default:
					id = _http.submit({text(0), text(1), std::get<std::vector<std::string>>(std::move(arguments[2])),
						bytes(3), integer(4), text(5)});
					break;
				}
				_http_tasks.emplace(id, task);
			}
			catch (const std::runtime_error &error)
			{
				finish_task(task, standard_string(error.what()), task_status::failed);
			}
			push(task);
		}

		void complete_http_tasks()
		{
			if (_http_tasks.empty())
				return;
			for (const auto &completed : _http.take_completed())
			{
				const auto pending = _http_tasks.find(completed.id);
				auto *task = pending->second;
				std::visit([&](const auto &item) {
					if constexpr (std::is_same_v<std::decay_t<decltype(item)>, std::string>)
						finish_task(task, standard_string(item), task_status::failed);
					else
						finish_task(task, standard_result_value(item, task_layout(_module, task->type_index).result),
							task_status::finished);
				}, completed.result);
				_http_tasks.erase(pending);
			}
		}

		struct worker_snapshot
		{
			const module &image;
			std::map<const gc_node *, worker_aggregate_ref> copies;
			std::map<std::uint32_t, std::shared_ptr<const std::vector<std::string>>> field_names;
			std::vector<worker_aggregate> aggregates;
			std::vector<std::span<const value>> pending;
			std::size_t values = 0;
			std::size_t text_bytes = 0;
			bool channel_message = false;
		};

		static worker_value snapshot(const value &input, worker_snapshot &state)
		{
			if (++state.values > max_values)
				invalid("parallel value size limit exceeded");
			return std::visit([&](const auto &item) -> worker_value {
				using T = std::decay_t<decltype(item)>;
				if constexpr (std::is_same_v<T, array_ref> || std::is_same_v<T, tuple_ref> ||
					std::is_same_v<T, closure_ref> || std::is_same_v<T, object_ref>)
				{
					if (!item)
						return worker_null{};
					const auto [position, inserted] = state.copies.try_emplace(item.node(), worker_aggregate_ref{state.aggregates.size()});
					if (!inserted)
						return position->second;
					if constexpr (std::is_same_v<T, closure_ref>)
					{
						state.aggregates.push_back({worker_aggregate::kind::closure, item->type_index, item->target_index, {}});
						state.pending.push_back(item->captures.view());
					}
					else if constexpr (std::is_same_v<T, object_ref>)
					{
						auto &names = state.field_names[item->type_index];
						if (!names)
						{
							auto fields = std::make_shared<std::vector<std::string>>();
							const auto &layout = class_type(state.image, item->type_index).member_indices;
							fields->reserve(layout.size());
							for (const auto member : layout)
								fields->push_back(state.image._string.strings[state.image._member.entries[member].name]);
							names = std::move(fields);
						}
						state.aggregates.push_back({worker_aggregate::kind::object, item->type_index, 0, {}, names});
						state.pending.push_back(item->fields.view().first(names->size()));
					}
					else
					{
						const auto kind = std::is_same_v<T, array_ref> ? worker_aggregate::kind::array : worker_aggregate::kind::tuple;
						state.aggregates.push_back({kind, item->type_index, 0, {}});
						state.pending.push_back(item->elements.view());
					}
					return position->second;
				}
				else if constexpr (std::is_same_v<T, string_value>)
				{
					const auto text = item.text();
					if (text.size() > module::max_file_size - state.text_bytes)
						invalid("parallel value text exceeds 16 MiB");
					state.text_bytes += text.size();
					return std::string(text);
				}
				else if constexpr (std::is_same_v<T, task_ref> || std::is_same_v<T, generator_ref>)
					invalid("parallel values cannot contain tasks or generators");
				else if constexpr (std::is_same_v<T, c_pointer>)
					invalid("parallel values cannot contain native pointers");
				else if constexpr (std::is_same_v<T, parallel_channel_ref>)
				{
					// Queueing a channel in itself or in another queued channel would form a native ownership cycle.
					if (state.channel_message)
						invalid("parallel channel messages cannot contain channel handles");
					return item;
				}
				else
					return item;
			}, input);
		}

		static std::vector<worker_aggregate> finish_snapshot(worker_snapshot &state)
		{
			// Discover edges iteratively. Node indices preserve aliases without owning each other.
			for (std::size_t index = 0; index < state.pending.size(); ++index)
			{
				const auto fields = state.pending[index];
				if (fields.size() > max_values - state.values)
					invalid("parallel value size limit exceeded");
				std::vector<worker_value> elements;
				elements.reserve(fields.size());
				for (const auto &field : fields)
					elements.push_back(snapshot(field, state));
				state.aggregates[index].elements = std::move(elements);
			}
			return std::move(state.aggregates);
		}

		value restore(const worker_value &input, std::span<const value> roots)
		{
			return std::visit([&](const auto &item) -> value {
				using T = std::decay_t<decltype(item)>;
				if constexpr (std::is_same_v<T, std::string>)
				{
					return standard_string(item, roots);
				}
				else if constexpr (std::is_same_v<T, worker_null>)
					return static_cast<object_ref>(nullptr);
				else if constexpr (std::is_same_v<T, worker_aggregate_ref>)
					return roots[item.index];
				else
					return item;
			}, input);
		}

		std::vector<value> restore_aggregates(std::span<const worker_aggregate> aggregates)
		{
			std::vector<value> roots;
			roots.reserve(aggregates.size());
			// Publish every handle before restoring fields that may point back to it.
			for (const auto &entry : aggregates)
			{
				const auto count = entry.elements.size();
				const auto slots = std::max(std::size_t{1}, count);
				const auto bytes = managed_slots::bytes_for(count);
				switch (entry.storage)
				{
				case worker_aggregate::kind::array:
					prepare_allocation(slots, _array_slots, max_values, "array allocation limit exceeded", roots);
					roots.emplace_back(make_array(entry.type_index, count));
					break;
				case worker_aggregate::kind::tuple:
					prepare_allocation(slots, _tuple_slots, max_values, "tuple allocation limit exceeded", roots);
					roots.emplace_back(_heap.make_movable_with_tail<tuple_storage>(_tuple_slots, slots, bytes, entry.type_index));
					break;
				case worker_aggregate::kind::closure:
					prepare_allocation(count + 1, _closure_slots, max_values, "closure allocation limit exceeded", roots);
					roots.emplace_back(_heap.make_movable_with_tail<closure_storage>(_closure_slots, count + 1, bytes,
						entry.type_index, entry.target_index));
					break;
				case worker_aggregate::kind::object:
					roots.emplace_back(allocate_object(entry.type_index, roots));
					break;
				}
			}
			const auto &image = current_module();
			std::map<std::pair<std::uint32_t, const std::vector<std::string> *>,
				std::vector<std::optional<std::size_t>>> field_offsets;
			for (std::size_t index = 0; index < aggregates.size(); ++index)
			{
				const auto &entry = aggregates[index];
				const auto fill = [&](auto destination, auto member) {
					for (std::size_t i = 0; i < entry.elements.size(); ++i)
					{
						auto element = restore(entry.elements[i], roots);
						write_managed(*destination.node(), (destination.operator->()->*member)[i], std::move(element));
					}
				};
				switch (entry.storage)
				{
				case worker_aggregate::kind::array: fill(std::get<array_ref>(roots[index]), &array_storage::elements); break;
				case worker_aggregate::kind::tuple: fill(std::get<tuple_ref>(roots[index]), &tuple_storage::elements); break;
				case worker_aggregate::kind::closure: fill(std::get<closure_ref>(roots[index]), &closure_storage::captures); break;
				case worker_aggregate::kind::object:
				{
					if (!entry.object_fields || entry.object_fields->size() != entry.elements.size())
						invalid("parallel object field layout is invalid");
					auto [positions, added] = field_offsets.try_emplace({entry.type_index, entry.object_fields.get()});
					auto &offsets = positions->second;
					if (added)
					{
						std::map<std::string_view, std::size_t> destination;
						for (const auto member : class_type(image, entry.type_index).member_indices)
						{
							const auto &field = image._member.entries[member];
							destination.emplace(image._string.strings[field.name], field.offset);
						}
						offsets.reserve(entry.elements.size());
						for (const auto &name : *entry.object_fields)
						{
							const auto found = destination.find(name);
							offsets.push_back(found == destination.end() ? std::optional<std::size_t>{} : found->second);
						}
					}
					const auto object = std::get<object_ref>(roots[index]);
					const auto &layout = class_type(image, entry.type_index).member_indices;
					for (std::size_t i = 0; i < entry.elements.size(); ++i)
						if (offsets[i])
						{
							auto field = restore(entry.elements[i], roots);
							const auto offset = *offsets[i];
							const auto &declaration = image._member.entries[layout[offset]];
							const auto type = read_type(image, declaration.type_index);
							const auto *null = std::get_if<object_ref>(&field);
							if (matches_type(field, type) || (null && !*null && (type.object_index || type.base == basetype_t::cptr_)))
								write_managed(*object.node(), object->fields[offset], std::move(field));
						}
					break;
				}
				}
			}
			return roots;
		}

		std::optional<value> restore_payload(const worker_payload &payload)
		{
			if (std::holds_alternative<std::monostate>(payload.root))
				return std::nullopt;
			const auto roots = restore_aggregates(payload.aggregates);
			return restore(payload.root, roots);
		}

		worker_result worker_outcome()
		{
			worker_snapshot state{current_module()};
			const bool failed = _root->status != task_status::finished;
			try
			{
				auto root = _root->result ? snapshot(*_root->result, state) : worker_value{};
				return {{std::move(root), finish_snapshot(state)}, failed, {}};
			}
			catch (const std::runtime_error &error)
			{
				return {{std::string("parallel worker could not transfer its ") +
					(failed ? "exception: " : "result: ") + error.what(), {}}, true, {}};
			}
		}

		worker_result run_worker(std::uint32_t target, std::span<const worker_value> captures,
			std::span<const worker_aggregate> aggregates)
		{
			if (_worker_stop.stop_requested())
				return {{std::string(cancellation_message), {}}, true, {}};
			begin_root();
			{
				const auto roots = restore_aggregates(aggregates);
				for (const auto &capture : captures)
					push(restore(capture, roots));
			}
			call(_functions[target]);
			if (const auto startup = module_function_record(_module, worker_initializer_section_name))
			{
				const auto &initializer = _functions[*startup];
				if (initializer.foreign || !initializer.parameters.empty() || initializer.result != value_type{})
					invalid("invalid parallel worker initializer");
				// Execute initialization on top of the worker frame before its first instruction.
				call(initializer);
			}
			run_loop();
			return worker_outcome();
		}

		const function &parallel_target(std::uint32_t type_index, closure_ref operation) const
		{
			if (_worker_stop.stop_requested())
				invalid(cancellation_message);
			const auto &target = _functions[operation->target_index];
			if (target.foreign || function_signature(_module, operation->type_index).params.size() != 0 ||
				target.result != task_result(_module, type_index))
				invalid("parallel operation must be a matching xlang function with no arguments");
			return target;
		}

		void submit_shared_vm_task(std::uint32_t type_index, closure_ref operation)
		{
			parallel_target(type_index, operation);
			const auto target = operation->target_index;
			for (const auto &capture : operation->captures)
				push(capture);
			create_coroutine(target, type_index, false, false, true);
		}

		void submit_parallel_task(std::uint32_t type_index, closure_ref operation)
		{
			parallel_target(type_index, operation);
			const auto index = operation->target_index;
			worker_snapshot state{current_module()};
			std::vector<worker_value> captures;
			captures.reserve(operation->captures.size());
			for (const auto &value : operation->captures)
				captures.push_back(snapshot(value, state));
			auto aggregates = finish_snapshot(state);

			if (!_workers)
				_workers = std::make_unique<parallel_workers>(_worker_budget);
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			const auto id = _workers->submit([original = &_module, image = _replacement, directory = _module_directory,
				budget = _workers->budget(), debugger = _debugger, debug_image = _replacement ? _replacement : _debug_image,
				index, captures = std::move(captures),
				aggregates = std::move(aggregates)](std::stop_token stop) {
				worker_output buffer;
				std::ostream output(&buffer);
				worker_result result;
				try
				{
					result = interpreter(image ? *image : *original, output, directory, nullptr, std::move(stop), budget,
						debugger, debug_image)
						.run_worker(index, captures, aggregates);
				}
				catch (const debugger_stopped &)
				{
					return worker_result{{std::string(cancellation_message), {}}, true, {}};
				}
				catch (const std::runtime_error &error)
				{
					result = {{std::string(error.what()), {}}, true, {}};
				}
				result.output = buffer.take();
				return result;
			});
			_parallel_tasks.emplace(id, task);
			_pending_tasks.insert(task);
			push(task);
		}

		void complete_parallel_tasks()
		{
			if (_parallel_tasks.empty())
				return;
			for (const auto &completed : _workers->take_completed())
			{
				const auto pending = _parallel_tasks.find(completed.id);
				auto *task = pending->second;
				const auto &result = completed.result;
				if (!result.output.empty())
				{
					_output << result.output;
					if (!_output)
						invalid("cannot write parallel worker output");
				}
				auto payload = restore_payload(result.payload);
				if (!result.failed)
				{
					const auto expected = task_result(_module, task->type_index);
					if (payload)
						expect_type(_module, *payload, expected);
					else if (expected != value_type{})
						invalid("parallel worker returned no value");
				}
				finish_task(task, std::move(payload), result.failed ? task_status::failed : task_status::finished);
				_parallel_tasks.erase(pending);
			}
		}

		bool dispatch_instruction_slice(task_storage &task, std::uint32_t limit)
		{
			constexpr std::size_t max_snapshot_slots = 2048;
			constexpr unsigned max_instruction_workers = 2;
			const auto &frame = task.frames.back();
			if (_instruction_workers_unavailable || std::exchange(task.resume_on_vm, false) ||
				limit < 16 || _instruction_slices.size() >= max_instruction_workers ||
				frame.locals.size() + frame.arguments.size() + task.stack.size() - frame.stack_base > max_snapshot_slots)
				return false;
			auto pc = frame.pc;
			switch (decode_instruction(*frame.code, pc).op)
			{
			case opcode::ldloc_: case opcode::ldarg_: case opcode::ldc_i32_: case opcode::ldc_wide_integer_:
			case opcode::ldc_floating_: case opcode::jmp_: case opcode::jz_:
			case opcode::ldglobal_: case opcode::arrlen_: case opcode::ldelem_: case opcode::ldtuple_: case opcode::ldfield_: break;
			default: return false;
			}

			if (!_instruction_workers)
			{
				try { _instruction_workers = std::make_unique<parallel_workers>(nullptr, max_instruction_workers); }
				catch (const std::system_error &)
				{
					_instruction_workers_unavailable = true;
					return false;
				}
			}
			// The original frame stays rooted while the worker changes only its own local operands.
			auto slice = std::make_shared<instruction_slice>(instruction_slice{frame.code, frame.pc,
				max_values - frame.stack_base, std::min(limit, instruction_slice_limit), frame.locals, frame.arguments,
				{task.stack.begin() + frame.stack_base, task.stack.end()}});
			const auto id = _instruction_workers->submit([this, slice, image = frame.image](std::stop_token stop) {
				slice->run(stop, [&](const decoded_instruction &instruction, local_operands &operands) {
					return execute_shared_instruction(instruction, operands, image ? *image : _module);
				});
				return worker_result{};
			});
			_instruction_slices.emplace(id, pending_instruction_slice{&task, std::move(slice)});
			return true;
		}

		void complete_instruction_slices()
		{
			if (_instruction_slices.empty())
				return;
			const auto completed = _instruction_workers->take_completed();
			for (const auto &entry : completed)
			{
				auto pending = _instruction_slices.extract(entry.id);
				const auto &[task, slice] = pending.mapped();
				if (slice->error)
					std::rethrow_exception(slice->error);
				auto &frame = task->frames.back();
				frame.pc = slice->pc;
				frame.locals = std::move(slice->locals);
				task->stack.resize(frame.stack_base);
				task->stack.insert(task->stack.end(), std::make_move_iterator(slice->stack.begin()),
					std::make_move_iterator(slice->stack.end()));
				task->resume_on_vm = slice->resume_on_vm;
				_shared_instruction_count += std::min<std::int64_t>(slice->executed, INT64_MAX - _shared_instruction_count);
				_ready_tasks.push_back(task);
			}
			if (!completed.empty() && _heap.collecting())
				advance_heap();
		}

		void submit_channel_task(std::uint32_t type_index, parallel_channel_ref channel, std::optional<worker_payload> message)
		{
			if (_shared_tasks.size() >= 1024)
				invalid("parallel channel task limit exceeded");
			if (!_mailbox)
				_mailbox = std::make_shared<parallel_mailbox>();
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
			const auto id = _next_shared_task++;
			_shared_tasks.emplace(id, shared_operation{channel, task});
			_pending_tasks.insert(task);
			if (message)
				channel->send(_mailbox, id, std::move(*message));
			else
				channel->receive(_mailbox, id);
			push(task);
		}

		void complete_shared_tasks()
		{
			if (_shared_tasks.empty())
				return;
			for (const auto &completed : _mailbox->take_completed())
			{
				const auto pending = _shared_tasks.find(completed.id);
				finish_task(pending->second.task, restore_payload(completed.payload),
					completed.failed ? task_status::failed : task_status::finished);
				_shared_tasks.erase(pending);
			}
		}

		void call_shared(standard_function function, std::uint32_t type_index)
		{
			using fn = standard_function;
			local_operands operands{_active->stack, _active->frames.back().stack_base, max_values};
			if (operands.execute_atomic(function))
				return;
			switch (function)
			{
			case fn::parallel_channel_create: push(std::make_shared<parallel_channel>(pop_as<std::int32_t>())); break;
			case fn::parallel_channel_send:
			{
				const auto message = pop();
				const auto channel = pop_as<parallel_channel_ref>();
				worker_snapshot state{current_module()};
				state.channel_message = true;
				auto root = snapshot(message, state);
				submit_channel_task(type_index, channel, worker_payload{std::move(root), finish_snapshot(state)});
				break;
			}
			case fn::parallel_channel_receive: submit_channel_task(type_index, pop_as<parallel_channel_ref>(), {}); break;
			case fn::parallel_channel_close: pop_as<parallel_channel_ref>()->close(); break;
			case fn::parallel_atomic_create:
				push(std::make_shared<parallel_atomic>(local_operands::atomic_integer(operands.pop_as<wide_integer>())));
				break;
			default: invalid("unknown parallel shared operation");
			}
		}

		void deliver_task(const task_storage &task)
		{
			if (task.status == task_status::failed || task.status == task_status::cancelled)
				throw_exception(*task.result);
			else if (task.result)
				push(*task.result);
		}

		void await_task(std::uint32_t expected = no_module_index)
		{
			if (_active->generator && !_active->generator->asynchronous)
				invalid("a generator cannot await a task");
			if (check_task_cancellation())
				return;
			auto *task = pop_as<task_ref>();
			if (expected != no_module_index && task->type_index != expected)
				invalid("await task does not match its declared type");
			if (task == _active)
				invalid("task cannot await itself");
			task->observed = true;
			if (task->status == task_status::pending)
			{
				_active->awaiting = task;
				task->waiters.push_back(_active);
				_heap.write_barrier(*_active, task);
				_heap.write_barrier(*task, _active);
				_active = nullptr;
			}
			else
			{
				_failed_tasks.erase(task);
				deliver_task(*task);
			}
		}

		void create_coroutine(std::uint32_t function_index, std::uint32_t type_index, bool generator, bool asynchronous,
			bool shared_vm = false)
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
			task->shared_vm = shared_vm;
			if (_debugger)
				task->trace_id = _debugger->next_task.fetch_add(1, std::memory_order_relaxed);
			else if (_trace)
				task->trace_id = _next_trace_id++;
			task->frames.push_back({&target, target.code, _replacement, 0,
				{_active->stack.begin() + base, _active->stack.end()}, std::vector<value>(target.local_count)});
			_slot_count += slots;
			_active->stack.resize(base);
			if (generator)
			{
				task->generator.emplace(generator_state{.slots = _slot_count, .asynchronous = asynchronous});
				push(generator_ref{task});
				return;
			}
			_pending_tasks.insert(task);
			if (!shared_vm || _trace || active_coroutine()->critical_depth != 0 ||
				!dispatch_instruction_slice(*task, _task_quantum ? _task_quantum : instruction_slice_limit))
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
			unsigned depth = 1;
			for (auto *caller = _active; caller->generator; caller = caller->generator->caller)
				if (++depth > max_inheritance_depth)
					invalid("generator nesting limit exceeded");
			state.caller = _active;
			_active->producing = producer;
			_heap.write_barrier(*_active, producer);
			_heap.write_barrier(*producer, _active);
			state.closing = closing;
			if (closing)
				producer->frames.back().pc = *state.close_pc;
			state.close_pc.reset();
			state.current.reset();
			_active = producer;
		}

		static task_ref generator_caller(generator_state &state)
		{
			auto *caller = std::exchange(state.caller, nullptr);
			caller->producing = nullptr;
			return caller;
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
			auto *caller = generator_caller(state);
			// A suspended generator keeps its frame when it is no longer an active GC root.
			_active->trace([&](gc_node *child) { _heap.write_barrier(*_active, child); });
			_active = caller;
			push(true);
		}

		void allocate_array(std::uint32_t index)
		{
			const auto length = pop_as<std::int32_t>();
			if (length < 0)
				invalid("array length cannot be negative");
			const auto count = static_cast<std::size_t>(length);
			prepare_allocation(std::max(std::size_t{1}, count), _array_slots, max_values, "array allocation limit exceeded");
			push(make_array(index, count));
		}

		array_ref make_array(std::uint32_t index, std::size_t count)
		{
			const auto &layout = std::get<module::type_section::array_type>(_module._type.entries[index].info);
			const auto type = read_type(_module, layout.type_index);
			return _heap.make_movable_with_tail<array_storage>(_array_slots, std::max(std::size_t{1}, count),
				managed_slots::bytes_for(count), index, type, default_value(type));
		}

		tuple_ref make_tuple(std::uint32_t index, std::span<const value> elements, std::span<const value> extra_roots = {})
		{
			const auto &layout = aggregate_elements(index);
			const auto count = layout.size();
			const auto slots = std::max(std::size_t{1}, count);
			prepare_allocation(slots, _tuple_slots, max_values, "tuple allocation limit exceeded",
				extra_roots.empty() ? elements : extra_roots);
			for (std::size_t i = 0; i < count; ++i)
				expect_type(_module, elements[i], read_type(_module, layout[i]));
			return _heap.make_movable_with_tail<tuple_storage>(_tuple_slots, slots, managed_slots::bytes_for(count), index, elements);
		}

		void allocate_tuple(std::uint32_t index)
		{
			const auto count = aggregate_elements(index).size();
			if (count > _active->stack.size() - _active->frames.back().stack_base)
				invalid("not enough operands to construct tuple");
			const auto base = _active->stack.size() - count;
			const auto elements = std::span<const value>(_active->stack).subspan(base);
			const auto tuple = make_tuple(index, elements);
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
			const auto closure = _heap.make_movable_with_tail<closure_storage>(_closure_slots, count + 1,
				managed_slots::bytes_for(count), type_index, target_index, captures);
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
			if (!_jit_cache.empty() && _task_quantum == 0 && _foreign_callback_callers.empty() && call_jit(target, base))
				return;
			if (_require_native_entry && _active == _root && _active->frames.empty())
				invalid("entry function is not supported by LLVM JIT");
			_active->frames.push_back({&target, target.code, _replacement, base,
				{_active->stack.begin() + base, _active->stack.end()}, std::vector<value>(target.local_count)});
			_active->stack.resize(base);
			_slot_count += slots;
		}

		struct jit_string_input
		{
			jit_string_view view;
			string_value source;
		};

		struct jit_aggregate_input
		{
			std::span<const value> source;
			std::vector<jit_value> elements;
			jit_aggregate_view view{};
		};

		struct jit_inputs
		{
			const module &image;
			std::map<std::pair<const void *, std::size_t>, jit_string_input> strings;
			std::map<array_ref, jit_aggregate_input> arrays;
			std::map<tuple_ref, jit_aggregate_input> tuples;
			std::map<closure_ref, jit_aggregate_input> closures;
			std::map<object_ref, jit_aggregate_input> objects;
			std::vector<jit_aggregate_input *> pending;
		};

		struct jit_decoded_references
		{
			std::map<const jit_string_view *, string_value> strings;
			std::map<const jit_aggregate_view *, value> aggregates;
			std::vector<value> roots;
			std::vector<std::pair<const jit_aggregate_view *, value>> pending;
		};

		struct jit_outputs
		{
			std::vector<jit_value> globals;
			jit_value result{};

		};

		struct unsupported_jit_input {};

		static jit_value encode_jit_value(const value &input, jit_inputs &inputs)
		{
			if (std::holds_alternative<std::monostate>(input))
				return {};
			if (const auto *integer = std::get_if<std::int32_t>(&input))
				return {std::bit_cast<std::uint32_t>(*integer), static_cast<std::uint64_t>(basetype_t::int32_)};
			if (const auto *wide = std::get_if<wide_integer>(&input))
				return {wide->bits, static_cast<std::uint64_t>(wide->type)};
			if (const auto *floating = std::get_if<floating_value>(&input))
				return {std::bit_cast<std::uint64_t>(floating->number), static_cast<std::uint64_t>(floating->type)};
			if (const auto *enumeration = std::get_if<enum_value>(&input))
				return {std::bit_cast<std::uint32_t>(enumeration->number), jit_enum_type_base + enumeration->type_index};
			if (const auto *text = std::get_if<string_value>(&input))
			{
				const auto view = text->text();
				const auto key = text->storage ? static_cast<const void *>(text->storage.node()) : view.data();
				const auto [stored, inserted] = inputs.strings.try_emplace({key, view.size()});
				auto &snapshot = stored->second;
				if (inserted)
				{
					snapshot.source = *text;
					snapshot.view = {.size = view.size(), .data = view.data(), .origin = &snapshot.source};
				}
				return {reinterpret_cast<std::uintptr_t>(&snapshot.view), static_cast<std::uint64_t>(basetype_t::string_)};
			}
			const auto aggregate = [&](auto reference, auto &snapshots, std::span<const value> fields,
				std::uint64_t tag, std::uint64_t metadata) {
				const auto [stored, inserted] = snapshots.try_emplace(reference);
				auto &snapshot = stored->second;
				if (inserted)
				{
					snapshot.source = fields;
					snapshot.view = {.size = fields.size(), .data = nullptr, .metadata = metadata, .origin = &stored->first};
					inputs.pending.push_back(&snapshot);
				}
				return jit_value{reinterpret_cast<std::uintptr_t>(&snapshot.view), tag + reference->type_index};
			};
			if (const auto *array = std::get_if<array_ref>(&input))
			{
				const auto &element = (*array)->element_type;
				const auto tag = element.array_index ? jit_array_type_base + *element.array_index :
					element.tuple_index ? jit_tuple_type_base + *element.tuple_index :
					element.function_index ? jit_closure_type_base + *element.function_index :
					element.object_index ? jit_object_type_base + *element.object_index :
					element.enum_index ? jit_enum_type_base + *element.enum_index : static_cast<std::uint64_t>(element.base);
				return aggregate(*array, inputs.arrays, (*array)->elements.view(), jit_array_type_base, tag);
			}
			if (const auto *tuple = std::get_if<tuple_ref>(&input))
				return aggregate(*tuple, inputs.tuples, (*tuple)->elements.view(), jit_tuple_type_base,
					static_cast<std::uint64_t>(basetype_t::void_));
			if (const auto *closure = std::get_if<closure_ref>(&input))
				return aggregate(*closure, inputs.closures, (*closure)->captures.view(), jit_closure_type_base, (*closure)->target_index);
			if (const auto *object = std::get_if<object_ref>(&input))
				return *object ? aggregate(*object, inputs.objects, (*object)->fields.view().first(
					class_type(inputs.image, (*object)->type_index).member_indices.size()), jit_object_type_base, 0)
					: jit_value{0, static_cast<std::uint64_t>(basetype_t::object_)};
			if (const auto *boolean = std::get_if<bool>(&input))
				return {*boolean, static_cast<std::uint64_t>(basetype_t::bool_)};
			throw unsupported_jit_input{};
		}

		static void finish_jit_inputs(jit_inputs &inputs)
		{
			for (std::size_t index = 0; index < inputs.pending.size(); ++index)
			{
				auto &snapshot = *inputs.pending[index];
				snapshot.elements.reserve(snapshot.source.size());
				for (const auto &field : snapshot.source)
					snapshot.elements.push_back(encode_jit_value(field, inputs));
				snapshot.view.data = snapshot.elements.data();
			}
		}

		static value decode_jit_scalar(jit_value input)
		{
			const auto type = static_cast<basetype_t>(input.type);
			if (type == basetype_t::void_)
				return {};
			if (type == basetype_t::object_)
				return static_cast<object_ref>(nullptr);
			if (type == basetype_t::int32_)
				return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(input.bits));
			if (type == basetype_t::bool_)
				return input.bits != 0;
			if (integer_format_of(type))
				return wide_integer{type, input.bits};
			if (floating_format_of(type))
				return floating_value{type, std::bit_cast<double>(input.bits)};
			invalid("unknown LLVM JIT scalar type");
		}

		value decode_jit_value(jit_value input, jit_decoded_references &copied)
		{
			if (input.type >= jit_task_type_base)
				throw unsupported_jit_input{};
			if (input.type >= jit_enum_type_base)
				return enum_value{static_cast<std::uint32_t>(input.type - jit_enum_type_base),
					std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(input.bits))};
			const auto address = static_cast<std::uintptr_t>(input.bits);
			if (input.type == static_cast<std::uint64_t>(basetype_t::string_))
			{
				const auto *text = reinterpret_cast<const jit_string_view *>(address);
				if (text->origin)
					return *static_cast<const string_value *>(text->origin);
				if (text->size == 0)
					return string_value{};
				if (const auto existing = copied.strings.find(text); existing != copied.strings.end())
					return existing->second;
				// Both generated strings and native literals can outlive this compiled image.
				const std::string_view view(text->data, static_cast<std::size_t>(text->size));
				const string_value decoded{allocate_string(view, copied.roots)};
				copied.roots.emplace_back(decoded);
				return copied.strings.emplace(text, decoded).first->second;
			}
			if (input.type >= jit_array_type_base)
			{
				const auto *view = reinterpret_cast<const jit_aggregate_view *>(address);
				const bool object = input.type >= jit_object_type_base;
				const bool closure = !object && input.type >= jit_closure_type_base;
				const bool tuple = !object && !closure && input.type >= jit_tuple_type_base;
				if (view->origin)
				{
					if (object)
						return *static_cast<const object_ref *>(view->origin);
					if (closure)
						return *static_cast<const closure_ref *>(view->origin);
					if (tuple)
						return *static_cast<const tuple_ref *>(view->origin);
					return *static_cast<const array_ref *>(view->origin);
				}
				if (const auto existing = copied.aggregates.find(view); existing != copied.aggregates.end())
					return existing->second;
				const auto count = static_cast<std::size_t>(view->size);
				const auto slots = std::max(std::size_t{1}, count);
				const auto bytes = managed_slots::bytes_for(count);
				value result;
				if (object)
					result = allocate_object(static_cast<std::uint32_t>(input.type - jit_object_type_base), copied.roots);
				else if (closure)
				{
					prepare_allocation(count + 1, _closure_slots, max_values, "closure allocation limit exceeded", copied.roots);
					result = _heap.make_movable_with_tail<closure_storage>(_closure_slots, count + 1, bytes,
						static_cast<std::uint32_t>(input.type - jit_closure_type_base), static_cast<std::uint32_t>(view->metadata));
				}
				else if (tuple)
				{
					prepare_allocation(slots, _tuple_slots, max_values, "tuple allocation limit exceeded", copied.roots);
					result = _heap.make_movable_with_tail<tuple_storage>(_tuple_slots, slots, bytes,
						static_cast<std::uint32_t>(input.type - jit_tuple_type_base));
				}
				else
				{
					prepare_allocation(slots, _array_slots, max_values, "array allocation limit exceeded", copied.roots);
					result = make_array(static_cast<std::uint32_t>(input.type - jit_array_type_base), count);
				}
				copied.roots.push_back(result);
				copied.aggregates.emplace(view, result);
				copied.pending.emplace_back(view, result);
				return result;
			}
			return decode_jit_scalar(input);
		}

		void finish_jit_outputs(jit_decoded_references &copied)
		{
			for (std::size_t index = 0; index < copied.pending.size(); ++index)
			{
				const auto [source, destination] = copied.pending[index];
				const auto fill = [&](auto reference, auto member) {
					for (std::size_t i = 0; i < source->size; ++i)
					{
						auto element = decode_jit_value(source->data[i], copied);
						write_managed(*reference.node(), (reference.operator->()->*member)[i], std::move(element));
					}
				};
				if (const auto *array = std::get_if<array_ref>(&destination))
					fill(*array, &array_storage::elements);
				else if (const auto *tuple = std::get_if<tuple_ref>(&destination))
					fill(*tuple, &tuple_storage::elements);
				else if (const auto *object = std::get_if<object_ref>(&destination))
					fill(*object, &object_storage::fields);
				else
					fill(std::get<closure_ref>(destination), &closure_storage::captures);
			}
		}

		bool call_jit(const function &target, std::size_t base)
		{
			const auto index = static_cast<std::uint32_t>(&target - _functions.data());
			auto &compiled = _jit_cache[index];
			if (!compiled)
			{
				if (!_jit)
					return false;
				compiled = _jit->compile(current_module(), index);
			}
			if (!compiled->invoke)
				return false;
			if (compiled->schedules_tasks && (_active != _root || !_active->frames.empty() || _pending_tasks.size() != 1))
				return false;

			std::vector<jit_value> arguments;
			arguments.reserve(target.parameters.size());
			jit_inputs inputs{current_module()};
			jit_outputs outputs;
			outputs.globals.reserve(compiled->globals.size());
			try
			{
				for (std::size_t i = base; i < _active->stack.size(); ++i)
					arguments.push_back(encode_jit_value(_active->stack[i], inputs));
				for (const auto global : compiled->globals)
					outputs.globals.push_back(encode_jit_value(_globals[global], inputs));
				finish_jit_inputs(inputs);
			}
			catch (const unsupported_jit_input &)
			{
				return false;
			}
			jit_memory_usage memory{_string_bytes, _array_slots, _tuple_slots, _closure_slots, _object_slots};
			std::string output;
			const auto remaining = std::min<std::size_t>(native_frame_limit, max_frames - _active->frames.size());
			const auto depth = native_frame_limit - static_cast<std::uint32_t>(remaining);
			const auto slots = std::min<std::size_t>(native_slot_limit, max_values - _slot_count);
			const auto status = compiled->invoke(arguments.data(), &outputs.result, depth, static_cast<std::uint32_t>(slots),
				outputs.globals.data(), &memory, &output);
			const bool native_required = _require_native_entry && _active == _root && _active->frames.empty();
			const auto write_output = [&] {
				if (output.empty())
					return;
				_output << output;
				if (!_output)
					invalid("cannot write standard output");
			};
			if (!native_required && (status == jit_status::stack_limit || status == jit_status::string_limit ||
				status == jit_status::output_limit || status == jit_status::array_limit || status == jit_status::tuple_limit ||
				status == jit_status::comparison_limit || status == jit_status::closure_limit || status == jit_status::indirect_target ||
				status == jit_status::object_limit || status == jit_status::method_target || status == jit_status::task_limit))
				return false;
			const bool unobserved = status == jit_status::unobserved_task_exception;
			const bool thrown = status == jit_status::language_exception || unobserved;
			if (status != jit_status::success && !thrown)
				write_output();
			switch (status)
			{
			case jit_status::success: case jit_status::language_exception: case jit_status::unobserved_task_exception: break;
			case jit_status::uninitialized_local: invalid("read of uninitialized local slot");
			case jit_status::uninitialized_global: invalid("read of uninitialized global variable");
			case jit_status::const_global: invalid("cannot update a const global variable");
			case jit_status::operand_type: invalid("unexpected operand type");
			case jit_status::value_type: invalid("unexpected value type in bytecode");
			case jit_status::overflow: invalid("int32 arithmetic overflow");
			case jit_status::float16_overflow: invalid("float16 arithmetic overflow");
			case jit_status::float32_overflow: invalid("float32 arithmetic overflow");
			case jit_status::float64_overflow: invalid("float64 arithmetic overflow");
			case jit_status::division_by_zero: invalid("division by zero");
			case jit_status::remainder_by_zero: invalid("remainder by zero");
			case jit_status::bad_shift: invalid("shift count must be between 0 and 31");
			case jit_status::wide_shift: invalid("shift count is out of range for integer width");
			case jit_status::string_limit: invalid("string allocation limit exceeded");
			case jit_status::stack_limit: invalid("native call stack limit exceeded");
			case jit_status::output_limit: invalid("native output limit exceeded");
			case jit_status::output_error: invalid("cannot write standard output");
			case jit_status::negative_array_length: invalid("array length cannot be negative");
			case jit_status::array_limit: invalid("array allocation limit exceeded");
			case jit_status::array_bounds: invalid("array index out of bounds");
			case jit_status::uninitialized_array_element: invalid("read of uninitialized array element");
			case jit_status::tuple_limit: invalid("tuple allocation limit exceeded");
			case jit_status::tuple_bounds: invalid("invalid tuple element index");
			case jit_status::comparison_limit: invalid("native aggregate comparison limit exceeded");
			case jit_status::closure_limit: invalid("closure allocation limit exceeded");
			case jit_status::indirect_target: invalid("indirect call target is outside the native call graph");
			case jit_status::object_limit: invalid("object allocation limit exceeded");
			case jit_status::null_object: invalid("field access requires a non-null object");
			case jit_status::null_receiver: invalid("method call requires a non-null object");
			case jit_status::uninitialized_field: invalid("read of uninitialized field");
			case jit_status::const_field: invalid("cannot overwrite a const field");
			case jit_status::object_cast: invalid("object does not match the requested cast type");
			case jit_status::method_target: invalid("instance method target is outside the native call graph");
			case jit_status::cleanup_continuation: invalid("invalid cleanup return");
			case jit_status::enum_member: invalid("integer does not correspond to a member of the enum");
			case jit_status::task_limit: invalid("native task allocation limit exceeded");
			case jit_status::task_deadlock: invalid("task deadlock: no task can make progress");
			case jit_status::generator_type: invalid("invalid generator value or iteration state");
			case jit_status::generator_busy: invalid("generator is already running");
			case jit_status::generator_yield: invalid("generator cannot yield here");
			case jit_status::task_type: invalid("await task does not match its declared type");
			case jit_status::self_await: invalid("task cannot await itself");
			case jit_status::negative_sleep: invalid("sleep duration cannot be negative");
			default:
			{
				const auto code = static_cast<std::uint32_t>(status);
				const auto first = static_cast<std::uint32_t>(jit_status::integer_overflow_base);
				if (code >= first)
					if (const auto *format = integer_format_of(static_cast<basetype_t>(code - first)))
						integer_overflow(*format);
				invalid("unknown LLVM JIT result status");
			}
			}
			std::vector<value> decoded;
			decoded.reserve(outputs.globals.size());
			jit_decoded_references copied;
			std::map<array_ref, std::vector<value>> mutations;
			std::map<object_ref, std::vector<value>> field_mutations;
			std::optional<value> result;
			try
			{
				if (!compiled->schedules_tasks)
					for (const auto item : outputs.globals)
						decoded.push_back(decode_jit_value(item, copied));
				if (thrown || target.result.base != basetype_t::void_)
					result = decode_jit_value(outputs.result, copied);
				const auto stage = [&](const auto &snapshots, auto &writes) {
					for (const auto &[reference, snapshot] : snapshots)
						if (snapshot.view.modified)
						{
							auto &fields = writes[reference];
							fields.reserve(snapshot.elements.size());
							for (const auto item : snapshot.elements)
								fields.push_back(decode_jit_value(item, copied));
						}
				};
				if (!compiled->schedules_tasks)
				{
					stage(inputs.arrays, mutations);
					stage(inputs.objects, field_mutations);
				}
				finish_jit_outputs(copied);
			}
			catch (const unsupported_jit_input &)
			{
				if (!native_required)
					return false;
				invalid("native task value cannot leave its scheduler");
			}
			catch (const allocation_limit_error &)
			{
				if (!native_required)
					return false;
				write_output();
				throw;
			}
			write_output();
			const auto commit = [&](auto &writes, auto member) {
				for (auto &[reference, fields] : writes)
					for (std::size_t i = 0; i < fields.size(); ++i)
						write_managed(*reference.node(), (reference.operator->()->*member)[i], std::move(fields[i]));
			};
			commit(mutations, &array_storage::elements);
			commit(field_mutations, &object_storage::fields);
			if (!decoded.empty())
			{
				const auto guard = lock_managed();
				for (std::size_t i = 0; i < decoded.size(); ++i)
					_globals[compiled->globals[i]] = decoded[i];
			}
			_active->stack.resize(base);
			if (unobserved)
				report_uncaught("uncaught task exception", *result);
			else if (thrown)
				throw_exception(std::move(*result));
			else if (_active->frames.empty())
				complete_task(std::move(result), task_status::finished);
			else if (result)
				push(*result);
			return true;
		}

		static foreign_value encode_foreign_scalar(const value &input)
		{
			if (const auto *small = std::get_if<std::int32_t>(&input))
				return {.integer = static_cast<std::uint64_t>(static_cast<std::int64_t>(*small))};
			if (const auto *wide = std::get_if<wide_integer>(&input))
				return {.integer = wide->bits};
			if (const auto *boolean = std::get_if<bool>(&input))
				return {.integer = *boolean};
			if (const auto *floating = std::get_if<floating_value>(&input))
				return {.number = floating->number};
			const auto text = std::get<string_value>(input).text();
			if (text.find('\0') != std::string_view::npos)
				invalid("native C string arguments cannot contain NUL bytes");
			return {.text = std::string(text)};
		}

		value decode_foreign_scalar(const foreign_value &returned, basetype_t type)
		{
			if (type == basetype_t::cptr_)
				return returned.pointer ? value(c_pointer{returned.pointer}) : value(static_cast<object_ref>(nullptr));
			if (type == basetype_t::bool_)
				return returned.integer != 0;
			if (const auto *integer = integer_format_of(type))
				return checked_integer(*integer, split_integer(*integer, returned.integer));
			if (const auto *floating = floating_format_of(type))
				return checked_floating(*floating, returned.number);
			return string_value{allocate_string(returned.text)};
		}

		static foreign_value encode_foreign_value(const value &input, const foreign_type &type)
		{
			if (type.scalar == basetype_t::cptr_)
			{
				const auto *pointer = std::get_if<c_pointer>(&input);
				return {.pointer = pointer ? pointer->address : nullptr};
			}
			if (!type.struct_index)
				return encode_foreign_scalar(input);
			const auto &elements = std::get<tuple_ref>(input)->elements;
			foreign_value result;
			result.fields.reserve(type.fields.size());
			for (std::size_t i = 0; i < type.fields.size(); ++i)
				result.fields.push_back(encode_foreign_value(elements[i], type.fields[i]));
			return result;
		}

		value decode_foreign_value(const foreign_value &input, const foreign_type &type, std::vector<value> &roots)
		{
			if (!type.struct_index)
				return decode_foreign_scalar(input, type.scalar);
			std::vector<value> fields;
			fields.reserve(type.fields.size());
			for (std::size_t i = 0; i < type.fields.size(); ++i)
				fields.push_back(decode_foreign_value(input.fields[i], type.fields[i], roots));
			const auto tuple = make_tuple(*type.struct_index, fields, roots);
			roots.push_back(tuple);
			return tuple;
		}

		foreign_value call_foreign_callback(closure_ref closure, const foreign_callback_type &type,
			std::span<const foreign_value> arguments)
		{
			if (_foreign_callback_callers.size() >= 64)
				invalid("C callback nesting limit exceeded");
			prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
			auto *callback = keep(std::make_unique<task_storage>(no_module_index, _task_slots));
			callback->observed = true;
			if (_debugger)
				callback->trace_id = _active ? _active->trace_id : _debugger->next_task.fetch_add(1, std::memory_order_relaxed);
			else if (_trace)
				callback->trace_id = _next_trace_id++;
			_pending_tasks.insert(callback);
			_foreign_callback_callers.push_back(_active);
			_active = callback;
			const auto restore_caller = [&] {
				_active = _foreign_callback_callers.back();
				_foreign_callback_callers.pop_back();
				for (const auto &frame : callback->frames)
					_slot_count -= frame.locals.size() + frame.arguments.size();
				callback->frames.clear();
				callback->stack.clear();
				_pending_tasks.erase(callback);
			};
			foreign_value result;
			try
			{
				const auto target = closure->target_index;
				for (const auto &captured : closure->captures)
					push(captured);
				std::vector<value> roots;
				for (std::size_t i = 0; i < arguments.size(); ++i)
					push(decode_foreign_value(arguments[i], type.parameters[i], roots));
				call(_functions[target]);
				if (!callback->frames.empty())
					run_loop(callback);
				if (callback->status == task_status::failed || callback->status == task_status::cancelled)
					throw foreign_callback_exception{*callback->result};
				if (type.result.struct_index || type.result.scalar != basetype_t::void_)
				{
					const auto &output = callback->result ? *callback->result : callback->stack.back();
					result = encode_foreign_value(output, type.result);
				}
			}
			catch (...)
			{
				restore_caller();
				throw;
			}
			restore_caller();
			return result;
		}

		void *retain_foreign_callback(const value &input, bool deferred, std::int32_t timeout_ms = 0)
		{
			const auto *closure = std::get_if<closure_ref>(&input);
			if (!closure || !*closure) throw std::runtime_error("retained C callbacks require a function value");
			std::size_t remaining = max_foreign_layout_nodes;
			const auto type = foreign_abi_type(read_type(_module, (*closure)->type_index), true, remaining);
			if (!type || !type->callback) throw std::runtime_error("retained C callback has an incompatible signature");
			const auto &signature = type->callback;
			if (deferred)
			{
				if (signature->result.struct_index || signature->result.scalar != basetype_t::void_)
					throw std::runtime_error("deferred C callbacks must return void");
				const auto references_pointer = [](const auto &self, const foreign_type &field) -> bool {
					return field.scalar == basetype_t::cptr_ || std::ranges::any_of(field.fields,
						[&](const auto &nested) { return self(self, nested); });
				};
				if (std::ranges::any_of(signature->parameters, [&](const auto &parameter) {
					return references_pointer(references_pointer, parameter);
				})) throw std::runtime_error("deferred C callbacks cannot borrow opaque pointers");
			}
			const bool queued = deferred || timeout_ms != 0;
			const auto serial = queued ? std::optional(_next_foreign_callback++) : std::nullopt;
			foreign_value target{.callback = [this, function = *closure, signature](std::span<const foreign_value> arguments) {
				return call_foreign_callback(function, *signature, arguments);
			}};
			const auto address = _foreign.retain_callback(signature, std::move(target), serial, timeout_ms);
			try { _retained_foreign_callbacks.emplace(address, retained_foreign_callback{*closure, signature, serial.value_or(0)}); }
			catch (...) { _foreign.release_callback(address, serial.value_or(0)); throw; }
			_queued_foreign_callbacks += queued;
			return address;
		}

		bool release_foreign_callback(void *address)
		{
			const auto found = _retained_foreign_callbacks.find(address);
			if (found == _retained_foreign_callbacks.end()) return false;
			_foreign.release_callback(address, found->second.serial);
			_queued_foreign_callbacks -= found->second.serial != 0;
			_retained_foreign_callbacks.erase(found);
			return true;
		}

		void complete_foreign_callbacks()
		{
			if (_queued_foreign_callbacks == 0) return;
			for (const auto &event : _foreign.take_callback_events())
			{
				if (event.reply && !event.reply->claim()) continue;
				if (_debugger && _debugger->stopped)
				{
					if (event.reply) event.reply->finish({});
					continue;
				}
				const auto found = std::ranges::find_if(_retained_foreign_callbacks,
					[&](const auto &entry) { return entry.second.serial == event.serial; });
				if (found == _retained_foreign_callbacks.end())
				{
					if (event.reply) event.reply->finish({});
					continue;
				}
				const auto signature = found->second.type;
				try
				{
					auto result = call_foreign_callback(found->second.function, *signature, event.arguments);
					if (event.reply) event.reply->finish(std::move(result));
				}
				catch (const debugger_stopped &)
				{
					if (event.reply) event.reply->finish({});
				}
				catch (const foreign_callback_exception &failure)
				{
					if (event.reply) event.reply->finish({});
					report_uncaught(event.reply ? "uncaught synchronous C callback exception" :
						"uncaught deferred C callback exception", failure.error);
				}
				catch (...)
				{
					if (event.reply) event.reply->finish({});
					throw;
				}
			}
			if (_debugger && _debugger->stopped)
				throw debugger_stopped{};
		}

		void call_foreign(const foreign_signature &signature, std::size_t base)
		{
			std::vector<foreign_value> arguments;
			arguments.reserve(signature.parameters.size());
			std::map<array_ref, std::vector<std::byte>> buffers;
			for (std::size_t i = base; i < _active->stack.size(); ++i)
			{
				const auto &input = _active->stack[i];
				const auto &type = signature.parameters[i - base];
				if (type.byte_buffer)
				{
					const auto array = std::get<array_ref>(input);
					const auto [buffer, inserted] = buffers.try_emplace(array);
					if (inserted)
					{
						buffer->second.reserve(array->elements.size());
						for (const auto &element : array->elements)
							buffer->second.push_back(static_cast<std::byte>(std::get<wide_integer>(element).bits));
					}
					arguments.push_back({.bytes = buffer->second});
				}
				else if (type.callback)
				{
					const auto closure = std::get<closure_ref>(input);
					arguments.push_back({.callback = [this, closure, callback = type.callback](std::span<const foreign_value> args) {
						return call_foreign_callback(closure, *callback, args);
					}});
				}
				else
					arguments.push_back(encode_foreign_value(input, type));
			}
			foreign_value returned;
			std::optional<value> callback_error;
			try { returned = _foreign.call(signature, arguments, [this] { complete_foreign_callbacks(); }); }
			catch (const foreign_callback_exception &failure) { callback_error = failure.error; }
			for (const auto &[array, bytes] : buffers)
				for (std::size_t i = 0; i < bytes.size(); ++i)
					array->elements[i] = wide_integer{basetype_t::byte_, std::to_integer<std::uint64_t>(bytes[i])};
			_active->stack.resize(base);
			if (callback_error)
			{
				throw_exception(std::move(*callback_error));
				return;
			}
			if (signature.result.struct_index || signature.result.scalar != basetype_t::void_)
			{
				std::vector<value> roots;
				push(decode_foreign_value(returned, signature.result, roots));
			}
		}

		void push(value input)
		{
			local_operands{_active->stack, 0, max_values}.push(std::move(input));
		}

		value pop()
		{
			return local_operands{_active->stack, _active->frames.back().stack_base, max_values}.pop();
		}

		template<typename T>
		T pop_as()
		{
			return local_operands{_active->stack, _active->frames.back().stack_base, max_values}.pop_as<T>();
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
			case standard_type::string_: return std::string(pop_as<string_value>().text());
			case standard_type::bytes:
			{
				const auto array = pop_as<array_ref>();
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
				const auto array = pop_as<array_ref>();
				if (array->element_type != value_type{basetype_t::string_})
					invalid("standard library expected string[]");
				std::vector<std::string> strings;
				strings.reserve(array->elements.size());
				for (const auto &element : array->elements)
					strings.emplace_back(std::get<string_value>(element).text());
				return strings;
			}
			default: invalid("unexpected standard library argument");
			}
		}

		void copy_bytes()
		{
			const auto source = pop_as<array_ref>();
			const auto offset = pop_as<std::int32_t>();
			const auto destination = pop_as<array_ref>();
			if (source->element_type != value_type{basetype_t::byte_} ||
				destination->element_type != value_type{basetype_t::byte_})
				invalid("standard library expected byte[]");
			const auto size = destination->elements.size();
			if (offset < 0 || static_cast<std::size_t>(offset) > size ||
				source->elements.size() > size - static_cast<std::size_t>(offset))
			{
				throw_exception(standard_string("invalid byte copy bounds"));
				return;
			}
			if (source == destination)
				return;
			const auto guard = lock_managed();
			for (std::size_t i = 0; i < source->elements.size(); ++i)
				destination->elements[offset + i] = source->elements[i];
		}

		void mask_bytes()
		{
			const auto phase = pop_as<std::int32_t>();
			const auto mask = pop_as<array_ref>();
			const auto data = pop_as<array_ref>();
			if (mask->element_type != value_type{basetype_t::byte_} ||
				data->element_type != value_type{basetype_t::byte_})
				invalid("standard library expected byte[]");
			if (mask->elements.size() != 4 || phase < 0 || phase >= 4)
			{
				throw_exception(standard_string("invalid byte mask"));
				return;
			}
			const auto guard = lock_managed();
			std::array<std::uint64_t, 4> key;
			for (std::size_t i = 0; i < key.size(); ++i)
				key[i] = std::get<wide_integer>(mask->elements[i]).bits;
			for (std::size_t i = 0; i < data->elements.size(); ++i)
				std::get<wide_integer>(data->elements[i]).bits ^= key[(i + phase) % key.size()];
		}

		string_value standard_string(std::string_view text, std::span<const value> roots = {})
		{
			return string_value{allocate_string(text, roots)};
		}

		template<typename T>
		array_ref standard_array_value(const std::vector<T> &items, std::uint32_t type_index,
			std::span<const value> extra_roots = {})
		{
			prepare_allocation(std::max(std::size_t{1}, items.size()), _array_slots, max_values,
				"array allocation limit exceeded", extra_roots);
			const auto array = make_array(type_index, items.size());
			if constexpr (std::is_same_v<T, std::byte>)
			{
				for (std::size_t i = 0; i < items.size(); ++i)
					array->elements[i] = wide_integer{basetype_t::byte_, std::to_integer<unsigned char>(items[i])};
			}
			else
			{
				std::vector<value> roots(extra_roots.begin(), extra_roots.end());
				roots.push_back(array);
				for (std::size_t i = 0; i < items.size(); ++i)
				{
					const auto element = standard_string(items[i], roots);
					write_managed(*array.node(), array->elements[i], element);
				}
			}
			return array;
		}

		template<typename T>
		std::optional<value> standard_result_value(const T &item, std::uint32_t type_index)
		{
			if constexpr (std::is_same_v<T, std::monostate>)
				return std::nullopt;
			else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::int32_t>)
				return item;
			else if constexpr (std::is_same_v<T, std::int64_t>)
				return wide_integer{basetype_t::int64_, std::bit_cast<std::uint64_t>(item)};
			else if constexpr (std::is_same_v<T, double>)
				return floating_value{basetype_t::float64_, item};
			else if constexpr (std::is_same_v<T, std::string>)
				return standard_string(item);
			else if constexpr (std::is_same_v<T, udp_datagram>)
			{
				const value data = standard_array_value(item.data, aggregate_elements(type_index).front());
				const auto address = standard_string(item.address, std::span(&data, 1));
				const std::array<value, 3> fields{data, address, item.port};
				return make_tuple(type_index, fields);
			}
			else if constexpr (std::is_same_v<T, http_response>)
			{
				const auto &layout = aggregate_elements(type_index);
				const value headers = standard_array_value(item.headers, layout[1]);
				const value body = standard_array_value(item.body, layout[2], std::span(&headers, 1));
				const std::array<value, 3> fields{item.status, headers, body};
				return make_tuple(type_index, fields);
			}
			else if constexpr (std::is_same_v<T, process_capture>)
			{
				const auto &layout = aggregate_elements(type_index);
				const value output = standard_array_value(item.output, layout[1]);
				const value error = standard_array_value(item.error, layout[2], std::span(&output, 1));
				const std::array<value, 3> fields{item.status, output, error};
				return make_tuple(type_index, fields);
			}
			else
				return standard_array_value(item, type_index);
		}

		void call_standard(std::uint32_t id, std::uint32_t type_index)
		{
			const auto function = static_cast<standard_function>(id);
			if (function == standard_function::gc_compaction_slices)
			{
				push(wide_integer{basetype_t::int64_, _heap.statistics().compaction_slices});
				return;
			}
			if (function == standard_function::gc_stats)
			{
				const auto stats = _heap.statistics();
				const std::array<std::uint64_t, standard_gc_statistic_fields> counters{
					stats.minor_collections, stats.full_collections, stats.young_nodes, stats.old_nodes,
					stats.reclaimed_nodes, stats.relocated_nodes, stats.relocated_bytes, stats.mark_slices,
					stats.last_pause_nanoseconds, stats.max_pause_nanoseconds};
				std::array<value, standard_gc_statistic_fields> fields;
				std::ranges::transform(counters, fields.begin(), [](auto count) {
					return wide_integer{basetype_t::int64_,
						std::min(count, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))};
				});
				push(make_tuple(type_index, fields));
				return;
			}
			if (function == standard_function::enter_task_critical || function == standard_function::leave_task_critical)
			{
				auto &depth = active_coroutine()->critical_depth;
				if (function == standard_function::enter_task_critical)
					++depth;
				else if (depth != 0)
					--depth;
				else
					invalid("parallel critical scope is not active");
				return;
			}
			if (function == standard_function::set_task_quantum)
			{
				const auto instructions = pop_as<std::int32_t>();
				if (instructions < 0)
					throw_exception(standard_string("task quantum cannot be negative"));
				else
					_task_quantum = static_cast<std::uint32_t>(instructions);
				return;
			}
			if (function >= standard_function::parallel_channel_create && function <= standard_function::parallel_atomic_add)
			{
				try
				{
					call_shared(function, type_index);
				}
				catch (const std::runtime_error &error)
				{
					throw_exception(standard_string(error.what()));
				}
				return;
			}
			if (function == standard_function::create_signal)
			{
				prepare_allocation(1, _task_slots, max_values, "task allocation limit exceeded");
				auto *task = keep(std::make_unique<task_storage>(type_index, _task_slots));
				task->is_signal = true;
				push(task);
				return;
			}
			if (function == standard_function::notify_signal)
			{
				auto *task = pop_as<task_ref>();
				if (!task->is_signal)
					invalid("expected a scheduler signal");
				if (task->status == task_status::pending)
					finish_task(task, {}, task_status::finished);
				return;
			}
			if (function == standard_function::cancel_task)
			{
				push(cancel_task(pop_as<task_ref>()));
				return;
			}
			if (function == standard_function::shared_vm_instructions)
			{
				push(wide_integer{basetype_t::int64_, std::bit_cast<std::uint64_t>(_shared_instruction_count)});
				return;
			}
			if (function == standard_function::copy_bytes)
			{
				copy_bytes();
				return;
			}
			if (function == standard_function::mask_bytes)
			{
				mask_bytes();
				return;
			}
			if (function == standard_function::run_parallel || function == standard_function::run_shared_vm)
			{
				try
				{
					const auto operation = pop_as<closure_ref>();
					if (function == standard_function::run_parallel)
						submit_parallel_task(type_index, operation);
					else
						submit_shared_vm_task(type_index, operation);
				}
				catch (const std::runtime_error &error)
				{
					throw_exception(standard_string(error.what()));
				}
				return;
			}
			if ((function >= standard_function::ffi_callbacks_available && function <= standard_function::ffi_release_callback) ||
				function == standard_function::ffi_retain_synchronous)
			{
				try
				{
					if (function == standard_function::ffi_callbacks_available) push(_foreign.callbacks_available());
					else if (function == standard_function::ffi_retain_callback)
					{
						const auto deferred = pop_as<bool>();
						push(c_pointer{retain_foreign_callback(pop(), deferred)});
					}
					else if (function == standard_function::ffi_retain_synchronous)
					{
						const auto timeout = pop_as<std::int32_t>();
						if (timeout <= 0) throw std::runtime_error("synchronous C callback timeout must be positive");
						push(c_pointer{retain_foreign_callback(pop(), false, timeout)});
					}
					else
					{
						const auto input = pop();
						const auto *pointer = std::get_if<c_pointer>(&input);
						push(pointer && release_foreign_callback(pointer->address));
					}
				}
				catch (const std::runtime_error &error) { throw_exception(standard_string(error.what())); }
				return;
			}
			const auto signature = standard_functions[id].arguments();
			std::array<standard_value, max_standard_arguments> arguments;
			for (auto i = signature.size(); i != 0; --i)
				arguments[i - 1] = pop_standard(signature[i - 1]);
			standard_value result;
			try
			{
				const auto args = std::span(arguments).first(signature.size());
				if (standard_functions[id].asynchronous)
				{
					if (function == standard_function::http_request ||
						(function >= standard_function::tls_connect && function <= standard_function::tls_write))
						submit_http_task(function, type_index, args);
					else if (function >= standard_function::process_write && function <= standard_function::process_wait)
						submit_process_task(function, type_index, args);
					else if (function >= standard_function::fs_read_async && function <= standard_function::fs_stamp_async)
					{
						std::vector<standard_value> copied(std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
						submit_file_task(type_index, [this, function, copied = std::move(copied)]() mutable {
							return _standard_library.invoke(function, copied);
						});
					}
					else
						submit_socket_task(function, type_index, args);
					return;
				}
				if (function == standard_function::tcp_send || function == standard_function::tcp_shutdown_write)
					check_socket_write(std::get<std::int32_t>(arguments[0]));
				if (function == standard_function::tls_close)
					_http.close_tls(std::get<std::int32_t>(arguments[0]));
				else if (function == standard_function::reload_module)
					result = reload_module(std::get<std::string>(arguments[0]));
				else if (_file_io && ((function >= standard_function::file_open_read && function <= standard_function::file_close) ||
					function == standard_function::fs_read || function == standard_function::fs_write))
					result = _file_io->invoke([this, function, args] { return _standard_library.invoke(function, args); });
				else
					result = _standard_library.invoke(function, args);
			}
			catch (const std::runtime_error &error)
			{
				throw_exception(standard_string(error.what()));
				return;
			}
			if (auto payload = std::visit([&](const auto &item) { return standard_result_value(item, type_index); }, result))
				push(std::move(*payload));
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
			push(string_value{allocate_string(text)});
		}

		void concatenate()
		{
			const auto right = pop_as<string_value>();
			const auto left = pop_as<string_value>();
			const auto left_size = left.text().size();
			const auto right_size = right.text().size();
			if (left_size == 0 || right_size == 0)
			{
				push(left_size == 0 ? right : left);
				return;
			}
			const std::array<value, 2> operands{left, right};
			const auto bytes = left_size + right_size;
			prepare_allocation(bytes, _string_bytes, module::max_file_size, "string allocation limit exceeded", operands);
			push(string_value{_heap.make_movable_with_tail<string_storage>(_string_bytes, bytes, bytes, left.text(), right.text())});
		}


		const module &_module;
		std::shared_ptr<const module> _replacement;
		std::map<const module *, field_revision> _field_revisions;
		std::vector<std::vector<value>> _retired_field_defaults;
		std::filesystem::path _module_directory;
		std::ostream &_output;
		std::ostream *_trace;
		debug_session *_debugger;
		std::shared_ptr<const module> _debug_image;
		std::vector<std::string_view> _function_names;
		std::uint64_t _next_trace_id = 1;
		foreign_runtime _foreign;
		standard_library _standard_library;
		std::vector<function> _functions;
		std::unique_ptr<jit_engine> _jit;
		std::vector<std::optional<jit_entry>> _jit_cache;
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
		std::uint32_t _task_quantum = 0;
		mutable std::shared_mutex _managed_access;
		gc_heap _heap;
		std::size_t _allocation_debt = 0;
		std::size_t _collection_threshold = 1024;
		std::vector<value_type> _global_types;
		std::vector<value> _globals;
		std::vector<task_ref> _foreign_callback_callers;
		std::map<void *, retained_foreign_callback> _retained_foreign_callbacks;
		std::uint64_t _next_foreign_callback = 1;
		std::size_t _queued_foreign_callbacks = 0;
		task_ref _root = nullptr;
		task_ref _active = nullptr;
		std::set<task_ref> _pending_tasks;
		std::set<task_ref> _failed_tasks;
		std::deque<task_ref> _ready_tasks;
		std::multimap<std::chrono::steady_clock::time_point, task_ref> _timers;
		std::unique_ptr<async_file_io> _file_io;
		std::map<std::uint64_t, task_ref> _file_tasks;
		std::deque<std::pair<task_ref, socket_operation>> _socket_tasks;
		std::deque<std::pair<task_ref, process_operation>> _process_tasks;
		http_client _http;
		std::map<std::uint64_t, task_ref> _http_tasks;
		std::stop_token _worker_stop;
		std::shared_ptr<parallel_worker_budget> _worker_budget;
		bool _worker_interrupted = false;
		std::map<std::uint64_t, task_ref> _parallel_tasks;
		std::unique_ptr<parallel_workers> _workers;
		struct pending_instruction_slice
		{
			task_ref task;
			std::shared_ptr<instruction_slice> slice;
		};
		std::int64_t _shared_instruction_count = 0;
		bool _instruction_workers_unavailable = false;
		std::map<std::uint64_t, pending_instruction_slice> _instruction_slices;
		std::unique_ptr<parallel_workers> _instruction_workers;
		struct shared_operation
		{
			parallel_channel_ref channel;
			task_ref task;
		};
		std::shared_ptr<parallel_mailbox> _mailbox;
		std::map<std::uint64_t, shared_operation> _shared_tasks;
		std::uint64_t _next_shared_task = 0;
	};
}

std::int32_t x::execute_with_jit(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
	std::unique_ptr<jit_engine> compiler, bool require_native_entry)
{
	return interpreter(mod, output, module_directory).run(std::move(compiler), require_native_entry);
}

std::int32_t x::execute_embedded(const module &mod, std::ostream &output, const std::filesystem::path &module_directory,
	std::span<const embedded_native_entry> entries)
{
	return interpreter(mod, output, module_directory).run({}, false, entries);
}

std::int32_t x::trace_execution(const module &mod, std::ostream &output, std::ostream &trace,
	const std::filesystem::path &module_directory)
{
	return interpreter(mod, output, module_directory, &trace).run();
}

std::int32_t x::debug_execution(const module &mod, std::ostream &output, const debug_hook &debugger,
	const std::filesystem::path &module_directory)
{
	try
	{
		debug_session session{debugger};
		return interpreter(mod, output, module_directory, nullptr, {}, {}, &session).run();
	}
	catch (const debugger_stopped &)
	{
		return 0;
	}
}
