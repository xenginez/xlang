#include "embedded_library.h"

#include <stdexcept>
#include <set>
#include <string_view>

namespace
{
	constexpr std::string_view section_name = "embedded_libraries";
	constexpr std::string_view paths_section = "embedded_import_paths";
	constexpr std::string_view directory = ".xlang-embedded/";
	constexpr std::string_view suffix = ".xmod";

	bool valid_filename(std::string_view name)
	{
		if (!name.ends_with(suffix))
			return false;
		name.remove_suffix(suffix.size());
		return name.size() == 64 && name.find_first_not_of("0123456789abcdef") == name.npos;
	}

	bool valid_name(std::string_view name)
	{
		return name.starts_with(directory) && valid_filename(name.substr(directory.size()));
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
	std::erase_if(target._custom.entries, [](const auto &section) { return section.name == section_name; });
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

x::embedded_import_paths x::read_embedded_import_paths(const module &source)
{
	embedded_import_paths result;
	bool found = false;
	for (const auto &section : source._custom.entries)
	{
		if (section.name != paths_section)
			continue;
		if (found)
			throw std::runtime_error("duplicate embedded import paths");
		found = true;
		std::set<std::string_view> imports;
		for (const auto &dependency : source._import.modules)
			imports.insert(source._string.strings.at(dependency.name));
		int offset = 0;
		while (static_cast<std::size_t>(offset) < section.data.size())
		{
			std::string name, path;
			offset += module::read_str(section.data, offset, name);
			offset += module::read_str(section.data, offset, path);
			if (!imports.contains(name) || !valid_filename(path) || !result.emplace(std::move(name), std::move(path)).second)
				throw std::runtime_error("invalid embedded import path");
		}
	}
	return result;
}

void x::write_embedded_import_paths(module &target, const embedded_import_paths &paths)
{
	std::erase_if(target._custom.entries, [](const auto &section) { return section.name == paths_section; });
	if (paths.empty())
		return;
	module::custom_section::entry section{std::string(paths_section), {}};
	for (const auto &[name, path] : paths)
	{
		module::write_str(section.data, name);
		module::write_str(section.data, path);
	}
	target._custom.entries.push_back(std::move(section));
}
