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
		if (name == "cptr") return basetype_t::cptr_;
		return {};
	}
}

x::module_type_ref x::module_type_pool::intern(module_type type)
{
	return *_types.insert(std::make_shared<const module_type>(std::move(type))).first;
}

x::module_interface_reader::module_interface_reader(const module &mod, module_type_pool &pool, const std::filesystem::path &file)
	: _module(mod), _pool(pool), _file(file), _embedded_paths(read_embedded_import_paths(mod)), _cache(mod._type.entries.size())
{
	read_enum_contracts(file);
	read_object_contracts(file);
}

std::filesystem::path x::module_interface_reader::dependency_path(std::string_view name) const
{
	const auto redirected = _embedded_paths.find(name);
	if (redirected != _embedded_paths.end())
		name = redirected->second;
	return (_file.parent_path() / relative_module_path(name)).lexically_normal();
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
	else if (const auto *generator = std::get_if<types::generator_type>(&info))
		entry.type = read_children(module_type_kind::generator, std::span(&generator->element, 1), depth);
	else if (const auto *record = std::get_if<types::struct_type>(&info))
	{
		const auto &name = _module._string.strings.at(record->name);
		const auto &symbol = _module._string.strings.at(record->symbol);
		if (name.empty() || symbol.empty() || name.find('\0') != std::string::npos || symbol.find('\0') != std::string::npos ||
			(record->is_public && name != symbol) || record->fields.empty() || record->fields.size() != record->element_types.size())
			throw std::runtime_error("invalid module struct contract");
		const auto path = record->owner == no_module_index ? _file :
			dependency_path(_module._string.strings.at(record->owner));
		module_type shape{module_type_kind::structure};
		shape.nominal = module_nominal_type{_file.empty() ? path : std::filesystem::weakly_canonical(path), path, symbol};
		shape.structure = module_struct_type{name, record->is_public, {}};
		shape.depth = 1;
		std::set<std::string_view> fields;
		for (std::size_t i = 0; i < record->fields.size(); ++i)
		{
			const auto &field = record->fields[i];
			const auto &field_name = _module._string.strings.at(field.name);
			if (field_name.empty() || field_name.find('\0') != std::string::npos || !fields.insert(field_name).second)
				throw std::runtime_error("invalid or duplicate module struct field");
			auto child = read_type(record->element_types[i], depth + 1);
			if (!child)
				throw std::runtime_error("invalid module struct field type");
			shape.depth = std::max(shape.depth, child->depth + 1);
			shape.structure->fields.emplace_back(field_name, field.is_mutable);
			shape.children.push_back(std::move(child));
		}
		if (shape.depth > max_inheritance_depth)
			throw type_depth_limit{};
		entry.type = _pool.intern(std::move(shape));
	}
	else if (std::holds_alternative<types::enum_type>(info))
	{
		if (const auto declared = _enums.find(index); declared != _enums.end())
			entry.type = declared->second.type;
	}
	else if (const auto declared = _objects.find(index); declared != _objects.end())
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

std::vector<std::string_view> x::module_function_names(const module &mod)
{
	std::vector<std::string_view> names(mod._function.entries.size());
	const auto *section = find_record(mod, function_names_section_name);
	if (!section)
		return names;
	if (section->data.size() % (2 * sizeof(std::uint32_t)) != 0)
		throw std::runtime_error("invalid function names record");
	for (int offset = 0; offset < section->data.size();)
	{
		std::uint32_t index, name_index;
		offset += module::read_u32(section->data, offset, index);
		offset += module::read_u32(section->data, offset, name_index);
		if (index >= names.size() || name_index >= mod._string.strings.size() || !names[index].empty())
			throw std::runtime_error("invalid function names record");
		const auto &name = mod._string.strings[name_index];
		if (name.empty() || std::ranges::any_of(name, [](unsigned char ch) { return ch < 32 || ch == 127; }))
			throw std::runtime_error("invalid module function name");
		names[index] = name;
	}
	return names;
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
		const bool is_public = !(count & hidden_enum_contract);
		count &= ~hidden_enum_contract;
		const auto *entry = std::get_if<module::type_section::enum_type>(&_module._type.entries.at(index).info);
		if (!entry || count == 0 || count > (section->data.size() - offset) / (2 * sizeof(std::uint32_t)))
			throw std::runtime_error("invalid module enum contract");
		const bool imported = library_index != no_module_index;
		const auto &name = _module._string.strings.at(name_index);
		const auto &display_name = _module._string.strings.at(entry->name);
		if (name.empty() || name.find('\0') != std::string::npos || (is_public && name != display_name) ||
			(!imported && !exported_names.insert(name).second))
			throw std::runtime_error("invalid module enum name");
		const auto [location, first] = paths.try_emplace(library_index);
		auto &[path, owner] = location->second;
		if (first)
		{
			path = imported ? dependency_path(_module._string.strings.at(library_index)) : file;
			owner = file.empty() ? path : std::filesystem::weakly_canonical(path);
		}
		module_enum_type enumeration{owner, path, display_name, {}, name, is_public};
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

bool x::module_interface_reader::is_imported_struct(std::uint32_t index) const
{
	const auto *record = std::get_if<module::type_section::struct_type>(&_module._type.entries.at(index).info);
	return record && record->owner != no_module_index;
}

bool x::module_method_contract::same_layout(const module_method_contract &other) const
{
	return name == other.name && signature == other.signature && flags == other.flags;
}

bool x::module_field_contract::same_layout(const module_field_contract &other) const
{
	return name == other.name && type == other.type && access == other.access && is_mutable == other.is_mutable;
}

bool x::module_object_contract::same_layout(const module_object_contract &other) const
{
	return type == other.type && name == other.name && flags == other.flags && bases == other.bases &&
		std::equal(methods.begin(), methods.end(), other.methods.begin(), other.methods.end(),
			[](const auto &a, const auto &b) { return a.same_layout(b); }) &&
		std::equal(fields.begin(), fields.end(), other.fields.begin(), other.fields.end(),
			[](const auto &a, const auto &b) { return a.same_layout(b); });
}

void x::module_interface_reader::read_object_contracts(const std::filesystem::path &file)
{
	const auto *section = find_record(_module, object_contracts_section_name);
	if (!section)
		return;
	const auto &data = section->data;
	int offset = 0;
	const auto word = [&] {
		std::uint32_t value;
		offset += module::read_u32(data, offset, value);
		return value;
	};
	const auto name = [&]() -> const std::string & {
		const auto &value = _module._string.strings.at(word());
		if (value.empty() || value.find('\0') != std::string::npos)
			throw std::runtime_error("invalid module object name");
		return value;
	};
	const auto count = [&](std::size_t words) {
		const auto size = word();
		if (size > (data.size() - offset) / (words * sizeof(std::uint32_t)))
			throw std::runtime_error("invalid module object contract length");
		return size;
	};
	std::set<module_type_ref> seen;
	std::map<std::uint32_t, std::pair<std::filesystem::path, std::filesystem::path>> paths;
	while (static_cast<std::size_t>(offset) < data.size())
	{
		const auto index = word();
		const auto library = word();
		const auto &symbol = name();
		const auto flags = word();
		using types = module::type_section;
		const auto &info = _module._type.entries.at(index).info;
		const auto *interface = std::get_if<types::interface_type>(&info);
		const auto *object = std::get_if<types::class_type>(&info);
		const auto valid_flags = public_object_contract | (object ? final_object_contract | abstract_object_contract : 0);
		if ((!interface && !object) || (flags & ~valid_flags))
			throw std::runtime_error("invalid module object contract");
		const auto [location, first] = paths.try_emplace(library);
		auto &[path, owner] = location->second;
		const bool imported = library != no_module_index;
		if (first)
		{
			path = imported ? dependency_path(_module._string.strings.at(library)) : file;
			owner = file.empty() ? path : std::filesystem::weakly_canonical(path);
		}
		module_type shape{object ? module_type_kind::class_ : module_type_kind::interface_};
		shape.nominal = module_nominal_type{owner, path, symbol};
		object_record contract{_pool.intern(std::move(shape)), _module._string.strings.at(object ? object->name : interface->name), flags, imported};
		for (auto bases = count(1); bases != 0; --bases)
			contract.bases.push_back(word());
		const auto methods = count(3);
		if (interface && methods != interface->function_indices.size())
			throw std::runtime_error("module interface method table does not match its contract");
		for (std::uint32_t slot = 0; slot < methods; ++slot)
		{
			object_record::method method{name(), word(), word()};
			if (interface && (method.index != interface->function_indices[slot] || method.flags != 0))
				throw std::runtime_error("invalid module interface method");
			contract.methods.push_back(std::move(method));
		}
		if (object)
		{
			const auto fields = count(2);
			std::vector<std::uint32_t> expected_bases;
			std::size_t inherited_fields = 0;
			if (object->base_index != no_module_index)
			{
				expected_bases.push_back(object->base_index);
				const auto *base = std::get_if<types::class_type>(&_module._type.entries.at(object->base_index).info);
				if (!base)
					throw std::runtime_error("invalid module class base");
				inherited_fields = base->member_indices.size();
			}
			expected_bases.insert(expected_bases.end(), object->interface_indices.begin(), object->interface_indices.end());
			if (contract.bases != expected_bases || inherited_fields + fields != object->member_indices.size())
				throw std::runtime_error("module class layout does not match its contract");
			for (std::size_t i = 0; i < fields; ++i)
			{
				const auto member = word();
				const auto access = word();
				if (member != object->member_indices[inherited_fields + i] || access > static_cast<unsigned>(access_modifier_t::protected_) ||
					_module._member.entries.at(member).offset != inherited_fields + i)
					throw std::runtime_error("invalid module class field");
				contract.fields.emplace_back(member, static_cast<access_modifier_t>(access));
			}
		}
		if (!seen.insert(contract.type).second || !_objects.emplace(index, std::move(contract)).second)
			throw std::runtime_error("duplicate module object contract");
	}
}

bool x::module_interface_reader::is_imported_object(std::uint32_t index) const
{
	const auto found = _objects.find(index);
	return found != _objects.end() && found->second.imported;
}

x::module_object_contract x::module_interface_reader::object_contract(std::uint32_t index)
{
	const auto &record = _objects.at(index);
	module_object_contract result{record.type, record.name, index, record.flags, record.imported};
	std::set<module_type_ref> bases;
	const auto *layout = std::get_if<module::type_section::class_type>(&_module._type.entries[index].info);
	for (auto base : record.bases)
	{
		auto shape = type(base);
		const auto expected = layout && base == layout->base_index ? module_type_kind::class_ : module_type_kind::interface_;
		if (!shape || shape->kind != expected || !bases.insert(shape).second)
			throw std::runtime_error("invalid base in module interface contract");
		result.bases.push_back(std::move(shape));
	}
	std::set<std::pair<std::string, std::vector<module_type_ref>>> signatures;
	std::set<std::uint32_t> method_indices;
	for (const auto &method : record.methods)
	{
		auto signature = function_signature(method.index);
		if (!signature)
			throw std::runtime_error("unsupported module method signature in '" + record.name + "'");
		module_method_contract member{method.name, std::move(*signature), method.index, method.flags};
		const auto qualifiers = member.qualifiers();
		const auto valid_flags = static_cast<std::uint32_t>(method_qualifiers) | (3u << method_access_shift) | method_constructor;
		if ((method.flags & ~valid_flags) || member.access() > access_modifier_t::protected_ ||
			(!(qualifiers & qualified_t::static_) && (member.signature.parameters.empty() || member.signature.parameters.front() != record.type)) ||
			(member.is_constructor() && (qualifiers != qualified_t::none_ || member.signature.result)) ||
			((qualifiers & qualified_t::async_) && (record.type->kind != module_type_kind::class_ ||
				(qualifiers & (qualified_t::abstract_ | qualified_t::virtual_ | qualified_t::override_)))) ||
			!method_indices.insert(method.index).second || !signatures.emplace(method.name, member.signature.parameters).second)
			throw std::runtime_error("invalid or duplicate module method '" + record.name + "." + method.name + "'");
		result.methods.push_back(std::move(member));
	}
	for (const auto &[member, access] : record.fields)
	{
		const auto &field = _module._member.entries.at(member);
		auto shape = type(field.type_index);
		const auto &name = _module._string.strings.at(field.name);
		if (!shape || field.is_thread || name.empty() || name.find('\0') != std::string::npos)
			throw std::runtime_error("invalid module field in '" + record.name + "'");
		result.fields.push_back({name, std::move(shape), member, access, field.is_mutable});
	}
	return result;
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
	for (const auto &[index, entry] : _objects)
		result.objects.push_back(object_contract(index));
	std::set<std::string> struct_symbols;
	for (std::uint32_t index = 0; index < _module._type.entries.size(); ++index)
		if (const auto *record = std::get_if<module::type_section::struct_type>(&_module._type.entries[index].info);
			record && record->owner == no_module_index)
		{
			auto shape = type(index);
			if (!shape || !struct_symbols.insert(shape->nominal->symbol).second)
				throw std::runtime_error("invalid or duplicate module struct");
			result.structs.emplace_back(index, std::move(shape));
		}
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
