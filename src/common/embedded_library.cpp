#include "embedded_library.h"

#include <stdexcept>
#include <string_view>

namespace
{
	constexpr std::string_view section_name = "embedded_libraries";
	constexpr std::string_view directory = ".xlang-embedded/";
	constexpr std::string_view suffix = ".xmod";

	bool valid_name(std::string_view name)
	{
		if (!name.starts_with(directory) || !name.ends_with(suffix))
			return false;
		name.remove_prefix(directory.size());
		name.remove_suffix(suffix.size());
		return name.size() == 64 && name.find_first_not_of("0123456789abcdef") == name.npos;
	}
}

x::embedded_libraries x::read_embedded_libraries(const module &source)
{
	embedded_libraries result;
	bool found = false;
	for (const auto &section : source._custom.entries)
	{
		if (section.name != section_name)
			continue;
		if (found)
			throw std::runtime_error("duplicate embedded library section");
		found = true;
		int offset = 0;
		while (static_cast<std::size_t>(offset) < section.data.size())
		{
			std::string name;
			std::uint32_t size;
			offset += module::read_str(section.data, offset, name);
			offset += module::read_u32(section.data, offset, size);
			if (!valid_name(name) || size == 0 || size > section.data.size() - offset || result.contains(name))
				throw std::runtime_error("invalid embedded library record");
			result.emplace(std::move(name), std::vector(section.data.begin() + offset, section.data.begin() + offset + size));
			offset += static_cast<int>(size);
		}
	}
	return result;
}

void x::write_embedded_libraries(module &target, const embedded_libraries &libraries)
{
	if (libraries.empty())
		return;
	module::custom_section::entry section{std::string(section_name), {}};
	for (const auto &[name, bytes] : libraries)
	{
		if (!valid_name(name) || bytes.empty() || bytes.size() > module::max_file_size)
			throw std::runtime_error("invalid embedded library record");
		module::write_str(section.data, name);
		module::write_u32(section.data, static_cast<std::uint32_t>(bytes.size()));
		section.data.insert(section.data.end(), bytes.begin(), bytes.end());
	}
	target._custom.entries.push_back(std::move(section));
}
