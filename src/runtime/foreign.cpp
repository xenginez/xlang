#include "foreign.h"

#include <stdexcept>
#include <utility>

#ifdef XLANG_ENABLE_FFI
#include <algorithm>
#include <bit>
#include <cstring>
#include <exception>
#include <map>
#include <mutex>
#include <thread>
#include <type_traits>
#include <variant>

#include <ffi.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "common/module_file.h"
#include "common/numeric.h"
#include "static_foreign.h"

namespace
{
	using namespace x;

	struct library_deleter
	{
		void operator()(void *handle) const noexcept
		{
#ifdef _WIN32
			FreeLibrary(static_cast<HMODULE>(handle));
#else
			dlclose(handle);
#endif
		}
	};
	using library_handle = std::unique_ptr<void, library_deleter>;

	library_handle open_library(const std::filesystem::path &path)
	{
#ifdef _WIN32
		return library_handle(LoadLibraryExW(path.c_str(), nullptr,
			LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
#else
		return library_handle(dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL));
#endif
	}

	native_function load_symbol(void *library, const char *symbol)
	{
#ifdef _WIN32
		return reinterpret_cast<native_function>(GetProcAddress(static_cast<HMODULE>(library), symbol));
#else
		return reinterpret_cast<native_function>(dlsym(library, symbol));
#endif
	}

	native_function find_static_symbol(const foreign_signature &signature)
	{
		for (const auto &symbol : static_foreign_symbols())
			if (symbol.library == signature.library && symbol.symbol == signature.symbol && symbol.address)
				return symbol.address;
		throw std::runtime_error("static native symbol '" + signature.symbol + "' was not registered for '" + signature.library + "'");
	}

	ffi_type *abi_type(basetype_t type)
	{
		switch (type)
		{
		case basetype_t::void_: return &ffi_type_void;
		case basetype_t::bool_: case basetype_t::byte_: case basetype_t::uint8_: return &ffi_type_uint8;
		case basetype_t::int8_: return &ffi_type_sint8;
		case basetype_t::uint16_: return &ffi_type_uint16;
		case basetype_t::int16_: return &ffi_type_sint16;
		case basetype_t::uint32_: return &ffi_type_uint32;
		case basetype_t::int32_: return &ffi_type_sint32;
		case basetype_t::uint64_: return &ffi_type_uint64;
		case basetype_t::int64_: return &ffi_type_sint64;
		case basetype_t::float32_: return &ffi_type_float;
		case basetype_t::float64_: return &ffi_type_double;
		case basetype_t::string_: case basetype_t::cptr_: return &ffi_type_pointer;
		default: throw std::runtime_error("unsupported native ABI type");
		}
	}

	using abi_slot = std::variant<std::int8_t, std::uint8_t, std::int16_t, std::uint16_t,
		std::int32_t, std::uint32_t, std::int64_t, std::uint64_t, float, double, const char *, void *, std::byte *, std::vector<std::byte>>;

	abi_slot abi_argument(basetype_t type, const foreign_value &input)
	{
		switch (type)
		{
		case basetype_t::bool_: case basetype_t::byte_: case basetype_t::uint8_:
			return static_cast<std::uint8_t>(input.integer);
		case basetype_t::int8_: return std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(input.integer));
		case basetype_t::uint16_: return static_cast<std::uint16_t>(input.integer);
		case basetype_t::int16_: return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(input.integer));
		case basetype_t::uint32_: return static_cast<std::uint32_t>(input.integer);
		case basetype_t::int32_: return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(input.integer));
		case basetype_t::uint64_: return input.integer;
		case basetype_t::int64_: return std::bit_cast<std::int64_t>(input.integer);
		case basetype_t::float32_: return static_cast<float>(input.number);
		case basetype_t::float64_: return input.number;
		case basetype_t::string_: return input.text.c_str();
		case basetype_t::cptr_: return input.pointer;
		default: throw std::runtime_error("unsupported native argument type");
		}
	}

	std::string copy_c_string(const char *text)
	{
		if (!text)
			throw std::runtime_error("native function returned a null C string");
		std::size_t length = 0;
		while (length < module::max_file_size && text[length] != '\0')
			++length;
		if (length == module::max_file_size)
			throw std::runtime_error("native string allocation limit exceeded");
		return std::string(text, length);
	}

	struct abi_result
	{
		ffi_arg word = 0;
		std::uint64_t wide = 0;
		float single = 0;
		double real = 0;
		const char *text = nullptr;
		void *pointer = nullptr;

		void *address(basetype_t type, std::size_t size)
		{
			switch (type)
			{
			case basetype_t::void_: return nullptr;
			case basetype_t::float32_: return &single;
			case basetype_t::float64_: return &real;
			case basetype_t::string_: return &text;
			case basetype_t::cptr_: return &pointer;
			// libffi widens narrow integral results to a machine word.
			default: return size <= sizeof(word) ? static_cast<void *>(&word) : &wide;
			}
		}

		foreign_value value(basetype_t type, std::size_t size) const
		{
			if (type == basetype_t::void_)
				return {};
			if (type == basetype_t::cptr_)
				return {.pointer = pointer};
			if (type == basetype_t::float32_ || type == basetype_t::float64_)
				return {.number = type == basetype_t::float32_ ? static_cast<double>(single) : real};
			if (type == basetype_t::string_)
				return {.text = copy_c_string(text)};
			auto bits = size <= sizeof(word) ? static_cast<std::uint64_t>(word) : wide;
			if (type == basetype_t::bool_)
				return {.integer = (bits & UINT8_MAX) != 0};
			const auto &format = *integer_format_of(type);
			bits &= format.mask();
			if (format.is_signed)
			{
				const auto sign = std::uint64_t{1} << (format.bits - 1);
				bits = (bits ^ sign) - sign;
			}
			return {.integer = bits};
		}
	};

	basetype_t promoted_vararg(basetype_t type)
	{
		if (type == basetype_t::float32_)
			return basetype_t::float64_;
		const auto *integer = integer_format_of(type);
		if (type == basetype_t::bool_ || (integer && integer->bits < 32))
			return basetype_t::int32_;
		return type;
	}

	class abi_layout
	{
	public:
		explicit abi_layout(const foreign_type &type, bool variadic = false)
			: _type(type), _scalar(variadic ? promoted_vararg(type.scalar) : type.scalar)
		{
			if (!type.struct_index)
				return;
			_fields.reserve(type.fields.size());
			_elements.reserve(type.fields.size() + 1);
			for (const auto &field : type.fields)
				_elements.push_back(_fields.emplace_back(field).type());
			_elements.push_back(nullptr);
			_structure.type = FFI_TYPE_STRUCT;
			_structure.elements = _elements.data();
			_offsets.resize(type.fields.size());
			if (ffi_get_struct_offsets(FFI_DEFAULT_ABI, &_structure, _offsets.data()) != FFI_OK)
				throw std::runtime_error("could not determine native struct layout");
		}

		ffi_type *type()
		{
			if (_type.struct_index)
				return &_structure;
			return _type.byte_buffer || _type.callback ? &ffi_type_pointer : abi_type(_scalar);
		}

		abi_slot argument(const foreign_value &value) const
		{
			if (_type.byte_buffer)
				return value.bytes.empty() ? nullptr : value.bytes.data();
			if (!_type.struct_index)
				return abi_argument(_scalar, value);
			std::vector<std::byte> bytes(_structure.size);
			encode_struct(bytes, value);
			return bytes;
		}

		void encode_struct(std::span<std::byte> bytes, const foreign_value &value) const
		{
			for (std::size_t i = 0; i < _offsets.size(); ++i)
			{
				const auto &layout = _fields[i];
				auto target = bytes.subspan(_offsets[i]);
				if (layout._type.struct_index)
				{
					layout.encode_struct(target, value.fields[i]);
					continue;
				}
				const auto argument = abi_argument(layout._type.scalar, value.fields[i]);
				std::visit([&](const auto &field) {
					if constexpr (std::is_arithmetic_v<std::decay_t<decltype(field)>> ||
						std::is_same_v<std::decay_t<decltype(field)>, void *>)
						std::memcpy(target.data(), &field, sizeof(field));
				}, argument);
			}
		}

		foreign_value decode_struct(std::span<const std::byte> bytes) const
		{
			foreign_value result;
			result.fields.reserve(_offsets.size());
			for (std::size_t i = 0; i < _offsets.size(); ++i)
			{
				const auto &layout = _fields[i];
				const auto source = bytes.subspan(_offsets[i]);
				result.fields.push_back(layout.decode_argument(source.data()));
			}
			return result;
		}

		foreign_value decode_argument(const void *source) const
		{
			if (_type.struct_index)
				return decode_struct({static_cast<const std::byte *>(source), _structure.size});
			auto slot = abi_argument(_scalar, {});
			return std::visit([&](auto &field) -> foreign_value {
				using field_type = std::decay_t<decltype(field)>;
				if constexpr (std::is_same_v<field_type, void *>)
				{
					std::memcpy(&field, source, sizeof(field));
					return {.pointer = field};
				}
				else if constexpr (std::is_same_v<field_type, const char *>)
				{
					std::memcpy(&field, source, sizeof(field));
					return {.text = copy_c_string(field)};
				}
				else if constexpr (std::is_arithmetic_v<field_type>)
				{
					std::memcpy(&field, source, sizeof(field));
					if constexpr (std::is_floating_point_v<field_type>)
						return {.number = static_cast<double>(field)};
					else
						return {.integer = static_cast<std::uint64_t>(field)};
				}
				else
					throw std::logic_error("invalid native argument");
			}, slot);
		}

		std::size_t callback_return_size()
		{
			if (_scalar == basetype_t::void_ && !_type.struct_index)
				return 0;
			if (narrow_return())
				return sizeof(ffi_arg);
			return type()->size;
		}

		void encode_callback_return(void *target, const foreign_value &value) const
		{
			if (_type.struct_index)
			{
				std::memset(target, 0, _structure.size);
				encode_struct({static_cast<std::byte *>(target), _structure.size}, value);
			}
			else if (narrow_return())
			{
				const auto widened = static_cast<ffi_arg>(value.integer);
				std::memcpy(target, &widened, sizeof(widened));
			}
			else if (_scalar != basetype_t::void_)
			{
				const auto slot = abi_argument(_scalar, value);
				std::visit([&](const auto &field) {
					if constexpr (std::is_arithmetic_v<std::decay_t<decltype(field)>> ||
						std::is_same_v<std::decay_t<decltype(field)>, void *>)
						std::memcpy(target, &field, sizeof(field));
				}, slot);
			}
		}

	private:
		bool narrow_return() const
		{
			const auto *integer = integer_format_of(_scalar);
			return _scalar == basetype_t::bool_ || (integer && integer->bits < sizeof(ffi_arg) * 8);
		}

		const foreign_type &_type;
		basetype_t _scalar;
		ffi_type _structure{};
		std::vector<abi_layout> _fields;
		std::vector<ffi_type *> _elements;
		std::vector<std::size_t> _offsets;
	};

#if FFI_CLOSURES
	struct callback_call
	{
		const std::thread::id caller = std::this_thread::get_id();
		std::mutex mutex;
		std::exception_ptr failure;

		std::exception_ptr error()
		{
			const std::lock_guard guard(mutex);
			return failure;
		}

		void remember_failure()
		{
			const std::lock_guard guard(mutex);
			if (!failure)
				failure = std::current_exception();
		}
	};

	class callback_trampoline
	{
	public:
		callback_trampoline(const foreign_callback_type &signature, const foreign_value &target, callback_call &call)
			: _function(target.callback), _call(call), _result(signature.result)
		{
			_layouts.reserve(signature.parameters.size());
			for (const auto &parameter : signature.parameters)
				_types.push_back(_layouts.emplace_back(parameter).type());
			if (ffi_prep_cif(&_cif, FFI_DEFAULT_ABI, static_cast<unsigned>(_types.size()), _result.type(), _types.data()) != FFI_OK)
				throw std::runtime_error("could not prepare C callback signature");
			_closure.reset(ffi_closure_alloc(sizeof(ffi_closure), &_code));
			if (!_closure || ffi_prep_closure_loc(static_cast<ffi_closure *>(_closure.get()), &_cif, dispatch, this, _code) != FFI_OK)
				throw std::runtime_error("could not prepare C callback trampoline");
		}

		void *code() const { return _code; }

	private:
		static void dispatch(ffi_cif *, void *result, void **arguments, void *context) noexcept
		{
			auto &callback = *static_cast<callback_trampoline *>(context);
			try
			{
				if (callback._call.caller != std::this_thread::get_id())
					throw std::runtime_error("C callbacks must run on the calling thread");
				if (!callback._call.error())
				{
					std::vector<foreign_value> converted;
					converted.reserve(callback._layouts.size());
					for (std::size_t i = 0; i < callback._layouts.size(); ++i)
						converted.push_back(callback._layouts[i].decode_argument(arguments[i]));
					callback._result.encode_callback_return(result, callback._function(converted));
					return;
				}
			}
			catch (...)
			{
				callback._call.remember_failure();
			}
			if (const auto size = callback._result.callback_return_size())
				std::memset(result, 0, size);
		}

		const std::function<foreign_value(std::span<const foreign_value>)> &_function;
		callback_call &_call;
		abi_layout _result;
		std::vector<abi_layout> _layouts;
		std::vector<ffi_type *> _types;
		ffi_cif _cif{};
		void *_code = nullptr;
		std::unique_ptr<void, decltype(&ffi_closure_free)> _closure{nullptr, ffi_closure_free};
	};
#endif
}

struct x::foreign_runtime::state
{
	std::filesystem::path directory;
	std::map<std::filesystem::path, library_handle> libraries;

	native_function find_dynamic_symbol(const foreign_signature &signature)
	{
		const auto path = std::filesystem::absolute(directory / utf8_path(signature.library)).lexically_normal();
		auto &library = libraries[path];
		if (!library)
			library = open_library(path);
		if (!library)
			throw std::runtime_error("could not load native library '" + signature.library + "'");
		const auto function = load_symbol(library.get(), signature.symbol.c_str());
		if (!function)
			throw std::runtime_error("native symbol '" + signature.symbol + "' was not found in '" + signature.library + "'");
		return function;
	}
};

x::foreign_runtime::foreign_runtime(std::filesystem::path directory)
	: _state(std::make_unique<state>())
{
	_state->directory = std::move(directory);
}

x::foreign_value x::foreign_runtime::call(const foreign_signature &signature, std::span<const foreign_value> arguments)
{
	const auto function = signature.is_static ? find_static_symbol(signature) : _state->find_dynamic_symbol(signature);

	std::vector<ffi_type *> types;
	std::vector<abi_slot> slots;
#if FFI_CLOSURES
	callback_call callbacks;
	std::vector<std::unique_ptr<callback_trampoline>> trampolines;
#endif
	std::vector<abi_layout> layouts;
	layouts.reserve(arguments.size());
	for (std::size_t i = 0; i < arguments.size(); ++i)
	{
		auto &layout = layouts.emplace_back(signature.parameters[i], signature.fixed_arguments && i >= signature.fixed_arguments);
		types.push_back(layout.type());
		const auto &parameter = signature.parameters[i];
		if (parameter.callback)
		{
#if FFI_CLOSURES
			auto target = std::make_unique<callback_trampoline>(*parameter.callback, arguments[i], callbacks);
			slots.push_back(target->code());
			trampolines.push_back(std::move(target));
#else
			throw std::runtime_error("libffi callbacks are unavailable on this platform");
#endif
		}
		else
			slots.push_back(layout.argument(arguments[i]));
	}
	std::vector<void *> locations;
	for (auto &slot : slots)
		locations.push_back(std::visit([](auto &entry) -> void * {
			if constexpr (std::is_same_v<std::decay_t<decltype(entry)>, std::vector<std::byte>>)
				return entry.data();
			else
				return &entry;
		}, slot));
	ffi_cif cif;
	abi_layout result_layout(signature.result);
	auto *result_type = result_layout.type();
	const auto count = static_cast<unsigned>(types.size());
	const auto status = signature.fixed_arguments
		? ffi_prep_cif_var(&cif, FFI_DEFAULT_ABI, signature.fixed_arguments, count, result_type, types.data())
		: ffi_prep_cif(&cif, FFI_DEFAULT_ABI, count, result_type, types.data());
	if (status != FFI_OK)
		throw std::runtime_error("could not prepare native call");
	const auto invoke = [&](void *result) {
		ffi_call(&cif, function, result, locations.data());
#if FFI_CLOSURES
		if (!trampolines.empty())
			if (const auto error = callbacks.error())
				std::rethrow_exception(error);
#endif
	};
	if (signature.result.struct_index)
	{
		std::vector<std::byte> bytes(std::max(result_type->size, sizeof(ffi_arg)));
		invoke(bytes.data());
		return result_layout.decode_struct(bytes);
	}
	abi_result result;
	invoke(result.address(signature.result.scalar, result_type->size));
	return result.value(signature.result.scalar, result_type->size);
}

#else
struct x::foreign_runtime::state {};

x::foreign_runtime::foreign_runtime(std::filesystem::path) {}

x::foreign_value x::foreign_runtime::call(const foreign_signature &, std::span<const foreign_value>)
{
	throw std::runtime_error("native calls require an x runner built with XLANG_ENABLE_FFI");
}
#endif

x::foreign_runtime::~foreign_runtime() = default;
