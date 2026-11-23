#include "module_interface.h"

#include <set>
#include <stdexcept>
#include <tuple>

#include "bytecode.h"
#include "module_file.h"
#include "numeric.h"

namespace
{
	using namespace x;

	const module::custom_section::entry *find_record(const module &mod, std::string_view name)
	{
		const module::custom_section::entry *found = nullptr;
		for (const auto &entry : mod._custom.entries)
			if (entry.name == name)
			{
				if (found)
					throw std::runtime_error("duplicate module record '" + entry.name + "'");
				found = &entry;
			}
		return found;
	}

	basetype_t signature_type(const module &mod, std::uint32_t index)
	{
		const auto *base = std::get_if<module::type_section::base_type>(&mod._type.entries.at(index).info);
		if (base)
		{
			const auto &name = mod._string.strings.at(base->name);
			for (const auto &format : integer_formats)
				if (name == format.name)
					return format.type;
			for (const auto &format : floating_formats)
				if (name == format.name)
					return format.type;
			if (name == "bool") return basetype_t::bool_;
			if (name == "string") return basetype_t::string_;
			if (name == "object") return basetype_t::object_;
		}
	throw std::runtime_error("module exports require primitive types");
	}
}

std::optional<std::uint32_t> x::module_function_record(const module &mod, std::string_view name)
{
	const auto *entry = find_record(mod, name);
	if (!entry)
		return {};
	std::uint32_t index;
	if (entry->data.size() != sizeof(index))
		throw std::runtime_error("invalid module record '" + entry->name + "'");
	module::read_u32(entry->data, 0, index);
	if (index >= mod._function.entries.size())
		throw std::runtime_error("invalid module function index in '" + entry->name + "'");
	return index;
}

x::module_signature x::module_function_signature(const module &mod, std::uint32_t index)
{
	const auto &entry = mod._function.entries.at(index);
	const auto *sig = std::get_if<module::type_section::function_type>(&mod._type.entries.at(entry.type_index).info);
	if (!sig || sig->results.size() > 1)
		throw std::runtime_error("invalid module function signature");
	module_signature result;
	for (auto param : sig->params)
		result.parameters.push_back(signature_type(mod, param));
	if (!sig->results.empty())
		result.result = signature_type(mod, sig->results.front());
	return result;
}

x::module_global_signature x::module_global_type(const module &mod, std::uint32_t index)
{
	const auto &global = mod._global.entries.at(index);
	if (global.is_thread || global.data_index != no_module_index)
		throw std::runtime_error("invalid module global metadata");
	return {signature_type(mod, global.type_index), global.is_mutable};
}

static std::vector<x::module_function_export> read_functions(const x::module &mod, std::uint32_t initializer)
{
	using namespace x;
	std::vector<module_function_export> result;
	const auto *section = find_record(mod, function_exports_section_name);
	if (!section)
		return result;
	constexpr auto record_size = 2 * sizeof(std::uint32_t) + sizeof(std::uint8_t);
	if (section->data.size() % record_size != 0)
		throw std::runtime_error("invalid module function export records");
	std::set<std::pair<std::string, std::vector<basetype_t>>> names;
	std::set<std::uint32_t> indices;
	for (int offset = 0; static_cast<std::size_t>(offset) < section->data.size();)
	{
		std::uint32_t name_index, function_index;
		std::uint8_t flags;
		offset += module::read_u32(section->data, offset, name_index);
		offset += module::read_u32(section->data, offset, function_index);
		offset += module::read_u8(section->data, offset, flags);
		const auto &name = mod._string.strings.at(name_index);
		auto signature = module_function_signature(mod, function_index);
		if (name.empty() || name.find('\0') != std::string::npos || flags > 1 || function_index == initializer ||
			!indices.insert(function_index).second || !names.emplace(name, signature.parameters).second)
			throw std::runtime_error("invalid or duplicate module function export");
		result.push_back({name, std::move(signature), function_index, flags != 0});
	}
	return result;
}

static std::vector<x::module_global_export> read_globals(const x::module &mod)
{
	using namespace x;
	std::vector<module_global_export> result;
	const auto *section = find_record(mod, global_exports_section_name);
	if (!section)
		return result;
	if (section->data.size() % (2 * sizeof(std::uint32_t)) != 0)
		throw std::runtime_error("invalid module global export records");
	std::set<std::string_view> names;
	std::set<std::uint32_t> indices;
	for (int offset = 0; static_cast<std::size_t>(offset) < section->data.size();)
	{
		std::uint32_t name_index, global_index;
		offset += module::read_u32(section->data, offset, name_index);
		offset += module::read_u32(section->data, offset, global_index);
		const auto &name = mod._string.strings.at(name_index);
		if (name.empty() || name.find('\0') != std::string::npos ||
			!indices.insert(global_index).second || !names.insert(name).second)
			throw std::runtime_error("invalid or duplicate module global export");
		result.push_back({name, module_global_type(mod, global_index), global_index});
	}
	return result;
}

x::module_library_interface x::module_exports(const module &mod)
{
	const auto initializer = module_function_record(mod, module_initializer_section_name);
	if (!initializer || module_function_record(mod, entry_section_name) ||
		module_function_signature(mod, *initializer) != module_signature{})
		throw std::runtime_error("expected an xlang library module");
	return {*initializer, read_functions(mod, *initializer), read_globals(mod)};
}

std::filesystem::path x::relative_module_path(std::string_view name)
{
	if (name.find('\0') != std::string_view::npos)
		throw std::runtime_error("module path cannot contain NUL bytes");
	const auto path = utf8_path(name);
	if (path.has_root_path() || path.extension() != ".xmod")
		throw std::runtime_error("expected a relative path to an .xmod library");
	return path;
}
