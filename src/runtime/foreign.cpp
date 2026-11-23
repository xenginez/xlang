#include "foreign.h"

#include <stdexcept>
#include <utility>

#ifdef XLANG_ENABLE_FFI
#include <bit>
#include <map>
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
		case basetype_t::string_: return &ffi_type_pointer;
		default: throw std::runtime_error("unsupported native ABI type");
		}
	}

	using abi_slot = std::variant<std::int8_t, std::uint8_t, std::int16_t, std::uint16_t,
		std::int32_t, std::uint32_t, std::int64_t, std::uint64_t, float, double, const char *>;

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
		default: throw std::runtime_error("unsupported native argument type");
		}
	}

	struct abi_result
	{
		ffi_arg word = 0;
		std::uint64_t wide = 0;
		float single = 0;
		double real = 0;
		const char *text = nullptr;

		void *address(basetype_t type, std::size_t size)
		{
			switch (type)
			{
			case basetype_t::void_: return nullptr;
			case basetype_t::float32_: return &single;
			case basetype_t::float64_: return &real;
			case basetype_t::string_: return &text;
			// libffi widens narrow integral results to a machine word.
			default: return size <= sizeof(word) ? static_cast<void *>(&word) : &wide;
			}
		}

		foreign_value value(basetype_t type, std::size_t size) const
		{
			if (type == basetype_t::void_)
				return {};
			if (type == basetype_t::float32_ || type == basetype_t::float64_)
				return {.number = type == basetype_t::float32_ ? static_cast<double>(single) : real};
			if (type == basetype_t::string_)
			{
				if (!text)
					throw std::runtime_error("native function returned a null C string");
				std::size_t length = 0;
				while (length < module::max_file_size && text[length] != '\0')
					++length;
				if (length == module::max_file_size)
					throw std::runtime_error("native string allocation limit exceeded");
				return {.text = std::string(text, length)};
			}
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
	for (std::size_t i = 0; i < arguments.size(); ++i)
	{
		types.push_back(abi_type(signature.parameters[i]));
		slots.push_back(abi_argument(signature.parameters[i], arguments[i]));
	}
	std::vector<void *> locations;
	for (auto &slot : slots)
		locations.push_back(std::visit([](auto &entry) -> void * { return &entry; }, slot));
	ffi_cif cif;
	auto *result_type = abi_type(signature.result);
	if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, static_cast<unsigned>(types.size()), result_type, types.data()) != FFI_OK)
		throw std::runtime_error("could not prepare native call");
	abi_result result;
	ffi_call(&cif, function, result.address(signature.result, result_type->size), locations.data());
	return result.value(signature.result, result_type->size);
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
