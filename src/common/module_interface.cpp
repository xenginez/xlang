#include "module_interface.h"

#include <algorithm>
#include <stdexcept>

#include "bytecode.h"
#include "module_file.h"
#include "numeric.h"

namespace
{
	using namespace x;
	struct type_depth_limit {};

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

	std::optional<basetype_t> primitive_type(std::string_view name)
	{
		for (const auto &format : integer_formats)
			if (name == format.name)
				return format.type;
		for (const auto &format : floating_formats)
			if (name == format.name)
				return format.type;
		if (name == "bool") return basetype_t::bool_;
		if (name == "string") return basetype_t::string_;
		if (name == "object") return basetype_t::object_;
		return {};
	}
}

x::module_type_ref x::module_type_pool::intern(module_type type)
{
	return *_types.insert(std::make_shared<const module_type>(std::move(type))).first;
}

x::module_interface_reader::module_interface_reader(const module &mod, module_type_pool &pool, const std::filesystem::path &file)
	: _module(mod), _pool(pool), _cache(mod._type.entries.size())
{
	read_enum_contracts(file);
}

x::module_type_ref x::module_interface_reader::type(std::uint32_t index)
try
{
	return read_type(index, 0);
}
catch (const type_depth_limit &)
{
	return {};
}

x::module_type_ref x::module_interface_reader::read_type(std::uint32_t index, std::size_t depth)
{
	using types = module::type_section;
	auto &entry = _cache.at(index);
	if (entry.status == state::visiting)
		throw std::runtime_error("cyclic module type");
	if (entry.status == state::complete)
		return entry.type;
	if (depth > max_inheritance_depth)
		throw type_depth_limit{};
	struct pending_type
	{
		state &status;
		~pending_type() { if (status == state::visiting) status = state::unread; }
	} pending{entry.status};
	entry.status = state::visiting;
	const auto &info = _module._type.entries[index].info;
	if (const auto *base = std::get_if<types::base_type>(&info))
	{
		if (const auto scalar = primitive_type(_module._string.strings.at(base->name)))
			entry.type = _pool.intern({module_type_kind::primitive, *scalar});
	}
	else if (const auto *array = std::get_if<types::array_type>(&info))
	{
		if (array->dimensions != 1)
			throw std::runtime_error("unsupported module array dimensions");
		entry.type = read_children(module_type_kind::array, std::span(&array->type_index, 1), depth);
	}
	else if (const auto *tuple = std::get_if<types::tuple_type>(&info))
	{
		if (tuple->element_types.size() < 2)
			throw std::runtime_error("invalid module tuple size");
		entry.type = read_children(module_type_kind::tuple, tuple->element_types, depth);
	}
	else if (const auto *function = std::get_if<types::function_type>(&info))
	{
		if (function->results.size() > 1 || (!function->results.empty() && function->results.front() == no_module_index))
			throw std::runtime_error("invalid module function type");
		const auto result = function->results.empty() ? no_module_index : function->results.front();
		entry.type = read_children(module_type_kind::function, function->params, depth, result);
	}
	else if (const auto *task = std::get_if<types::task_type>(&info))
		entry.type = read_children(module_type_kind::task, {}, depth, task->result);
	else if (std::holds_alternative<types::enum_type>(info))
		if (const auto declared = _enums.find(index); declared != _enums.end())
			entry.type = declared->second.type;
	entry.status = state::complete;
	return entry.type;
}

x::module_type_ref x::module_interface_reader::read_children(module_type_kind kind,
	std::span<const std::uint32_t> children, std::size_t depth, std::optional<std::uint32_t> result_index)
{
	module_type result{kind};
	result.depth = 1;
	const auto append_child = [&](std::uint32_t index) {
		auto child = read_type(index, depth + 1);
		if (!child)
			return false;
		result.depth = std::max(result.depth, child->depth + 1);
		result.children.push_back(std::move(child));
		return true;
	};
	if (result_index)
	{
		if (*result_index == no_module_index)
			result.children.emplace_back();
		else if (!append_child(*result_index))
			return {};
	}
	if (!std::all_of(children.begin(), children.end(), append_child) || result.depth > max_inheritance_depth)
		return {};
	return _pool.intern(std::move(result));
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

std::optional<x::module_signature> x::module_interface_reader::function_signature(std::uint32_t index)
{
	const auto &entry = _module._function.entries.at(index);
	const auto *sig = std::get_if<module::type_section::function_type>(&_module._type.entries.at(entry.type_index).info);
	if (!sig || sig->results.size() > 1)
		throw std::runtime_error("invalid module function signature");
	module_signature result;
	for (auto param : sig->params)
	{
		auto parameter = type(param);
		if (!parameter)
			return {};
		result.parameters.push_back(std::move(parameter));
	}
	if (!sig->results.empty())
	{
		result.result = type(sig->results.front());
		if (!result.result)
			return {};
	}
	return result;
}

std::optional<x::module_global_signature> x::module_interface_reader::global_signature(std::uint32_t index)
{
	const auto &global = _module._global.entries.at(index);
	if (global.is_thread || global.data_index != no_module_index)
		throw std::runtime_error("invalid module global metadata");
	if (auto shape = type(global.type_index))
		return module_global_signature{std::move(shape), global.is_mutable};
	return {};
}

std::vector<x::module_function_export> x::module_interface_reader::read_functions(std::uint32_t initializer)
{
	std::vector<module_function_export> result;
	const auto *section = find_record(_module, function_exports_section_name);
	if (!section)
		return result;
	constexpr auto record_size = 2 * sizeof(std::uint32_t) + sizeof(std::uint8_t);
	if (section->data.size() % record_size != 0)
		throw std::runtime_error("invalid module function export records");
	std::set<std::pair<std::string, std::vector<module_type_ref>>> names;
	std::set<std::uint32_t> indices;
	for (int offset = 0; static_cast<std::size_t>(offset) < section->data.size();)
	{
		std::uint32_t name_index, function_index;
		std::uint8_t flags;
		offset += module::read_u32(section->data, offset, name_index);
		offset += module::read_u32(section->data, offset, function_index);
		offset += module::read_u8(section->data, offset, flags);
		const auto &name = _module._string.strings.at(name_index);
		auto signature = function_signature(function_index);
		if (!signature || name.empty() || name.find('\0') != std::string::npos || flags > 1 || function_index == initializer ||
			!indices.insert(function_index).second || !names.emplace(name, signature->parameters).second)
			throw std::runtime_error("invalid or duplicate module function export");
		result.push_back({name, std::move(*signature), function_index, flags != 0});
	}
	return result;
}

std::vector<x::module_global_export> x::module_interface_reader::read_globals()
{
	std::vector<module_global_export> result;
	const auto *section = find_record(_module, global_exports_section_name);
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
		const auto &name = _module._string.strings.at(name_index);
		auto signature = global_signature(global_index);
		if (!signature || name.empty() || name.find('\0') != std::string::npos ||
			!indices.insert(global_index).second || !names.insert(name).second)
			throw std::runtime_error("invalid or duplicate module global export");
		result.push_back({name, std::move(*signature), global_index});
	}
	return result;
}

std::vector<x::module_type_alias_export> x::module_interface_reader::read_type_aliases()
{
	std::vector<module_type_alias_export> result;
	const auto *section = find_record(_module, type_alias_exports_section_name);
	if (!section)
		return result;
	if (section->data.size() % (2 * sizeof(std::uint32_t)) != 0)
		throw std::runtime_error("invalid module type alias export records");
	std::set<std::string_view> names;
	for (int offset = 0; static_cast<std::size_t>(offset) < section->data.size();)
	{
		std::uint32_t name_index, type_index;
		offset += module::read_u32(section->data, offset, name_index);
		offset += module::read_u32(section->data, offset, type_index);
		const auto &name = _module._string.strings.at(name_index);
		auto target = type_index == no_module_index ? module_type_ref{} : type(type_index);
		if ((type_index != no_module_index && !target) || name.empty() || name.find('\0') != std::string::npos ||
			!names.insert(name).second)
			throw std::runtime_error("invalid or duplicate module type alias export");
		result.push_back({name, std::move(target)});
	}
	return result;
}

void x::module_interface_reader::read_enum_contracts(const std::filesystem::path &file)
{
	const auto *section = find_record(_module, enum_contracts_section_name);
	if (!section)
		return;
	std::set<std::string> exported_names;
	struct resolved_path
	{
		std::filesystem::path file;
		std::filesystem::path owner;
	};
	std::map<std::uint32_t, resolved_path> paths;
	for (int offset = 0; static_cast<std::size_t>(offset) < section->data.size();)
	{
		std::uint32_t index, library_index, name_index, count;
		offset += module::read_u32(section->data, offset, index);
		offset += module::read_u32(section->data, offset, library_index);
		offset += module::read_u32(section->data, offset, name_index);
		offset += module::read_u32(section->data, offset, count);
		const auto *entry = std::get_if<module::type_section::enum_type>(&_module._type.entries.at(index).info);
		if (!entry || count == 0 || count > (section->data.size() - offset) / (2 * sizeof(std::uint32_t)))
			throw std::runtime_error("invalid module enum contract");
		const bool imported = library_index != no_module_index;
		const auto &name = _module._string.strings.at(name_index);
		if (name.empty() || name.find('\0') != std::string::npos || name != _module._string.strings.at(entry->name) ||
			(!imported && !exported_names.insert(name).second))
			throw std::runtime_error("invalid module enum name");
		const auto [location, first] = paths.try_emplace(library_index);
		auto &[path, owner] = location->second;
		if (first)
		{
			path = imported ? (file.parent_path() / relative_module_path(_module._string.strings.at(library_index))).lexically_normal() : file;
			owner = file.empty() ? path : std::filesystem::weakly_canonical(path);
		}
		module_enum_type enumeration{owner, path, name, {}};
		std::vector<std::int32_t> values;
		for (std::uint32_t member = 0; member < count; ++member)
		{
			std::uint32_t member_index;
			std::int32_t value;
			offset += module::read_u32(section->data, offset, member_index);
			offset += module::read_i32(section->data, offset, value);
			const auto &member_name = _module._string.strings.at(member_index);
			if (member_name.empty() || member_name.find('\0') != std::string::npos ||
				!enumeration.members.emplace(member_name, value).second)
				throw std::runtime_error("invalid module enum member");
			values.push_back(value);
		}
		std::sort(values.begin(), values.end());
		values.erase(std::unique(values.begin(), values.end()), values.end());
		if (values != entry->values)
			throw std::runtime_error("module enum values do not match its contract");
		module_type type{module_type_kind::enumeration};
		type.enumeration = std::move(enumeration);
		if (!_enums.emplace(index, enum_contract{_pool.intern(std::move(type)), imported}).second)
			throw std::runtime_error("duplicate module enum contract");
	}
}

bool x::module_interface_reader::is_imported_enum(std::uint32_t index) const
{
	const auto found = _enums.find(index);
	return found != _enums.end() && found->second.imported;
}

x::module_library_interface x::module_interface_reader::exports()
{
	const auto initializer = module_function_record(_module, module_initializer_section_name);
	if (!initializer || module_function_record(_module, entry_section_name) ||
		function_signature(*initializer) != module_signature{})
		throw std::runtime_error("expected an xlang library module");
	module_library_interface result{*initializer, read_functions(*initializer), read_globals(), read_type_aliases(), {}};
	for (const auto &[index, entry] : _enums)
		if (!entry.imported)
			result.enums.push_back({index, entry.type});
	return result;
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
