#include "common/module.h"

#include <iostream>
#include <limits>

namespace
{
	bool valid_roundtrip()
	{
		using x::module;
		x::module input;
		input._version = 1;
		input._string.strings = {"int32", "bool"};
		using types = module::type_section;
		input._type.entries = {
			{types::type_t::base_, types::base_type{0}},
			{types::type_t::base_, types::base_type{1}},
			{types::type_t::function_, types::function_type{{0, 1}, {1}}}
		};
		input._function.entries = {{2, 0}};
		input._code.entries = {{std::vector<std::byte>(32 * 1024, std::byte{0xab})}};

		const auto bytes = module::save_to_memory(input);
		if (bytes.size() >= input._code.entries[0].code.size() / 10)
			return false;
		const auto result = module::load_from_memory(bytes);
		if (!result || result->_version != 1 || result->_type.entries.size() != 3
			|| result->_function.entries.size() != 1 || result->_code.entries.size() != 1)
			return false;
		const auto *signature = std::get_if<types::function_type>(&result->_type.entries[2].info);
		return signature && signature->params == std::vector<std::uint32_t>{0, 1}
			&& signature->results == std::vector<std::uint32_t>{1}
			&& result->_function.entries[0].type_index == 2
			&& result->_string.strings == input._string.strings
			&& result->_code.entries[0].code == input._code.entries[0].code;
	}

	bool rejects_invalid_sections()
	{
		using x::module;
		std::vector<std::byte> input;
		module::write_i32(input, x::magic);
		module::write_i32(input, 1);
		if (module::load_from_memory(input))
			return false;

		module::write_u8(input, static_cast<std::uint8_t>(x::section_t::code_));
		module::write_u32(input, (std::numeric_limits<std::uint32_t>::max)());
		module::write_u8(input, static_cast<std::uint8_t>(x::section_t::end_));
		return module::load_from_memory(input) == nullptr;
	}
}

int main()
{
	if (!valid_roundtrip())
	{
		std::cerr << "module round trip did not preserve data\n";
		return 1;
	}
	if (!rejects_invalid_sections())
	{
		std::cerr << "invalid module was accepted\n";
		return 1;
	}
	return 0;
}
