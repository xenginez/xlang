#include "module.h"

#include <bit>
#include <array>

#include <zlib.h>

namespace
{
	struct type_entry_writer
	{
		std::vector<std::byte> &bytes;
		type_entry_writer(std::vector<std::byte> &b)
			: bytes(b) {}

		int operator()(const x::module::type_section::base_type &type)
		{
			return x::module::write_u32(bytes, type.name);
		}
		int operator()(const x::module::type_section::enum_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, type.name);
			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.values.size()));
			for (const auto &value : type.values)
			{
				size += x::module::write_u32(bytes, value);
			}
			return size;
		}
		int operator()(const x::module::type_section::using_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, type.name);
			size += x::module::write_u32(bytes, type.type_index);
			return size;
		}
		int operator()(const x::module::type_section::class_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, type.vtable);
			size += x::module::write_u32(bytes, type.name);
			size += x::module::write_u32(bytes, type.base_index);

			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.interface_indices.size()));
			for (const auto &index : type.interface_indices)
			{
				size += x::module::write_u32(bytes, index);
			}

			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.global_indices.size()));
			for (const auto &index : type.global_indices)
			{
				size += x::module::write_u32(bytes, index);
			}

			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.member_indices.size()));
			for (const auto &index : type.member_indices)
			{
				size += x::module::write_u32(bytes, index);
			}

			return size;
		}
		int operator()(const x::module::type_section::array_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, type.type_index);
			size += x::module::write_u32(bytes, type.dimensions);
			return size;
		}
		int operator()(const x::module::type_section::tuple_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.element_types.size()));
			for (const auto &elem_type : type.element_types)
			{
				size += x::module::write_u32(bytes, elem_type);
			}
			return size;
		}
		int operator()(const x::module::type_section::function_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.params.size()));
			for (const auto &param : type.params)
			{
				size += x::module::write_u32(bytes, param);
			}
			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.results.size()));
			for (const auto &result : type.results)
			{
				size += x::module::write_u32(bytes, result);
			}
			return size;
		}
		int operator()(const x::module::type_section::interface_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, type.name);
			size += x::module::write_u32(bytes, static_cast<std::uint32_t>(type.function_indices.size()));
			for (const auto &index : type.function_indices)
			{
				size += x::module::write_u32(bytes, index);
			}
			return size;
		}
		int operator()(const x::module::type_section::namespace_type &type)
		{
			return x::module::write_u32(bytes, type.name);
		}
	}

	struct type_entry_reader
	{
		int offset;
		const std::vector<std::byte> &bytes;

		type_entry_reader(const std::vector<std::byte> &b, int off)
			: bytes(b), offset(off) {}

		int operator()(x::module::type_section::base_type &type)
		{
			return x::module::read_u32(bytes, offset, type.name);
		}
		int operator()(x::module::type_section::enum_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset, type.name);
			std::uint32_t values_count = 0;
			size += x::module::read_u32(bytes, offset, values_count);
			type.values.resize(values_count);
			for (auto &value : type.values)
			{
				size += x::module::read_u32(bytes, offset, value);
			}
			return size;
		}
		int operator()(x::module::type_section::using_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset, type.name);
			size += x::module::read_u32(bytes, offset, type.type_index);
			return size;
		}
		int operator()(x::module::type_section::class_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset, type.vtable);
			size += x::module::read_u32(bytes, offset, type.name);
			size += x::module::read_u32(bytes, offset, type.base_index);

			std::uint32_t interface_count = 0;
			size += x::module::read_u32(bytes, offset, interface_count);
			type.interface_indices.resize(interface_count);
			for (auto &index : type.interface_indices)
			{
				size += x::module::read_u32(bytes, offset, index);
			}

			std::uint32_t global_count = 0;
			size += x::module::read_u32(bytes, offset, global_count);
			type.global_indices.resize(global_count);
			for (auto &index : type.global_indices)
			{
				size += x::module::read_u32(bytes, offset, index);
			}

			std::uint32_t member_count = 0;
			size += x::module::read_u32(bytes, offset, member_count);
			type.member_indices.resize(member_count);
			for (auto &index : type.member_indices)
			{
				size += x::module::read_u32(bytes, offset, index);
			}

			return size;
		}
		int operator()(x::module::type_section::array_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset, type.type_index);
			size += x::module::read_u32(bytes, offset, type.dimensions);
			return size;
		}
		int operator()(x::module::type_section::tuple_type &type)
		{
			int size = 0;
			std::uint32_t element_count = 0;
			size += x::module::read_u32(bytes, offset, element_count);
			type.element_types.resize(element_count);
			for (auto &elem_type : type.element_types)
			{
				size += x::module::read_u32(bytes, offset, elem_type);
			}
			return size;
		}
		int operator()(x::module::type_section::function_type &type)
		{
			int size = 0;
			std::uint32_t param_count = 0;
			size += x::module::read_u32(bytes, offset, param_count);
			type.params.resize(param_count);
			for (auto &param : type.params)
			{
				size += x::module::read_u32(bytes, offset, param);
			}
			std::uint32_t result_count = 0;
			size += x::module::read_u32(bytes, offset, result_count);
			type.results.resize(result_count);
			for (auto &result : type.results)
			{
				size += x::module::read_u32(bytes, offset, result);
			}
			return size;
		}
		int operator()(x::module::type_section::interface_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset, type.name);
			std::uint32_t function_count = 0;
			size += x::module::read_u32(bytes, offset, function_count);
			type.function_indices.resize(function_count);
			for (auto &index : type.function_indices)
			{
				size += x::module::read_u32(bytes, offset, index);
			}
			return size;
		}
		int operator()(x::module::type_section::namespace_type &type)
		{
			return x::module::read_u32(bytes, offset, type.name);
		}
	};
}

std::vector<std::byte> x::module::save_to_memory(const module &mod)
{
	std::vector<std::byte> bytes;

	write_i32(bytes, x::magic);
	write_i32(bytes, mod._version);

	if (!mod._type.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::type_);
		write_u32(bytes, (std::uint32_t)mod._type.entries.size());
		for (const auto &entry : mod._type.entries)
		{
			write_u8(bytes, static_cast<std::uint8_t>(entry.type));
			std::visit(type_entry_writer(bytes), entry.info);
		}
	}
	if (!mod._import.modules.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::import_);
		write_u32(bytes, (std::uint32_t)mod._import.modules.size());
		for (const auto &module : mod._import.modules)
		{
			write_i32(bytes, module.version);
			write_u32(bytes, module.name);
			write_u32(bytes, (std::uint32_t)module.entries.size());
			for (const auto &entry : module.entries)
			{
				write_u8(bytes, static_cast<std::uint8_t>(entry.type));
				write_u32(bytes, entry.name);
				write_u32(bytes, entry.index);
			}
		}
	}
	if (!mod._function.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::function_);
		write_u32(bytes, (std::uint32_t)mod._function.entries.size());
		for (const auto &entry : mod._function.entries)
		{
			write_u32(bytes, entry.type_index);
			write_u32(bytes, entry.code_index);
		}
	}
	if (!mod._vtable.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::table_);
		write_u32(bytes, (std::uint32_t)mod._vtable.entries.size());
		for (const auto &entry : mod._vtable.entries)
		{
			write_u32(bytes, entry.type_index);
			write_u32(bytes, static_cast<std::uint32_t>(entry.function_indices.size()));
			for (const auto &func_index : entry.function_indices)
			{
				write_u32(bytes, func_index);
			}
		}
	}
	if (!mod._global.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::global_);
		write_u32(bytes, (std::uint32_t)mod._global.entries.size());
		for (const auto &entry : mod._global.entries)
		{
			write_u8(bytes, entry.is_thread ? 1 : 0);
			write_u8(bytes, entry.is_mutable ? 1 : 0);
			write_u32(bytes, entry.type_index);
			write_u32(bytes, entry.data_index);
		}
	}
	if (!mod._member.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::member_);
		write_u32(bytes, (std::uint32_t)mod._member.entries.size());
		for (const auto &entry : mod._member.entries)
		{
			write_u8(bytes, entry.is_thread ? 1 : 0);
			write_u8(bytes, entry.is_mutable ? 1 : 0);
			write_u32(bytes, entry.name);
			write_u32(bytes, entry.type_index);
			write_u32(bytes, entry.offset);
		}
	}
	if (!mod._export.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::export_);
		write_u32(bytes, (std::uint32_t)mod._export.entries.size());
		for (const auto &entry : mod._export.entries)
		{
			write_u8(bytes, static_cast<std::uint8_t>(entry.type));
			write_u32(bytes, entry.index);
			write_u8(bytes, static_cast<std::uint8_t>(entry.modifier));
		}
	}
	if (!mod._code.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::code_);
		write_u32(bytes, (std::uint32_t)mod._code.entries.size());
		for (const auto &entry : mod._code.entries)
		{
			write_u32(bytes, static_cast<std::uint32_t>(entry.code.size()));
			bytes.insert(bytes.end(), entry.code.begin(), entry.code.end());
		}
	}
	if (!mod._data.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::data_);
		write_u32(bytes, (std::uint32_t)mod._data.entries.size());
		for (const auto &entry : mod._data.entries)
		{
			write_u32(bytes, static_cast<std::uint32_t>(entry.data.size()));
			bytes.insert(bytes.end(), entry.data.begin(), entry.data.end());
		}
	}
	if (!mod._string.strings.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::string_);
		write_u32(bytes, (std::uint32_t)mod._string.strings.size());
		for (const auto &str : mod._string.strings)
		{
			write_str(bytes, str);
		}
	}
	if (!mod._custom.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::custom_);
		write_u32(bytes, (std::uint32_t)mod._custom.entries.size());
		for (const auto &entry : mod._custom.entries)
		{
			write_str(bytes, entry.name);
			write_u32(bytes, static_cast<std::uint32_t>(entry.data.size()));
			bytes.insert(bytes.end(), entry.data.begin(), entry.data.end());
		}
	}

	write_u8(bytes, (std::uint8_t)x::section_t::end_);

	std::vector<std::byte> compressed;
	uLongf compressed_size = compressBound(bytes.size());
	compressed.resize(compressed_size);

	int result = compress(reinterpret_cast<Bytef *>(compressed.data()), &compressed_size,
						  reinterpret_cast<const Bytef *>(bytes.data()), bytes.size());

	if (result == Z_OK)
	{
		compressed.resize(compressed_size);
		bytes = compressed;
	}

	return bytes;
}

std::shared_ptr<module> x::module::load_from_memory(const std::vector<std::byte> &bytes)
{
	if (bytes.size() < 8)
	{
		return nullptr;
	}

	std::shared_ptr<module> mod = std::make_shared<module>();

	std::vector<std::byte> decompressed;
	uLongf decompressed_size = bytes.size() * 10;

	decompressed.resize(decompressed_size);
	int result = uncompress(reinterpret_cast<Bytef *>(decompressed.data()), &decompressed_size,
							reinterpret_cast<const Bytef *>(bytes.data()), bytes.size());

	if (result == Z_OK)
	{
		decompressed.resize(decompressed_size);
	}
	else
	{
		decompressed = bytes;
	}

	int offset = 0;
	std::int32_t magic = 0;
	offset += read_i32(decompressed, offset, magic);
	if (magic != x::magic)
	{
		return nullptr;
	}

	offset += read_i32(decompressed, offset, mod->_version);

	if (decompressed.size() > offset)
	{
		std::uint8_t section_type = 0;
		while (offset < decompressed.size())
		{
			offset += read_u8(decompressed, offset, section_type);
			std::uint32_t section_size = 0;
			offset += read_u32(decompressed, offset, section_size);

			switch (static_cast<section_t>(section_type))
			{
			case section_t::type_:
				mod->_type.entries.resize(section_size);
				for (auto &entry : mod->_type.entries)
				{
					std::uint8_t type = 0;
					offset += read_u8(decompressed, offset, type);
					entry.type = static_cast<type_section::type_t>(type);
					switch (entry.type)
					{
					case type_section::type_t::base_:
						entry.info = type_section::base_type{};
						break;
					case type_section::type_t::enum_:
						entry.info = type_section::enum_type{};
						break;
					case type_section::type_t::using_:
						entry.info = type_section::using_type{};
						break;
					case type_section::type_t::class_:
						entry.info = type_section::class_type{};
						break;
					case type_section::type_t::array_:
						entry.info = type_section::array_type{};
						break;
					case type_section::type_t::tuple_:
						entry.info = type_section::tuple_type{};
						break;
					case type_section::type_t::function_:
						entry.info = type_section::function_type{};
						break;
					case type_section::type_t::interface_:
						entry.info = type_section::interface_type{};
						break;
					case type_section::type_t::namespace_:
						entry.info = type_section::namespace_type{};
						break;
					}
					offset += std::visit(type_entry_reader(decompressed, offset), entry.info);
				}
				break;
			case section_t::import_:
				mod->_import.modules.resize(section_size);
				for (auto &module : mod->_import.modules)
				{
					offset += read_i32(decompressed, offset, module.version);
					offset += read_u32(decompressed, offset, module.name);
					std::uint32_t entry_count = 0;
					offset += read_u32(decompressed, offset, entry_count);
					module.entries.resize(entry_count);
					for (auto &entry : module.entries)
					{
						std::uint8_t type = 0;
						offset += read_u8(decompressed, offset, type);
						entry.type = static_cast<import_section::entry::type_t>(type);
						offset += read_u32(decompressed, offset, entry.name);
						offset += read_u32(decompressed, offset, entry.index);
					}
				}
				break;
			case section_t::function_:
				mod->_function.entries.resize(section_size);
				for (auto &entry : mod->_function.entries)
				{
					offset += read_u32(decompressed, offset, entry.type_index);
					offset += read_u32(decompressed, offset, entry.code_index);
				}
				break;
			case section_t::table_:
				mod->_vtable.entries.resize(section_size);
				for (auto &entry : mod->_vtable.entries)
				{
					offset += read_u32(decompressed, offset, entry.type_index);
					std::uint32_t func_count = 0;
					offset += read_u32(decompressed, offset, func_count);
					entry.function_indices.resize(func_count);
					for (auto &func_index : entry.function_indices)
					{
						offset += read_u32(decompressed, offset, func_index);
					}
				}
				break;
			case section_t::global_:
				mod->_global.entries.resize(section_size);
				for (auto &entry : mod->_global.entries)
				{
					std::uint8_t is_thread = 0;
					std::uint8_t is_mutable = 0;
					offset += read_u8(decompressed, offset, is_thread);
					entry.is_thread = (is_thread != 0);
					offset += read_u8(decompressed, offset, is_mutable);
					entry.is_mutable = (is_mutable != 0);
					offset += read_u32(decompressed, offset, entry.type_index);
					offset += read_u32(decompressed, offset, entry.data_index);
				}
				break;
			case section_t::member_:
				mod->_member.entries.resize(section_size);
				for (auto &entry : mod->_member.entries)
				{
					std::uint8_t is_thread = 0;
					std::uint8_t is_mutable = 0;
					offset += read_u8(decompressed, offset, is_thread);
					entry.is_thread = (is_thread != 0);
					offset += read_u8(decompressed, offset, is_mutable);
					entry.is_mutable = (is_mutable != 0);
					offset += read_u32(decompressed, offset, entry.name);
					offset += read_u32(decompressed, offset, entry.type_index);
					offset += read_u32(decompressed, offset, entry.offset);
				}
				break;
			case section_t::export_:
				mod->_export.entries.resize(section_size);
				for (auto &entry : mod->_export.entries)
				{
					std::uint8_t type = 0;
					offset += read_u8(decompressed, offset, type);
					entry.type = static_cast<export_section::entry::type_t>(type);
					offset += read_u32(decompressed, offset, entry.index);
					std::uint8_t modifier = 0;
					offset += read_u8(decompressed, offset, modifier);
					entry.modifier = static_cast<export_section::entry::modifier_t>(modifier);
				}
				break;
			case section_t::code_:
				mod->_code.entries.resize(section_size);
				for (auto &entry : mod->_code.entries)
				{
					std::uint32_t code_size = 0;
					offset += read_u32(decompressed, offset, code_size);
					entry.code.assign(decompressed.begin() + offset, decompressed.begin() + offset + code_size);
					offset += code_size;
				}
				break;
			case section_t::data_:
				mod->_data.entries.resize(section_size);
				for (auto &entry : mod->_data.entries)
				{
					std::uint32_t data_size = 0;
					offset += read_u32(decompressed, offset, data_size);
					entry.data.assign(decompressed.begin() + offset, decompressed.begin() + offset + data_size);
					offset += data_size;
				}
				break;
			case section_t::string_:
				mod->_string.strings.resize(section_size);
				for (auto &str : mod->_string.strings)
				{
					offset += read_str(decompressed, offset, str);
				}
				break;
			case section_t::custom_:
				mod->_custom.entries.resize(section_size);
				for (auto &entry : mod->_custom.entries)
				{
					offset += read_str(decompressed, offset, entry.name);
					std::uint32_t data_size = 0;
					offset += read_u32(decompressed, offset, data_size);
					entry.data.assign(decompressed.begin() + offset, decompressed.begin() + offset + data_size);
					offset += data_size;
				}
				break;
			case section_t::end_:
				return mod;
			default:
				return nullptr; // Unknown section type
			}
		}
	}

	return mod;
}

int x::module::write_i8(std::vector<std::byte> &bytes, std::int8_t value)
{
	bytes.push_back(std::bit_cast<std::byte>(value));
	return 1;
}

int x::module::write_u8(std::vector<std::byte> &bytes, std::uint8_t value)
{
	bytes.push_back(std::bit_cast<std::byte>(value));
	return 1;
}

int x::module::write_i16(std::vector<std::byte> &bytes, std::int16_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 2>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 2;
}

int x::module::write_u16(std::vector<std::byte> &bytes, std::uint16_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 2>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 2;
}

int x::module::write_i32(std::vector<std::byte> &bytes, std::int32_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 4>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 4;
}

int x::module::write_u32(std::vector<std::byte> &bytes, std::uint32_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 4>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 4;
}

int x::module::write_i64(std::vector<std::byte> &bytes, std::int64_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 8>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 8;
}

int x::module::write_u64(std::vector<std::byte> &bytes, std::uint64_t value)
{
	auto data = std::bit_cast<std::array<std::byte, 8>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 8;
}

int x::module::write_f32(std::vector<std::byte> &bytes, float value)
{
	auto data = std::bit_cast<std::array<std::byte, 4>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 4;
}

int x::module::write_f64(std::vector<std::byte> &bytes, double value)
{
	auto data = std::bit_cast<std::array<std::byte, 8>>(value);

	if constexpr (std::endian::native == std::endian::little)
		bytes.insert(bytes.end(), data.begin(), data.end());
	else
		bytes.insert(bytes.end(), data.rbegin(), data.rend());

	return 8;
}

int x::module::write_str(std::vector<std::byte> &bytes, const std::string &value)
{
	write_u32(bytes, static_cast<std::uint32_t>(value.size()));
	for (char ch : value)
	{
		bytes.push_back(std::bit_cast<std::byte>(ch));
	}
	return 4 + static_cast<int>(value.size());
}

int x::module::read_i8(const std::vector<std::byte> &bytes, int offset, std::int8_t &value)
{
	value = std::bit_cast<std::int8_t>(bytes[offset]);
	return 1;
}

int x::module::read_u8(const std::vector<std::byte> &bytes, int offset, std::uint8_t &value)
{
	value = std::bit_cast<std::uint8_t>(bytes[offset]);
	return 1;
}

int x::module::read_i16(const std::vector<std::byte> &bytes, int offset, std::int16_t &value)
{
	std::array<std::byte, 2> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
	}
	else
	{
		data[1] = bytes[offset];
		data[0] = bytes[offset + 1];
	}
	value = std::bit_cast<std::int16_t>(data);
	return 2;
}

int x::module::read_u16(const std::vector<std::byte> &bytes, int offset, std::uint16_t &value)
{
	std::array<std::byte, 2> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
	}
	else
	{
		data[1] = bytes[offset];
		data[0] = bytes[offset + 1];
	}
	value = std::bit_cast<std::uint16_t>(data);
	return 2;
}

int x::module::read_i32(const std::vector<std::byte> &bytes, int offset, std::int32_t &value)
{
	std::array<std::byte, 4> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
	}
	else
	{
		data[3] = bytes[offset];
		data[2] = bytes[offset + 1];
		data[1] = bytes[offset + 2];
		data[0] = bytes[offset + 3];
	}
	value = std::bit_cast<std::int32_t>(data);
	return 4;
}

int x::module::read_u32(const std::vector<std::byte> &bytes, int offset, std::uint32_t &value)
{
	std::array<std::byte, 4> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
	}
	else
	{
		data[3] = bytes[offset];
		data[2] = bytes[offset + 1];
		data[1] = bytes[offset + 2];
		data[0] = bytes[offset + 3];
	}
	value = std::bit_cast<std::uint32_t>(data);
	return 4;
}

int x::module::read_i64(const std::vector<std::byte> &bytes, int offset, std::int64_t &value)
{
	std::array<std::byte, 8> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
		data[4] = bytes[offset + 4];
		data[5] = bytes[offset + 5];
		data[6] = bytes[offset + 6];
		data[7] = bytes[offset + 7];
	}
	else
	{
		data[7] = bytes[offset];
		data[6] = bytes[offset + 1];
		data[5] = bytes[offset + 2];
		data[4] = bytes[offset + 3];
		data[3] = bytes[offset + 4];
		data[2] = bytes[offset + 5];
		data[1] = bytes[offset + 6];
		data[0] = bytes[offset + 7];
	}
	value = std::bit_cast<std::int64_t>(data);
	return 8;
}

int x::module::read_u64(const std::vector<std::byte> &bytes, int offset, std::uint64_t &value)
{
	std::array<std::byte, 8> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
		data[4] = bytes[offset + 4];
		data[5] = bytes[offset + 5];
		data[6] = bytes[offset + 6];
		data[7] = bytes[offset + 7];
	}
	else
	{
		data[7] = bytes[offset];
		data[6] = bytes[offset + 1];
		data[5] = bytes[offset + 2];
		data[4] = bytes[offset + 3];
		data[3] = bytes[offset + 4];
		data[2] = bytes[offset + 5];
		data[1] = bytes[offset + 6];
		data[0] = bytes[offset + 7];
	}
	value = std::bit_cast<std::uint64_t>(data);
	return 8;
}

int x::module::read_f32(const std::vector<std::byte> &bytes, int offset, float &value)
{
	std::array<std::byte, 4> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
	}
	else
	{
		data[3] = bytes[offset];
		data[2] = bytes[offset + 1];
		data[1] = bytes[offset + 2];
		data[0] = bytes[offset + 3];
	}
	value = std::bit_cast<float>(data);
	return 4;
}

int x::module::read_f64(const std::vector<std::byte> &bytes, int offset, double &value)
{
	std::array<std::byte, 8> data;
	if constexpr (std::endian::native == std::endian::little)
	{
		data[0] = bytes[offset];
		data[1] = bytes[offset + 1];
		data[2] = bytes[offset + 2];
		data[3] = bytes[offset + 3];
		data[4] = bytes[offset + 4];
		data[5] = bytes[offset + 5];
		data[6] = bytes[offset + 6];
		data[7] = bytes[offset + 7];
	}
	else
	{
		data[7] = bytes[offset];
		data[6] = bytes[offset + 1];
		data[5] = bytes[offset + 2];
		data[4] = bytes[offset + 3];
		data[3] = bytes[offset + 4];
		data[2] = bytes[offset + 5];
		data[1] = bytes[offset + 6];
		data[0] = bytes[offset + 7];
	}
	value = std::bit_cast<double>(data);
	return 8;
}

int x::module::read_str(const std::vector<std::byte> &bytes, int offset, std::string &value)
{
	std::uint32_t length = 0;
	int read_bytes = read_u32(bytes, offset, length);
	offset += read_bytes;

	value.clear();
	value.reserve(length);
	for (std::uint32_t i = 0; i < length; ++i)
	{
		value.push_back(std::bit_cast<char>(bytes[offset + i]));
	}
	return read_bytes + static_cast<int>(length);
}
