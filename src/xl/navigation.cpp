#include "navigation.h"

#include <algorithm>
#include <format>
#include <set>

#include "common/ast_node.h"
#include "common/hir_node.h"
#include "common/module_file.h"
#include "common/tool_json.h"
#include "frontend/hir_generation.h"
#include "frontend/source_diagnostic.h"
#include "frontend/source_module.h"

namespace
{
	unsigned hex_digit(char digit)
	{
		if (digit >= '0' && digit <= '9') return digit - '0';
		if (digit >= 'a' && digit <= 'f') return digit - 'a' + 10;
		if (digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
		return 16;
	}

	std::string lowercase(std::string_view text)
	{
		std::string result(text);
		for (auto &ch : result)
			if (ch >= 'A' && ch <= 'Z')
				ch += 'a' - 'A';
		return result;
	}

	bool workspace_file(const std::filesystem::path &path)
	{
		return lowercase(xl::path_name(path.extension())) == ".x";
	}

	bool ignored_project_entry(const std::filesystem::path &name)
	{
		return name == ".git" || name == "build" || name == "node_modules" || name == "3rd" || name == "install";
	}

	bool interpolation_mentions(const x::token &token, std::string_view name)
	{
		if (token.is_identifier())
			return token.value() == name;
		if (token.is(x::token_t::interpolated_string))
			for (const auto &part : token.interpolation_parts())
				for (const auto &nested : part.expression)
					if (interpolation_mentions(nested, name))
						return true;
		return false;
	}

	void collect_identifiers(const x::token &token, std::set<std::string, std::less<>> &names)
	{
		if (token.is_identifier())
			names.emplace(token.value());
		if (token.is(x::token_t::interpolated_string))
			for (const auto &part : token.interpolation_parts())
				for (const auto &nested : part.expression)
					collect_identifiers(nested, names);
	}

	bool project_rename_kind(int kind)
	{
		switch (kind)
		{
		case 5: case 10: case 11: case 12: case 13: case 14: case 23:
			return true;
		default:
			return false;
		}
	}

	const xl::symbol *unique_declaration(const std::vector<xl::symbol> &symbols, std::size_t offset)
	{
		for (const auto &symbol : symbols)
		{
			if (symbol.name_span.begin <= offset && offset < symbol.name_span.end &&
				std::ranges::count(symbols, symbol.name, &xl::symbol::name) == 1)
				return &symbol;
			if (symbol.kind == 3 && symbol.extent.begin <= offset && offset < symbol.extent.end)
				if (const auto *nested = unique_declaration(symbol.children, offset))
					return nested;
		}
		return nullptr;
	}

	void workspace_symbols(std::vector<std::string> &results, const xl::document &doc, std::string_view uri,
		const std::vector<xl::symbol> &symbols, std::string_view query, std::string_view parent = {})
	{
		for (const auto &symbol : symbols)
		{
			if (results.size() >= 256)
				return;
			const auto qualified = parent.empty() ? symbol.name : std::format("{}.{}", parent, symbol.name);
			if (lowercase(qualified).find(query) != std::string::npos)
				results.push_back(std::format(R"({{"name":{},"kind":{},"location":{},"containerName":{}}})",
					x::quote_json(symbol.name), symbol.kind, doc.location(uri, symbol.name_span), x::quote_json(parent)));
			workspace_symbols(results, doc, uri, symbol.children, query, qualified);
		}
	}
}

std::optional<std::filesystem::path> xl::file_path(std::string_view uri)
try
{
	if (!uri.starts_with("file://") || uri.find_first_of("?#") != std::string_view::npos)
		return {};
	uri.remove_prefix(7);
	const auto slash = uri.find('/');
	if (slash == std::string_view::npos)
		return {};
	const auto host = uri.substr(0, slash);
	uri.remove_prefix(slash);
	std::string path;
	if (!host.empty() && lowercase(host) != "localhost")
	{
#ifdef _WIN32
		path = "//" + std::string(host);
#else
		return {};
#endif
	}
	for (std::size_t i = 0; i < uri.size(); ++i)
	{
		auto ch = uri[i];
		if (ch == '%')
		{
			if (i + 2 >= uri.size())
				return {};
			const auto hi = hex_digit(uri[i + 1]);
			const auto lo = hex_digit(uri[i + 2]);
			if (hi > 15 || lo > 15)
				return {};
			ch = static_cast<char>((hi << 4) | lo);
			i += 2;
		}
		if (ch == '\0')
			return {};
		path += ch;
	}
#ifdef _WIN32
	if (path.size() > 2 && path[0] == '/' && path[2] == ':')
		path.erase(0, 1);
#endif
	std::error_code error;
	const auto result = std::filesystem::weakly_canonical(x::utf8_path(path), error);
	if (error || !result.is_absolute())
		return {};
	return result;
}
catch (const std::filesystem::filesystem_error &)
{
	return {};
}

std::string xl::file_uri(const std::filesystem::path &path)
{
	const auto text = path.generic_u8string();
	std::string uri = text.starts_with(u8"//") ? "file:" : text.starts_with(u8"/") ? "file://" : "file:///";
	constexpr std::string_view hex = "0123456789ABCDEF";
	for (const auto ch : text)
	{
		if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
			ch == '/' || ch == ':' || ch == '-' || ch == '_' || ch == '.' || ch == '~')
			uri += static_cast<char>(ch);
		else
		{
			uri += '%';
			uri += hex[ch >> 4];
			uri += hex[ch & 15];
		}
	}
	return uri;
}

std::string xl::path_name(const std::filesystem::path &path)
{
	const auto text = path.generic_u8string();
	return {text.begin(), text.end()};
}

bool xl::workspace::store(std::string_view uri, std::int64_t version, std::string text)
{
	auto doc = std::make_shared<document>(uri, version, std::move(text));
	const auto path = _path(uri);
	if (path)
	{
		_paths.insert_or_assign(std::string(uri), *path);
		_uris.insert_or_assign(*path, uri);
	}
	_opened.insert_or_assign(std::string(uri), std::move(doc));
	return invalidate_document(uri, path);
}

bool xl::workspace::close(std::string_view uri)
{
	const auto closed = _path(uri);
	if (const auto found = _paths.find(uri); found != _paths.end())
	{
		const auto path = found->second;
		_uris.erase(path);
		_paths.erase(found);
		for (const auto &[other, candidate] : _paths)
			if (candidate == path)
			{
				_uris.emplace(path, other);
				break;
			}
	}
	if (const auto found = _opened.find(uri); found != _opened.end())
		_opened.erase(found);
	return invalidate_document(uri, closed);
}

bool xl::workspace::invalidate_document(std::string_view uri, const std::optional<std::filesystem::path> &path)
{
	const auto canonical_uri = path ? file_uri(*path) : std::string(uri);
	_source_index.erase(std::string(uri));
	_source_index.erase(canonical_uri);
	if (path)
		for (const auto &[opened_uri, opened_path] : _paths)
			if (opened_path == *path)
				_source_index.erase(opened_uri);

	bool dependent = false;
	std::erase_if(_analyses, [&](const auto &entry) {
		if (entry.first == uri || entry.first == canonical_uri)
			return true;
		const bool affected = path && entry.second.dependencies.contains(*path);
		dependent |= affected;
		return affected;
	});
	if (path)
		_disk.erase(*path);
	return dependent;
}

void xl::workspace::save(std::string_view uri)
{
	const auto path = _path(uri);
	if (!_project_paths || !path || !workspace_file(*path) || _project_paths->contains(*path))
		return;
	for (const auto &[folder_uri, folder] : folders)
	{
		const auto relative = path->lexically_relative(folder);
		if (!relative.empty() && std::ranges::none_of(relative, [](const auto &part) {
			return part == ".." || ignored_project_entry(part);
		}))
		{
			std::error_code error;
			if (std::filesystem::is_regular_file(*path, error))
				_project_paths->insert(*path);
			return;
		}
	}
}

void xl::workspace::disk_changed(std::string_view uri, bool membership_changed)
{
	const auto path = _path(uri);
	if (!path)
		return;
	const bool source = workspace_file(*path);
	if (membership_changed && lowercase(path_name(path->extension())) != ".xmod")
	{
		std::error_code error;
		if (!source || std::filesystem::is_directory(*path, error))
		{
			invalidate();
			return;
		}
		_project_paths.reset();
	}
	if (!source)
	{
		// Binary modules and native headers can change semantic results without changing source names.
		_analyses.clear();
		return;
	}
	if (!_uris.contains(*path))
		invalidate_document(uri, path);
}

void xl::workspace::invalidate()
{
	_analyses.clear();
	_disk.clear();
	_source_index.clear();
	_project_paths.reset();
}

std::optional<std::filesystem::path> xl::workspace::_path(std::string_view uri) const
{
	if (const auto found = _paths.find(uri); found != _paths.end())
		return found->second;
	return file_path(uri);
}

std::string xl::workspace::identity(std::string_view uri) const
{
	if (const auto path = _path(uri))
		return path_name(*path);
	return std::string(uri);
}

std::shared_ptr<const xl::document> xl::workspace::read(const std::filesystem::path &path)
try
{
	if (const auto found = _uris.find(path); found != _uris.end())
		return _opened.at(found->second);
	if (const auto found = _disk.find(path); found != _disk.end())
		return found->second;
	std::error_code error;
	if (!std::filesystem::is_regular_file(path, error))
		return {};
	const auto bytes = x::read_file(path);
	std::string_view text(bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data()), bytes.size());
	if (text.starts_with("\xef\xbb\xbf"))
		text.remove_prefix(3);
	auto doc = std::make_shared<document>(path_name(path), 0, std::string(text));
	if (_disk.size() < 64 && bytes.size() < 256 * 1024)
		_disk.emplace(path, doc);
	return doc;
}
catch (const std::runtime_error &)
{
	return {};
}

std::shared_ptr<const xl::document> xl::workspace::get(std::string_view uri)
{
	if (const auto found = _opened.find(uri); found != _opened.end())
		return found->second;
	if (const auto path = _path(uri))
		return read(*path);
	return {};
}

std::optional<xl::document_view> xl::workspace::from_path(std::string_view name)
{
	if (const auto direct = _opened.find(name); direct != _opened.end())
		return document_view{direct->first, direct->second};
	const auto path = x::utf8_path(name);
	if (!path.is_absolute())
		return {};
	if (const auto found = _uris.find(path); found != _uris.end())
		return document_view{found->second, _opened.at(found->second)};
	if (auto doc = read(path))
		return document_view{file_uri(path), std::move(doc)};
	return {};
}

const xl::analysis &xl::workspace::analyze(std::string_view uri)
{
	if (const auto found = _analyses.find(uri); found != _analyses.end())
		return found->second;
	return _analyses.emplace(uri, inspect(uri)).first->second;
}

xl::analysis xl::workspace::inspect(std::string_view uri)
{
	analysis result;
	const auto doc = get(uri);
	if (!doc)
		return result;
	result.diagnostics = doc->diagnostics;
	if (!doc->program || !result.diagnostics.empty())
		return result;

	const auto root = _path(uri);
	const auto name = identity(uri);
	const x::source_overlay overlay = [&](const auto &path) -> std::optional<std::string_view> {
		result.dependencies.insert(path);
		if (const auto found = _uris.find(path); found != _uris.end())
			return _opened.at(found->second)->source.text();
		return {};
	};
	std::vector<x::source_module> sources;
	bool complete = true;
	const auto record = [&](site origin, target value) {
		if (origin.line == 0 || value.declaration.line == 0)
			return;
		const auto found = result.references.find(origin);
		if (found == result.references.end())
			result.references.emplace(std::move(origin), std::move(value));
		else if (found->second && found->second->declaration != value.declaration)
			found->second.reset();
	};
	const auto report = [&](span where, std::string_view code, std::string_view message) {
		result.diagnostics.push_back({where, std::string(code), std::string(message)});
	};
	std::string_view stage = "import";
	try
	{
		if (root)
		{
			x::embedded_libraries embedded;
			sources = x::load_source_modules(*root, name, embedded, nullptr, nullptr, false, nullptr, &overlay);
		}
		else
		{
			// A file-less editor can analyze declarations without a relative import base.
			sources.push_back({doc->program});
			sources.front().unresolved_editor_imports = std::ranges::any_of(doc->program->nodes, [](const auto &node) {
				const auto *import = dynamic_cast<const x::import_node *>(node.get());
				return import && import->source != "std.internal" && import->source != "std.async";
			});
		}
		if (sources.empty())
			return result;
		for (const auto &[alias, index] : sources.front().dependencies)
			if (!sources[index].embedded && !sources[index].remote)
				result.imports.emplace(alias, x::utf8_path(sources[index].program->path()));
		complete = std::ranges::none_of(sources, &x::source_module::unresolved_editor_imports);
		stage = "semantic";
		x::generate_hir(sources, true, {}, root ? root->parent_path() : std::filesystem::path{},
			[&](std::string_view path, std::size_t line, std::size_t column, const x::hir_function &function) {
				target value{{function.source_path, function.name_line, function.name_column}, function.name(), "", {}, true};
				value.detail = function.is_async ? "async func " : "func ";
				value.detail += function.debug_name.empty() ? function.name() : function.debug_name;
				value.detail += '(';
				for (const auto &parameter : function.parameters)
				{
					if (!value.parameters.empty())
						value.detail += ", ";
					value.parameters.push_back(std::format("{}: {}", parameter->name, parameter->type->name));
					value.detail += value.parameters.back();
				}
				value.detail += ')';
				if (function.return_type && !function.return_type->is_void())
					value.detail += " -> " + function.return_type->name;
				record({std::string(path), line, column}, std::move(value));
			}, [&](std::string_view path, std::size_t line, std::size_t column, const x::source_symbol &symbol, std::string_view type,
				const x::source_symbol *nominal_type) {
				using kind = x::source_symbol_kind;
				target value{{std::string(symbol.path), symbol.line, symbol.column}, std::string(symbol.name), "", {}, false};
				value.local = symbol.kind == kind::local || symbol.kind == kind::parameter;
				value.nominal = symbol.kind == kind::type;
				value.parameter = symbol.kind == kind::parameter;
				value.type_name = type;
				value.detail = value.nominal ? std::format("type {}", type) :
					std::format("{}{}: {}", value.parameter ? "" : "var ", symbol.name, type);
				if (nominal_type)
					value.type_definition = site{std::string(nominal_type->path), nominal_type->line, nominal_type->column};
				record({std::string(path), line, column}, std::move(value));
			});
		result.complete = complete;
	}
	catch (const x::source_diagnostic &problem)
	{
		if (!complete)
			return result;
		if (problem.path == name)
			report(doc->extent_at(problem.line, problem.column), stage, problem.message);
		else
		{
			std::vector<bool> visited(sources.size());
			const auto reaches = [&](const auto &self, std::size_t index) -> bool {
				if (visited[index])
					return false;
				visited[index] = true;
				if (sources[index].program->path() == problem.path)
					return true;
				return std::ranges::any_of(sources[index].dependencies, [&](const auto &dependency) { return self(self, dependency.second); });
			};
			for (const auto &node : doc->program->nodes)
				if (const auto *import = dynamic_cast<const x::import_node *>(node.get()); import && !sources.empty())
					if (const auto found = sources.front().dependencies.find(import->alias);
						found != sources.front().dependencies.end() && reaches(reaches, found->second))
					{
						report(doc->extent_at(import->line(), import->column()), stage, problem.what());
						break;
					}
		}
	}
	catch (const std::runtime_error &problem)
	{
		if (complete)
			report({0, 0}, stage, problem.what());
	}
	return result;
}

const xl::symbol *xl::declared_symbol(const std::vector<symbol> &symbols, std::size_t offset)
{
	for (const auto &symbol : symbols)
	{
		if (symbol.name_span.begin <= offset && offset < symbol.name_span.end)
			return &symbol;
		if (symbol.extent.begin <= offset && offset < symbol.extent.end)
			if (const auto *nested = declared_symbol(symbol.children, offset))
				return nested;
	}
	return nullptr;
}

std::optional<xl::target> xl::workspace::resolve(std::string_view uri, const document &doc, std::size_t offset)
{
	const auto index = doc.token_at(offset);
	if (!index || !doc.tokens[*index].is_identifier())
		return {};
	const auto &token = doc.tokens[*index];
	const site origin{identity(uri), token.line(), token.column()};
	const auto &observed = analyze(uri).references;
	if (const auto found = observed.find(origin); found != observed.end())
		return found->second;
	for (const auto &[reference, value] : observed)
		if (value && value->declaration == origin)
			return value;
	if (const auto *symbol = declared_symbol(doc.symbols, offset))
	{
		const bool function = symbol->kind == 6 || symbol->kind == 9 || symbol->kind == 12 || symbol->kind == 25;
		target value{origin, symbol->name, function ? "func " + symbol->detail : symbol->name, symbol->parameters, function};
		value.nominal = symbol->kind == 5 || symbol->kind == 10 || symbol->kind == 11 || symbol->kind == 23 || symbol->kind == 26;
		if (value.nominal && symbol->kind != 26)
			value.type_definition = origin;
		return value;
	}
	return {};
}

std::string xl::workspace::definition(std::string_view uri, const document &doc, std::size_t offset, bool type_definition)
{
	const auto value = resolve(uri, doc, offset);
	if (value && (!type_definition || value->type_definition))
	{
		const auto &site = type_definition ? *value->type_definition : value->declaration;
		if (const auto destination = from_path(site.path))
		{
			const auto extent = destination->doc->extent_at(site.line, site.column);
			if (type_definition || destination->doc->source.slice(extent) == value->name)
				return destination->doc->location(destination->uri, extent);
		}
	}
	return "null";
}

xl::workspace::reference_search xl::workspace::find_references(std::string_view uri, const target &value,
	const std::vector<std::string> &project)
{
	reference_search result;
	result.sites.insert(value.declaration);
	const auto collect = [&](const analysis &checked) {
		for (const auto &[origin, resolved] : checked.references)
			if (resolved && resolved->declaration == value.declaration)
				result.sites.insert(origin);
	};
	collect(analyze(uri));
	const auto declaration_path = x::utf8_path(value.declaration.path);
	for (const auto &candidate : project)
	{
		const auto &source = index(candidate);
		const bool mentions_name = source.identifiers.contains(value.name);
		if (!mentions_name && !source.imports && candidate != uri)
			continue;
		const auto &checked = analyze(candidate);
		if (!checked.complete && (mentions_name || checked.dependencies.contains(declaration_path)))
			result.complete = false;
		if (candidate != uri)
			collect(checked);
	}
	return result;
}

std::string xl::workspace::references(std::string_view uri, const document &doc, std::size_t offset,
	bool include_declaration, bool highlights)
{
	const auto value = resolve(uri, doc, offset);
	if (!value)
		return "[]";
	const auto project = highlights || value->local ? std::vector<std::string>{} : project_sources();
	const auto found = find_references(uri, *value, project);
	const auto current = identity(uri);
	std::vector<std::string> results;
	for (const auto &origin : found.sites)
		if ((include_declaration || origin != value->declaration) && (!highlights || origin.path == current))
			if (const auto document = from_path(origin.path))
			{
				const auto extent = document->doc->extent_at(origin.line, origin.column);
				if (document->doc->source.slice(extent) != value->name)
					continue;
				results.push_back(highlights ? std::format(R"({{"range":{},"kind":1}})", document->doc->source.range(extent)) :
					document->doc->location(document->uri, extent));
			}
	return json_array(results);
}

std::string xl::workspace::rename(std::string_view uri, const document &doc, std::size_t offset, const std::optional<std::string> &name)
{
	const auto &checked = analyze(uri);
	const auto value = resolve(uri, doc, offset);
	const auto path = identity(uri);
	if (!checked.complete || !value || !_opened.contains(uri))
		return "null";
	if (name)
	{
		const auto tokens = x::scanner().tokens("", *name);
		if (tokens.size() != 2 || !tokens.front().is_identifier() || tokens.front().value() != *name)
			throw x::json_error("newName must be an xlang identifier");
	}
	if (!value->local)
		return rename_project(uri, doc, offset, *value, name);
	if (value->declaration.path != path)
		return "null";
	if (name)
	{
		if (*name == value->name)
			return R"({"changes":{}})";
		if (std::ranges::any_of(doc.tokens, [&](const auto &token) { return interpolation_mentions(token, *name); }))
			throw x::json_error("newName already appears in this document");
	}
	std::vector<std::string> edits;
	for (std::size_t i = 0; i < doc.tokens.size(); ++i)
	{
		const auto &token = doc.tokens[i];
		if (token.is(x::token_t::interpolated_string) && interpolation_mentions(token, value->name))
			return "null";
		if (!token.is_identifier() || doc.spelling(i) != value->name)
			continue;
		const site origin{path, token.line(), token.column()};
		const auto resolved = checked.references.find(origin);
		if (resolved == checked.references.end() || !resolved->second)
			return "null";
		if (name && resolved->second->declaration == value->declaration)
			edits.push_back(std::format(R"({{"range":{},"newText":{}}})", doc.source.range(doc.spans[i]), x::quote_json(*name)));
	}
	if (!name)
		return std::format(R"({{"range":{},"placeholder":{}}})", doc.source.range(doc.spans[*doc.token_at(offset)]), x::quote_json(value->name));
	return std::format(R"({{"changes":{{{}:{}}}}})", x::quote_json(uri), json_array(edits));
}

std::string xl::workspace::rename_project(std::string_view uri, const document &doc, std::size_t offset,
	const target &value, const std::optional<std::string> &name)
{
	const auto project = project_sources();
	const auto declaration = from_path(value.declaration.path);
	if (!declaration || !file_path(declaration->uri) || std::ranges::find(project, declaration->uri) == project.end() ||
		(value.function && value.name == "main"))
		return "null";
	const auto extent = declaration->doc->extent_at(value.declaration.line, value.declaration.column);
	const auto *symbol = unique_declaration(declaration->doc->symbols, extent.begin);
	if (!symbol || symbol->name != value.name || !project_rename_kind(symbol->kind))
		return "null";

	const auto references = find_references(uri, value, project);
	if (!references.complete)
		return "null";
	std::map<std::string, std::string, std::less<>> editable;
	for (const auto &candidate : project)
		editable.emplace(identity(candidate), candidate);
	std::map<std::string, std::vector<span>, std::less<>> occurrences;
	for (const auto &origin : references.sites)
	{
		const auto file = editable.find(origin.path);
		if (file == editable.end())
			return "null";
		const auto source = get(file->second);
		if (!source)
			return "null";
		const auto extent = source->extent_at(origin.line, origin.column);
		if (source->source.slice(extent) != value.name)
			return "null";
		occurrences[file->second].push_back(extent);
	}
	for (const auto &candidate : project)
	{
		if (!index(candidate).identifiers.contains(value.name))
			continue;
		const auto source = get(candidate);
		if (!source)
			return "null";
		const auto &checked = analyze(candidate);
		const auto path = identity(candidate);
		for (std::size_t i = 0; i < source->tokens.size(); ++i)
		{
			const auto &token = source->tokens[i];
			if (!interpolation_mentions(token, value.name))
				continue;
			if (!token.is_identifier())
				return "null";
			const site origin{path, token.line(), token.column()};
			if (origin == value.declaration)
				continue;
			const auto resolved = checked.references.find(origin);
			if (resolved != checked.references.end() ? !resolved->second :
				!declared_symbol(source->symbols, source->spans[i].begin))
				return "null";
		}
	}
	if (!occurrences.contains(uri))
		return "null";
	if (!name)
		return std::format(R"({{"range":{},"placeholder":{}}})",
			doc.source.range(doc.spans[*doc.token_at(offset)]), x::quote_json(value.name));
	if (*name == value.name)
		return R"({"changes":{}})";

	std::vector<std::string> changes;
	for (const auto &[file, ranges] : occurrences)
	{
		if (index(file).identifiers.contains(*name))
			throw x::json_error("newName already appears in an affected document");
		const auto source = get(file);
		std::vector<std::string> edits;
		for (const auto &range : ranges)
			edits.push_back(std::format(R"({{"range":{},"newText":{}}})",
				source->source.range(range), x::quote_json(*name)));
		changes.push_back(std::format("{}:{}", x::quote_json(file), json_array(edits)));
	}
	auto result = json_array(changes);
	result.front() = '{';
	result.back() = '}';
	return std::format(R"({{"changes":{}}})", result);
}

std::string xl::workspace::diagnostics(std::string_view uri)
{
	std::vector<std::string> items;
	if (const auto doc = get(uri))
		for (const auto &issue : analyze(uri).diagnostics)
			items.push_back(std::format(R"({{"range":{},"severity":1,"source":"xl","code":{},"message":{}}})",
				doc->source.range(issue.extent), x::quote_json(issue.code), x::quote_json(issue.message)));
	return json_array(items);
}

std::vector<std::string> xl::workspace::project_sources()
{
	std::vector<std::string> results;
	for (const auto &[uri, doc] : _opened)
		if (const auto path = _path(uri); !path || _uris.at(*path) == uri)
			results.push_back(uri);
	if (!_project_paths)
	{
		_project_paths.emplace();
		for (const auto &[uri, root] : folders)
		{
			std::error_code error;
			std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, error), end;
			for (; !error && it != end; it.increment(error))
			{
				const auto &path = it->path();
				if (ignored_project_entry(path.filename()))
				{
					it.disable_recursion_pending();
					continue;
				}
				std::error_code status;
				if (workspace_file(path) && it->is_regular_file(status) && !it->is_symlink(status))
					_project_paths->insert(path);
			}
		}
	}
	for (const auto &path : *_project_paths)
		if (!_uris.contains(path))
			results.push_back(file_uri(path));
	return results;
}

const xl::workspace::source_index &xl::workspace::index(std::string_view uri)
{
	if (const auto found = _source_index.find(uri); found != _source_index.end())
		return found->second;
	source_index result;
	if (const auto doc = get(uri))
		for (const auto &token : doc->tokens)
		{
			collect_identifiers(token, result.identifiers);
			result.imports |= token.is(x::keyword_t::import_);
		}
	return _source_index.emplace(uri, std::move(result)).first->second;
}

std::string xl::workspace::symbols(std::string_view query)
{
	const auto filter = lowercase(query);
	std::vector<std::string> results;
	for (const auto &uri : project_sources())
	{
		if (results.size() >= 256)
			break;
		if (const auto doc = get(uri))
			workspace_symbols(results, *doc, uri, doc->symbols, filter);
	}
	return json_array(results);
}
