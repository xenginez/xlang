#include "module.h"

#include <bit>
#include <array>
#include <stdexcept>

#define ZLIB_CONST
#include <zlib.h>

namespace
{
	class invalid_module : public std::runtime_error
	{
	public:
		invalid_module() : std::runtime_error("invalid or truncated xlang module") {}
	};

	void require_bytes(const std::vector<std::byte> &bytes, int offset, std::size_t count)
	{
		if (offset < 0 || static_cast<std::size_t>(offset) > bytes.size()
			|| count > bytes.size() - static_cast<std::size_t>(offset))
			throw invalid_module{};
	}

	template <typename T>
	void resize_entries(std::vector<T> &entries, std::uint32_t count,
		const std::vector<std::byte> &bytes, int offset, std::size_t minimum_entry_size)
	{
		require_bytes(bytes, offset, 0);
		if (count > (bytes.size() - static_cast<std::size_t>(offset)) / minimum_entry_size
			|| count > x::module::max_file_size / sizeof(T))
			throw invalid_module{};
		entries.resize(count);
	}

	template <typename T>
	std::uint32_t entry_count(const std::vector<T> &entries)
	{
		if (entries.size() > x::module::max_file_size / sizeof(T))
			throw std::runtime_error("xlang module section has too many entries");
		return static_cast<std::uint32_t>(entries.size());
	}

	std::vector<std::byte> decompress_module(const std::vector<std::byte> &bytes)
	{
		z_stream stream{};
		if (inflateInit(&stream) != Z_OK)
			throw invalid_module{};

		const auto end_stream = [](z_stream *input) { inflateEnd(input); };
		const std::unique_ptr<z_stream, decltype(end_stream)> cleanup(&stream, end_stream);
		stream.next_in = reinterpret_cast<const Bytef *>(bytes.data());
		stream.avail_in = static_cast<uInt>(bytes.size());

		std::vector<std::byte> result;
		std::array<std::byte, 16 * 1024> buffer;
		int status;
		do
		{
			stream.next_out = reinterpret_cast<Bytef *>(buffer.data());
			stream.avail_out = static_cast<uInt>(buffer.size());
			status = inflate(&stream, Z_NO_FLUSH);
			if (status != Z_OK && status != Z_STREAM_END)
				throw invalid_module{};
			const auto produced = buffer.size() - stream.avail_out;
			if (produced > x::module::max_file_size - result.size())
				throw invalid_module{};
			result.insert(result.end(), buffer.begin(), buffer.begin() + produced);
		} while (status != Z_STREAM_END);
		if (stream.avail_in != 0)
			throw invalid_module{};
		return result;
	}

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
			size += x::module::write_u32(bytes, entry_count(type.values));
			for (const auto &value : type.values)
			{
				size += x::module::write_i32(bytes, value);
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

			size += x::module::write_u32(bytes, entry_count(type.interface_indices));
			for (const auto &index : type.interface_indices)
			{
				size += x::module::write_u32(bytes, index);
			}

			size += x::module::write_u32(bytes, entry_count(type.global_indices));
			for (const auto &index : type.global_indices)
			{
				size += x::module::write_u32(bytes, index);
			}

			size += x::module::write_u32(bytes, entry_count(type.member_indices));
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
			size += x::module::write_u32(bytes, entry_count(type.element_types));
			for (const auto &elem_type : type.element_types)
			{
				size += x::module::write_u32(bytes, elem_type);
			}
			return size;
		}
		int operator()(const x::module::type_section::function_type &type)
		{
			int size = 0;
			size += x::module::write_u32(bytes, entry_count(type.params));
			for (const auto &param : type.params)
			{
				size += x::module::write_u32(bytes, param);
			}
			size += x::module::write_u32(bytes, entry_count(type.results));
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
			size += x::module::write_u32(bytes, entry_count(type.function_indices));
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
		int operator()(const x::module::type_section::task_type &type)
		{
			return x::module::write_u32(bytes, type.result);
		}
		int operator()(const x::module::type_section::generator_type &type)
		{
			return x::module::write_u32(bytes, type.element);
		}
		int operator()(const x::module::type_section::struct_type &type)
		{
			if (type.fields.size() != type.element_types.size())
				throw invalid_module{};
			auto size = x::module::write_u32(bytes, type.name);
			size += x::module::write_u32(bytes, type.owner);
			size += x::module::write_u32(bytes, type.symbol);
			size += x::module::write_u8(bytes, type.is_public);
			size += x::module::write_u32(bytes, entry_count(type.fields));
			for (std::size_t i = 0; i < type.fields.size(); ++i)
			{
				size += x::module::write_u32(bytes, type.fields[i].name);
				size += x::module::write_u32(bytes, type.element_types[i]);
				size += x::module::write_u8(bytes, type.fields[i].is_mutable);
			}
			return size;
		}
		int operator()(std::monostate)
		{
			throw invalid_module{};
		}
	};

	struct type_entry_reader
	{
		int offset;
		const std::vector<std::byte> &bytes;

		type_entry_reader(const std::vector<std::byte> &b, int off)
			: offset(off), bytes(b) {}

		int operator()(x::module::type_section::base_type &type)
		{
			return x::module::read_u32(bytes, offset, type.name);
		}
		int operator()(x::module::type_section::enum_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset + size, type.name);
			std::uint32_t values_count = 0;
			size += x::module::read_u32(bytes, offset + size, values_count);
			resize_entries(type.values, values_count, bytes, offset + size, 4);
			for (auto &value : type.values)
			{
				size += x::module::read_i32(bytes, offset + size, value);
			}
			return size;
		}
		int operator()(x::module::type_section::using_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset + size, type.name);
			size += x::module::read_u32(bytes, offset + size, type.type_index);
			return size;
		}
		int operator()(x::module::type_section::class_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset + size, type.vtable);
			size += x::module::read_u32(bytes, offset + size, type.name);
			size += x::module::read_u32(bytes, offset + size, type.base_index);

			std::uint32_t interface_count = 0;
			size += x::module::read_u32(bytes, offset + size, interface_count);
			resize_entries(type.interface_indices, interface_count, bytes, offset + size, 4);
			for (auto &index : type.interface_indices)
			{
				size += x::module::read_u32(bytes, offset + size, index);
			}

			std::uint32_t global_count = 0;
			size += x::module::read_u32(bytes, offset + size, global_count);
			resize_entries(type.global_indices, global_count, bytes, offset + size, 4);
			for (auto &index : type.global_indices)
			{
				size += x::module::read_u32(bytes, offset + size, index);
			}

			std::uint32_t member_count = 0;
			size += x::module::read_u32(bytes, offset + size, member_count);
			resize_entries(type.member_indices, member_count, bytes, offset + size, 4);
			for (auto &index : type.member_indices)
			{
				size += x::module::read_u32(bytes, offset + size, index);
			}

			return size;
		}
		int operator()(x::module::type_section::array_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset + size, type.type_index);
			size += x::module::read_u32(bytes, offset + size, type.dimensions);
			return size;
		}
		int operator()(x::module::type_section::tuple_type &type)
		{
			int size = 0;
			std::uint32_t element_count = 0;
			size += x::module::read_u32(bytes, offset + size, element_count);
			resize_entries(type.element_types, element_count, bytes, offset + size, 4);
			for (auto &elem_type : type.element_types)
			{
				size += x::module::read_u32(bytes, offset + size, elem_type);
			}
			return size;
		}
		int operator()(x::module::type_section::function_type &type)
		{
			int size = 0;
			std::uint32_t param_count = 0;
			size += x::module::read_u32(bytes, offset + size, param_count);
			resize_entries(type.params, param_count, bytes, offset + size, 4);
			for (auto &param : type.params)
			{
				size += x::module::read_u32(bytes, offset + size, param);
			}
			std::uint32_t result_count = 0;
			size += x::module::read_u32(bytes, offset + size, result_count);
			resize_entries(type.results, result_count, bytes, offset + size, 4);
			for (auto &result : type.results)
			{
				size += x::module::read_u32(bytes, offset + size, result);
			}
			return size;
		}
		int operator()(x::module::type_section::interface_type &type)
		{
			int size = 0;
			size += x::module::read_u32(bytes, offset + size, type.name);
			std::uint32_t function_count = 0;
			size += x::module::read_u32(bytes, offset + size, function_count);
			resize_entries(type.function_indices, function_count, bytes, offset + size, 4);
			for (auto &index : type.function_indices)
			{
				size += x::module::read_u32(bytes, offset + size, index);
			}
			return size;
		}
		int operator()(x::module::type_section::namespace_type &type)
		{
			return x::module::read_u32(bytes, offset, type.name);
		}
		int operator()(x::module::type_section::task_type &type)
		{
			return x::module::read_u32(bytes, offset, type.result);
		}
		int operator()(x::module::type_section::generator_type &type)
		{
			return x::module::read_u32(bytes, offset, type.element);
		}
		int operator()(x::module::type_section::struct_type &type)
		{
			std::uint8_t flags;
			std::uint32_t count;
			auto size = x::module::read_u32(bytes, offset, type.name);
			size += x::module::read_u32(bytes, offset + size, type.owner);
			size += x::module::read_u32(bytes, offset + size, type.symbol);
			size += x::module::read_u8(bytes, offset + size, flags);
			if (flags > 1)
				throw invalid_module{};
			type.is_public = flags != 0;
			size += x::module::read_u32(bytes, offset + size, count);
			constexpr auto field_width = 2 * sizeof(std::uint32_t) + sizeof(std::uint8_t);
			resize_entries(type.fields, count, bytes, offset + size, field_width);
			type.element_types.resize(count);
			for (std::size_t i = 0; i < count; ++i)
			{
				size += x::module::read_u32(bytes, offset + size, type.fields[i].name);
				size += x::module::read_u32(bytes, offset + size, type.element_types[i]);
				size += x::module::read_u8(bytes, offset + size, flags);
				if (flags > 1)
					throw invalid_module{};
				type.fields[i].is_mutable = flags != 0;
			}
			return size;
		}
		int operator()(std::monostate)
		{
			throw invalid_module{};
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
		write_u32(bytes, entry_count(mod._type.entries));
		for (const auto &entry : mod._type.entries)
		{
			write_u8(bytes, static_cast<std::uint8_t>(entry.type));
			std::visit(type_entry_writer(bytes), entry.info);
		}
	}
	if (!mod._import.modules.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::import_);
		write_u32(bytes, entry_count(mod._import.modules));
		for (const auto &module : mod._import.modules)
		{
			write_i32(bytes, module.version);
			write_u32(bytes, module.name);
			write_u32(bytes, entry_count(module.entries));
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
		write_u32(bytes, entry_count(mod._function.entries));
		for (const auto &entry : mod._function.entries)
		{
			write_u32(bytes, entry.type_index);
			write_u32(bytes, entry.code_index);
		}
	}
	if (!mod._vtable.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::vtable_);
		write_u32(bytes, entry_count(mod._vtable.entries));
		for (const auto &entry : mod._vtable.entries)
		{
			write_u32(bytes, entry.type_index);
			write_u32(bytes, entry_count(entry.function_indices));
			for (const auto &func_index : entry.function_indices)
			{
				write_u32(bytes, func_index);
			}
		}
	}
	if (!mod._global.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::global_);
		write_u32(bytes, entry_count(mod._global.entries));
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
		write_u32(bytes, entry_count(mod._member.entries));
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
		write_u32(bytes, entry_count(mod._export.entries));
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
		write_u32(bytes, entry_count(mod._code.entries));
		for (const auto &entry : mod._code.entries)
		{
			write_u32(bytes, entry_count(entry.code));
			bytes.insert(bytes.end(), entry.code.begin(), entry.code.end());
		}
	}
	if (!mod._data.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::data_);
		write_u32(bytes, entry_count(mod._data.entries));
		for (const auto &entry : mod._data.entries)
		{
			write_u32(bytes, entry_count(entry.data));
			bytes.insert(bytes.end(), entry.data.begin(), entry.data.end());
		}
	}
	if (!mod._string.strings.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::string_);
		write_u32(bytes, entry_count(mod._string.strings));
		for (const auto &str : mod._string.strings)
		{
			write_str(bytes, str);
		}
	}
	if (!mod._custom.entries.empty())
	{
		write_u8(bytes, (std::uint8_t)x::section_t::custom_);
		write_u32(bytes, entry_count(mod._custom.entries));
		for (const auto &entry : mod._custom.entries)
		{
			write_str(bytes, entry.name);
			write_u32(bytes, entry_count(entry.data));
			bytes.insert(bytes.end(), entry.data.begin(), entry.data.end());
		}
	}

	write_u8(bytes, (std::uint8_t)x::section_t::end_);

	if (bytes.size() > max_file_size)
		throw std::runtime_error("xlang module is too large");

	std::vector<std::byte> compressed;
	uLongf compressed_size = compressBound(static_cast<uLong>(bytes.size()));
	compressed.resize(compressed_size);

	int result = compress(reinterpret_cast<Bytef *>(compressed.data()), &compressed_size,
						  reinterpret_cast<const Bytef *>(bytes.data()), static_cast<uLong>(bytes.size()));

	if (result == Z_OK && compressed_size < bytes.size())
	{
		compressed.resize(compressed_size);
		bytes = compressed;
	}

	return bytes;
}

std::shared_ptr<x::module> x::module::load_from_memory(const std::vector<std::byte> &bytes, std::size_t *decoded_size)
try
{
	if (bytes.size() < 8 || bytes.size() > max_file_size)
		return nullptr;

	std::int32_t header = 0;
	read_i32(bytes, 0, header);
	const auto inflated = header == x::magic ? std::vector<std::byte>{} : decompress_module(bytes);
	const auto &decompressed = header == x::magic ? bytes : inflated;
	int offset = 0;
	offset += read_i32(decompressed, offset, header);
	if (header != x::magic)
		return nullptr;

	auto mod = std::make_shared<module>();
	offset += read_i32(decompressed, offset, mod->_version);

	if (decompressed.size() > offset)
	{
		std::array<bool, 256> seen{};
		std::uint8_t section_type = 0;
		while (offset < decompressed.size())
		{
			offset += read_u8(decompressed, offset, section_type);
			if (section_type == static_cast<std::uint8_t>(section_t::end_))
			{
				if (offset != decompressed.size())
					return nullptr;
				if (decoded_size)
					*decoded_size = decompressed.size();
				return mod;
			}
			if (seen[section_type])
				return nullptr;
			seen[section_type] = true;

			std::uint32_t section_size = 0;
			offset += read_u32(decompressed, offset, section_size);

			switch (static_cast<section_t>(section_type))
			{
			case section_t::type_:
				resize_entries(mod->_type.entries, section_size, decompressed, offset, 5);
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
					case type_section::type_t::task_:
						entry.info = type_section::task_type{};
						break;
					case type_section::type_t::struct_:
						entry.info = type_section::struct_type{};
						break;
					case type_section::type_t::generator_:
						entry.info = type_section::generator_type{};
						break;
					}
					offset += std::visit(type_entry_reader(decompressed, offset), entry.info);
				}
				break;
			case section_t::import_:
				resize_entries(mod->_import.modules, section_size, decompressed, offset, 12);
				for (auto &module : mod->_import.modules)
				{
					offset += read_i32(decompressed, offset, module.version);
					offset += read_u32(decompressed, offset, module.name);
					std::uint32_t entry_count = 0;
					offset += read_u32(decompressed, offset, entry_count);
					resize_entries(module.entries, entry_count, decompressed, offset, 9);
					for (auto &entry : module.entries)
					{
						std::uint8_t type = 0;
						offset += read_u8(decompressed, offset, type);
						entry.type = static_cast<import_section::import_t>(type);
						offset += read_u32(decompressed, offset, entry.name);
						offset += read_u32(decompressed, offset, entry.index);
					}
				}
				break;
			case section_t::function_:
				resize_entries(mod->_function.entries, section_size, decompressed, offset, 8);
				for (auto &entry : mod->_function.entries)
				{
					offset += read_u32(decompressed, offset, entry.type_index);
					offset += read_u32(decompressed, offset, entry.code_index);
				}
				break;
			case section_t::vtable_:
				resize_entries(mod->_vtable.entries, section_size, decompressed, offset, 8);
				for (auto &entry : mod->_vtable.entries)
				{
					offset += read_u32(decompressed, offset, entry.type_index);
					std::uint32_t func_count = 0;
					offset += read_u32(decompressed, offset, func_count);
					resize_entries(entry.function_indices, func_count, decompressed, offset, 4);
					for (auto &func_index : entry.function_indices)
					{
						offset += read_u32(decompressed, offset, func_index);
					}
				}
				break;
			case section_t::global_:
				resize_entries(mod->_global.entries, section_size, decompressed, offset, 10);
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
				resize_entries(mod->_member.entries, section_size, decompressed, offset, 14);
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
				resize_entries(mod->_export.entries, section_size, decompressed, offset, 6);
				for (auto &entry : mod->_export.entries)
				{
					std::uint8_t type = 0;
					offset += read_u8(decompressed, offset, type);
					entry.type = static_cast<export_section::export_t>(type);
					offset += read_u32(decompressed, offset, entry.index);
					std::uint8_t modifier = 0;
					offset += read_u8(decompressed, offset, modifier);
					entry.modifier = static_cast<access_modifier_t>(modifier);
				}
				break;
			case section_t::code_:
				resize_entries(mod->_code.entries, section_size, decompressed, offset, 4);
				for (auto &entry : mod->_code.entries)
				{
					std::uint32_t code_size = 0;
					offset += read_u32(decompressed, offset, code_size);
					require_bytes(decompressed, offset, code_size);
					entry.code.assign(decompressed.begin() + offset, decompressed.begin() + offset + code_size);
					offset += code_size;
				}
				break;
			case section_t::data_:
				resize_entries(mod->_data.entries, section_size, decompressed, offset, 4);
				for (auto &entry : mod->_data.entries)
				{
					std::uint32_t data_size = 0;
					offset += read_u32(decompressed, offset, data_size);
					require_bytes(decompressed, offset, data_size);
					entry.data.assign(decompressed.begin() + offset, decompressed.begin() + offset + data_size);
					offset += data_size;
				}
				break;
			case section_t::string_:
				resize_entries(mod->_string.strings, section_size, decompressed, offset, 4);
				for (auto &str : mod->_string.strings)
				{
					offset += read_str(decompressed, offset, str);
				}
				break;
			case section_t::custom_:
				resize_entries(mod->_custom.entries, section_size, decompressed, offset, 8);
				for (auto &entry : mod->_custom.entries)
				{
					offset += read_str(decompressed, offset, entry.name);
					std::uint32_t data_size = 0;
					offset += read_u32(decompressed, offset, data_size);
					require_bytes(decompressed, offset, data_size);
					entry.data.assign(decompressed.begin() + offset, decompressed.begin() + offset + data_size);
					offset += data_size;
				}
				break;
			default:
				return nullptr; // Unknown section type
			}
		}
	}

	return nullptr;
}
catch (const invalid_module &)
{
	return nullptr;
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
	require_bytes(bytes, offset, 1);
	value = std::bit_cast<std::int8_t>(bytes[offset]);
	return 1;
}

int x::module::read_u8(const std::vector<std::byte> &bytes, int offset, std::uint8_t &value)
{
	require_bytes(bytes, offset, 1);
	value = std::bit_cast<std::uint8_t>(bytes[offset]);
	return 1;
}

int x::module::read_i16(const std::vector<std::byte> &bytes, int offset, std::int16_t &value)
{
	require_bytes(bytes, offset, 2);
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
	require_bytes(bytes, offset, 2);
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
	require_bytes(bytes, offset, 4);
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
	require_bytes(bytes, offset, 4);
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
	require_bytes(bytes, offset, 8);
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
	require_bytes(bytes, offset, 8);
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
	require_bytes(bytes, offset, 4);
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
	require_bytes(bytes, offset, 8);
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

	require_bytes(bytes, offset, length);
	value.clear();
	value.reserve(length);
	for (std::uint32_t i = 0; i < length; ++i)
	{
		value.push_back(std::bit_cast<char>(bytes[offset + i]));
	}
	return read_bytes + static_cast<int>(length);
}
