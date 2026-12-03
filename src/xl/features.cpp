#include "features.h"

#include <algorithm>
#include <format>
#include <set>

#include "common/ast_node.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "common/tool_json.h"
#include "formatter.h"

namespace
{
	using namespace xl;
	using x::quote_json;

	bool contains(span extent, std::size_t offset)
	{
		return extent.begin <= offset && offset < extent.end;
	}

	bool function_kind(int kind)
	{
		return kind == 6 || kind == 9 || kind == 12 || kind == 25;
	}

	void append_symbols(std::vector<std::string> &items, const document &doc, std::string_view uri,
		const std::vector<symbol> &symbols, bool hierarchical, std::string_view parent = {})
	{
		for (const auto &item : symbols)
		{
			if (hierarchical)
			{
				std::vector<std::string> children;
				append_symbols(children, doc, uri, item.children, true);
				items.push_back(std::format(R"({{"name":{},"kind":{},"detail":{},"range":{},"selectionRange":{},"children":{}}})",
					quote_json(item.name), item.kind, quote_json(item.detail), doc.source.range(item.extent),
					doc.source.range(item.name_span), json_array(children)));
			}
			else
			{
				items.push_back(std::format(R"({{"name":{},"kind":{},"location":{},"containerName":{}}})",
					quote_json(item.name), item.kind, doc.location(uri, item.name_span), quote_json(parent)));
				append_symbols(items, doc, uri, item.children, false, item.name);
			}
		}
	}

	std::size_t previous_token(const document &doc, std::size_t index)
	{
		while (index > 0)
		{
			--index;
			if (!doc.tokens[index].is_comment())
				return index;
		}
		return doc.tokens.size();
	}

	std::size_t name_start(const document &doc, std::size_t last)
	{
		while (last < doc.tokens.size() && doc.tokens[last].is_identifier())
		{
			const auto dot = previous_token(doc, last);
			if (dot == doc.tokens.size() || doc.spelling(dot) != ".")
				break;
			const auto name = previous_token(doc, dot);
			if (name == doc.tokens.size() || !doc.tokens[name].is_identifier())
				break;
			last = name;
		}
		return last;
	}

	std::string qualified_name(const document &doc, std::size_t last)
	{
		if (last == doc.tokens.size())
			return {};
		std::string result;
		for (auto index = name_start(doc, last); index <= last; ++index)
			if (!doc.tokens[index].is_comment())
				result += doc.spelling(index);
		return result;
	}

	struct scope_symbols
	{
		std::shared_ptr<const document> imported;
		const std::vector<symbol> *items;
		bool exported_only = false;
	};

	std::optional<std::string> import_uri(workspace &project, std::string_view uri, const x::import_node &import)
	try
	{
		if (import.source.starts_with("https://") || import.source.starts_with("http://"))
			return import.source;
		if (import.import_type != x::import_t::source_ && import.import_type != x::import_t::module_)
			return {};
		if (import.source.starts_with("std."))
		{
			const auto &imports = project.analyze(uri).imports;
			if (const auto found = imports.find(import.alias); found != imports.end())
				return file_uri(found->second);
			return {};
		}
		if (import.source.find('\0') != std::string::npos || import.source.find("://") != std::string::npos)
			return {};
		const auto root = file_path(uri);
		if (!root)
			return {};
		const auto relative = import.import_type == x::import_t::module_ ? x::relative_module_path(import.source) : x::utf8_path(import.source);
		if (relative.has_root_path() || (import.import_type == x::import_t::source_ && relative.extension() != ".x"))
			return {};
		return file_uri((root->parent_path() / relative).lexically_normal());
	}
	catch (const std::runtime_error &)
	{
		return {};
	}

	scope_symbols members(workspace &project, const document &doc, std::string_view uri, std::string_view chain)
	{
		scope_symbols result{{}, &doc.symbols};
		if (chain.empty())
			return result;
		while (!chain.empty())
		{
			const auto dot = chain.find('.');
			const auto name = chain.substr(0, dot);
			const auto item = std::ranges::find(*result.items, name, &symbol::name);
			if (item != result.items->end() && (!result.exported_only || item->kind == 3 || item->exported))
				result.items = &item->children;
			else if (result.items == &doc.symbols && doc.program)
			{
				for (const auto &node : doc.program->nodes)
					if (const auto *import = dynamic_cast<const x::import_node *>(node.get()); import && import->alias == name)
						if (const auto path = import_uri(project, uri, *import); path && path->starts_with("file://"))
							result.imported = project.get(*path);
				if (!result.imported)
					return {};
				result.items = &result.imported->symbols;
				result.exported_only = true;
			}
			else
				return {};
			if (dot == std::string_view::npos)
				break;
			chain.remove_prefix(dot + 1);
		}
		return result;
	}

	const symbol *enclosing_function(const std::vector<symbol> &symbols, std::size_t offset)
	{
		for (const auto &item : symbols)
			if (contains(item.extent, offset))
			{
				if (function_kind(item.kind))
					return &item;
				if (const auto *nested = enclosing_function(item.children, offset))
					return nested;
			}
		return nullptr;
	}

	int completion_kind(int symbol_kind)
	{
		switch (symbol_kind)
		{
		case 3: return 9;
		case 5: return 7;
		case 6: return 2;
		case 8: return 5;
		case 9: return 4;
		case 10: return 13;
		case 11: return 8;
		case 12: return 3;
		case 14: return 21;
		case 22: return 20;
		case 23: return 22;
		case 25: return 24;
		case 26: return 25;
		default: return 6;
		}
	}

	int semantic_kind(int symbol_kind)
	{
		switch (symbol_kind)
		{
		case 3: return 0;
		case 5: return 2;
		case 10: return 3;
		case 11: return 4;
		case 23: return 5;
		case 8: return 9;
		case 22: return 10;
		case 12: return 11;
		case 6: case 9: case 25: return 12;
		case 26: return 1;
		default: return 8;
		}
	}
	void signature(std::vector<std::string> &items, std::string_view label, const std::vector<std::string> &params)
	{
		std::vector<std::string> parameters;
		for (const auto &param : params)
			parameters.push_back(std::format(R"({{"label":{}}})", quote_json(param)));
		items.push_back(std::format(R"({{"label":{},"parameters":{}}})", quote_json(label), json_array(parameters)));
	}
}

std::string xl::document_symbols(const document &doc, std::string_view uri, bool hierarchical)
{
	std::vector<std::string> items;
	append_symbols(items, doc, uri, doc.symbols, hierarchical);
	return json_array(items);
}

std::string xl::hover(workspace &project, const document &doc, std::string_view uri, std::size_t offset)
{
	if (const auto value = project.resolve(uri, doc, offset))
		return std::format(R"({{"contents":{{"language":"xlang","value":{}}},"range":{}}})",
			quote_json(value->detail), doc.source.range(doc.spans[*doc.token_at(offset)]));
	return "null";
}

std::string xl::completion(workspace &project, const document &doc, std::string_view uri, std::size_t offset)
{
	const auto hit = doc.token_at(offset);
	if (hit && (doc.tokens[*hit].is_comment() || doc.tokens[*hit].is_string() || doc.tokens[*hit].is(x::token_t::interpolated_string)))
		return R"({"isIncomplete":false,"items":[]})";
	auto start = offset;
	const auto text = std::string_view(doc.source.text());
	while (start > 0)
	{
		const char ch = text[start - 1];
		if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_'))
			break;
		--start;
	}
	const auto prefix = text.substr(start, offset - start);
	const auto before = previous_token(doc, doc.token_starting_at(start));
	const bool dotted = before != doc.tokens.size() && doc.spelling(before) == ".";
	const auto chain = dotted ? qualified_name(doc, previous_token(doc, before)) : std::string{};
	std::vector<std::string> items;
	std::set<std::string, std::less<>> seen;
	bool incomplete = false;
	const auto add = [&](std::string_view name, int kind, std::string_view detail = {}) {
		if (!name.starts_with(prefix) || seen.contains(name))
			return;
		if (items.size() == 256)
		{
			incomplete = true;
			return;
		}
		seen.emplace(name);
		items.push_back(std::format(R"({{"label":{},"kind":{},"detail":{}}})", quote_json(name), kind, quote_json(detail)));
	};
	if (!dotted)
	{
		const auto *function = enclosing_function(doc.symbols, offset == 0 ? 0 : offset - 1);
		if (function)
		{
			std::vector<std::vector<std::string_view>> scopes;
			for (auto i = doc.token_starting_at(function->name_span.begin); i < doc.tokens.size() && doc.spans[i].begin < start; ++i)
			{
				if (doc.spelling(i) == "{")
					scopes.emplace_back();
				else if (doc.spelling(i) == "}" && !scopes.empty())
					scopes.pop_back();
				else if (!scopes.empty() && doc.tokens[i].is(x::keyword_t::var_))
				{
					auto name = i + 1;
					while (name < doc.tokens.size() && (doc.tokens[name].is_comment() || doc.tokens[name].is(x::keyword_t::const_)))
						++name;
					if (name < doc.tokens.size() && doc.spans[name].end < start && doc.tokens[name].is_identifier())
						scopes.back().push_back(doc.spelling(name));
				}
			}
			for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope)
				for (const auto local : *scope)
					add(local, 6);
			for (const auto &parameter : function->parameters)
				add(parameter, 6);
		}
		if (doc.program)
			for (const auto &node : doc.program->nodes)
				if (const auto *import = dynamic_cast<const x::import_node *>(node.get()); import && !import->alias.empty())
					add(import->alias, 9, import->source);
	}
	if (!dotted || !chain.empty())
	{
		const auto scope = members(project, doc, uri, chain);
		if (scope.items)
			for (const auto &item : *scope.items)
				if (!scope.exported_only || item.exported || item.kind == 3)
					add(item.name, completion_kind(item.kind), item.detail);
	}
	if (!dotted)
	{
		// Keep the keyword inventory tied to the scanner used by the compiler.
		static const auto words = x::scanner().tokens("", "as if else do while for foreach switch case break continue await yield defer "
			"tuple new this base cast throw try catch finally sizeof return null true false void bool byte int8 int16 int32 int64 "
			"uint8 uint16 uint32 uint64 float16 float32 float64 string object var func enum class using import template interface "
			"namespace public private protected async const final static virtual override operator thread_local match struct cptr "
			"abstract construct generator in is default function");
		for (const auto &keyword : words)
			if (keyword.is_keyword() || keyword.is_identifier())
				add(keyword.value(), 14);
	}
	return std::format(R"({{"isIncomplete":{},"items":{}}})", incomplete, json_array(items));
}

std::string xl::signature_help(workspace &project, const document &doc, std::string_view uri, std::size_t offset)
{
	const auto at = doc.token_at(offset);
	if (at && (doc.tokens[*at].is_comment() || doc.tokens[*at].is_string() || doc.tokens[*at].is(x::token_t::interpolated_string)))
		return "null";
	std::vector<std::pair<std::size_t, std::size_t>> nesting;
	for (std::size_t index = 0; index < doc.tokens.size() && doc.spans[index].begin < offset; ++index)
	{
		const auto text = doc.spelling(index);
		if (text == "(" || text == "[" || text == "{")
			nesting.emplace_back(index, 0);
		else if (!nesting.empty() && doc.closing_tokens[nesting.back().first] == index)
			nesting.pop_back();
		else if (!nesting.empty() && text == ",")
			++nesting.back().second;
	}
	for (auto frame = nesting.rbegin(); frame != nesting.rend(); ++frame)
	{
		if (doc.spelling(frame->first) != "(")
			continue;
		const auto last = previous_token(doc, frame->first);
		if (last == doc.tokens.size() || !doc.tokens[last].is_identifier() || declared_symbol(doc.symbols, doc.spans[last].begin))
			continue;
		std::vector<std::string> signatures;
		std::size_t count = 0;
		if (const auto resolved = project.resolve(uri, doc, doc.spans[last].begin); resolved && resolved->function)
		{
			count = resolved->parameters.size();
			signature(signatures, resolved->detail, resolved->parameters);
		}
		else
		{
			const auto qualified = qualified_name(doc, last);
			const auto dot = qualified.rfind('.');
			const auto scope = members(project, doc, uri, dot == std::string::npos ? "" : std::string_view(qualified).substr(0, dot));
			if (scope.items)
				for (const auto &candidate : *scope.items)
					if (function_kind(candidate.kind) && candidate.name == doc.spelling(last) && (!scope.exported_only || candidate.exported))
					{
						if (signatures.empty())
							count = candidate.parameters.size();
						signature(signatures, candidate.detail, candidate.parameters);
					}
		}
		if (!signatures.empty())
			return std::format(R"({{"signatures":{},"activeSignature":0,"activeParameter":{}}})", json_array(signatures),
				count ? std::min(frame->second, count - 1) : 0);
	}
	return "null";
}

std::string xl::folding_ranges(const document &doc, bool line_only, std::size_t limit)
{
	std::vector<std::string> items;
	std::set<std::pair<std::size_t, std::size_t>> lines;
	const auto add = [&](span extent, std::string_view kind) {
		const auto start = doc.source.position_at(extent.begin);
		auto end = doc.source.position_at(extent.end);
	if (line_only && end.line > start.line && doc.source.slice({*doc.source.offset({end.line, 0}), extent.end}).find_first_not_of(" \t") == std::string_view::npos)
		--end.line;
		if (start.line >= end.line || items.size() >= limit || (line_only && !lines.emplace(start.line, end.line).second))
			return;
		auto item = std::format(R"({{"startLine":{},"endLine":{})", start.line, end.line);
		if (!line_only)
			item += std::format(R"(,"startCharacter":{},"endCharacter":{})", start.character, end.character);
		if (!kind.empty())
			item += ",\"kind\":" + quote_json(kind);
		items.push_back(item + '}');
	};
	for (std::size_t i = 0; i < doc.tokens.size() && items.size() < limit; ++i)
	{
		if (doc.closing_tokens[i] != doc.tokens.size())
			add({doc.spans[i].end, doc.spans[doc.closing_tokens[i]].begin}, "");
		else if (doc.tokens[i].is_comment())
			add(doc.spans[i], "comment");
	}
	return json_array(items);
}

std::string xl::selection_ranges(const document &doc, const std::vector<std::size_t> &offsets)
{
	std::vector<std::string> items;
	for (const auto offset : offsets)
	{
		std::vector<span> spans{{0, doc.source.text().size()}};
		for (std::size_t i = 0; i < doc.tokens.size() && doc.spans[i].begin <= offset; ++i)
			if (const auto close = doc.closing_tokens[i]; close != doc.tokens.size())
			{
				const span group{doc.spans[i].begin, doc.spans[close].end};
				if (contains(group, offset) && (spans.back().begin != group.begin || spans.back().end != group.end))
					spans.push_back(group);
			}
		const auto hit = doc.token_at(offset);
		const auto leaf = hit ? doc.spans[*hit] : span{offset, offset};
		if (spans.back().begin != leaf.begin || spans.back().end != leaf.end)
			spans.push_back(leaf);
		std::string tree;
		for (auto extent = spans.rbegin(); extent != spans.rend(); ++extent)
		{
			if (!tree.empty())
				tree += ",\"parent\":";
			tree += std::format(R"({{"range":{})", doc.source.range(*extent));
		}
		tree.append(spans.size(), '}');
		items.push_back(std::move(tree));
	}
	return json_array(items);
}

std::string xl::document_links(workspace &project, const document &doc, std::string_view uri)
{
	std::vector<std::string> items;
	if (doc.program)
		for (const auto &node : doc.program->nodes)
			if (const auto *import = dynamic_cast<const x::import_node *>(node.get()))
				if (const auto target = import_uri(project, uri, *import))
				{
					auto index = doc.token_starting_at(doc.extent_at(import->line(), import->column()).begin) + 1;
					while (index < doc.tokens.size() && doc.tokens[index].is_comment())
						++index;
					if (index < doc.tokens.size() && doc.tokens[index].is_string())
						items.push_back(std::format(R"({{"range":{},"target":{}}})", doc.source.range(doc.spans[index]), quote_json(*target)));
				}
	return json_array(items);
}

std::string xl::semantic_tokens(workspace &project, const document &doc, std::string_view uri, span extent)
{
	std::string data;
	position previous{0, 0};
	const auto &observed = project.analyze(uri).references;
	const auto path = project.identity(uri);
	for (std::size_t i = 0; i < doc.tokens.size(); ++i)
	{
		const auto &token = doc.tokens[i];
		const auto &bounds = doc.spans[i];
		if (bounds.end <= extent.begin || bounds.begin >= extent.end)
			continue;
		int kind = -1;
		int modifiers = 0;
		if (token.is_keyword()) kind = 13;
		else if (token.is_comment()) kind = 14;
		else if (token.is_string() || token.is(x::token_t::interpolated_string)) kind = 15;
		else if (token.is_number()) kind = 16;
		else if (token.is_operator()) kind = 17;
		else if (token.is_identifier())
		{
			if (const auto *declaration = declared_symbol(doc.symbols, bounds.begin))
			{
				kind = semantic_kind(declaration->kind);
				modifiers = declaration->kind == 14 ? 3 : 1;
			}
			else if (const auto found = observed.find({path, token.line(), token.column()}); found != observed.end() && found->second)
			{
				const auto &value = *found->second;
				kind = value.function ? 11 : value.nominal ? 1 : value.parameter ? 7 : 8;
				if (value.declaration == found->first)
					modifiers = 1;
			}
		}
		if (kind < 0)
			continue;
		const auto last = doc.source.position_at(bounds.end).line;
		auto start = doc.source.position_at(bounds.begin);
		for (auto line = start.line; line <= last; ++line, start = {line, 0})
		{
			const auto end = doc.source.position_at(std::min(bounds.end, doc.source.line_end(line)));
			if (end.character <= start.character)
				continue;
			if (!data.empty())
				data += ',';
			data += std::format("{},{},{},{},{}", start.line - previous.line,
				start.line == previous.line ? start.character - previous.character : start.character,
				end.character - start.character, kind, modifiers);
			previous = start;
		}
	}
	return std::format(R"({{"data":[{}]}})", data);
}

std::string xl::format_document(const document &doc, std::string_view uri, std::string_view indentation, std::optional<span> selection)
{
	if (std::ranges::any_of(doc.diagnostics, [](const auto &issue) { return issue.code == "scan"; }))
		return "[]";
	const auto &original = doc.source.text();
	const auto formatted = x::format_source(uri, original, indentation);
	if (formatted == original)
		return "[]";
	if (!selection)
		return std::format(R"([{{"range":{},"newText":{}}}])", doc.source.range({0, original.size()}), quote_json(formatted));
	const auto bom = doc.source.bom_size();
	const auto formatted_text = std::string_view(formatted).substr(bom);
	std::vector<x::token_span> spans;
	x::scanner scanner;
	scanner.tokens(uri, formatted_text, &spans);
	std::vector<std::string> edits;
	std::string updated;
	std::size_t copied = 0;
	std::size_t before = bom;
	std::size_t after = 0;
	for (std::size_t i = 0; i < spans.size(); ++i)
	{
		span gap{before, doc.spans[i].begin};
		auto previous = doc.source.slice(gap);
		auto replacement = formatted_text.substr(after, spans[i].begin - after);
		before = doc.spans[i].end;
		after = spans[i].end;
		if (previous == replacement)
			continue;
		auto prefix = static_cast<std::size_t>(std::ranges::mismatch(previous, replacement).in1 - previous.begin());
		if (prefix > 0 && previous[prefix - 1] == '\r' && (previous.substr(prefix).starts_with('\n') || replacement.substr(prefix).starts_with('\n')))
			--prefix;
		gap.begin += prefix;
		previous.remove_prefix(prefix);
		replacement.remove_prefix(prefix);
		auto suffix = static_cast<std::size_t>(std::ranges::mismatch(previous.rbegin(), previous.rend(), replacement.rbegin(), replacement.rend()).in1 - previous.rbegin());
		if (suffix > 0 && previous[previous.size() - suffix] == '\n' &&
			(previous.substr(0, previous.size() - suffix).ends_with('\r') || replacement.substr(0, replacement.size() - suffix).ends_with('\r')))
			--suffix;
		gap.end -= suffix;
		replacement.remove_suffix(suffix);
		if (gap.begin >= selection->begin && gap.begin < selection->end && gap.end <= selection->end)
		{
			edits.push_back(std::format(R"({{"range":{},"newText":{}}})", doc.source.range(gap), quote_json(replacement)));
			updated += doc.source.slice({copied, gap.begin});
			updated += replacement;
			copied = gap.end;
		}
	}
	if (edits.empty())
		return "[]";
	updated += doc.source.slice({copied, original.size()});
	// Check the edited selection together with its unchanged surroundings.
	const auto changed = std::string_view(updated).substr(bom);
	const auto tokens = scanner.tokens(uri, changed, &spans);
	if (tokens.size() != doc.tokens.size())
		return "[]";
	for (std::size_t i = 0; i < tokens.size(); ++i)
		if (tokens[i].type() != doc.tokens[i].type() || changed.substr(spans[i].begin, spans[i].end - spans[i].begin) != doc.spelling(i))
			return "[]";
	return json_array(edits);
}

std::string xl::inlay_hints(workspace &project, const document &doc, std::string_view uri, span extent)
{
	const auto &observed = project.analyze(uri).references;
	const auto path = project.identity(uri);
	std::vector<std::string> hints;
	for (auto i = doc.token_starting_at(extent.begin); i + 1 < doc.tokens.size() && doc.spans[i].end <= extent.end; ++i)
	{
		const auto &token = doc.tokens[i];
		if (!token.is_identifier())
			continue;
		const auto found = observed.find({path, token.line(), token.column()});
		if (found == observed.end() || !found->second)
			continue;
		const auto &value = *found->second;
		if (value.declaration != found->first || value.nominal || value.parameter || value.type_name.empty())
			continue;
		auto next = i + 1;
		while (doc.tokens[next].is_comment())
			++next;
		if (doc.spelling(next) != "=")
			continue;
		const auto place = doc.source.position_at(doc.spans[i].end);
		hints.push_back(std::format(R"({{"position":{{"line":{},"character":{}}},"kind":1,"label":{}}})",
			place.line, place.character, quote_json(": " + value.type_name)));
	}
	return json_array(hints);
}
