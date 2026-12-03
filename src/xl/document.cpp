#include "document.h"

#include <algorithm>
#include <format>

#include "common/tool_json.h"
#include "frontend/parser.h"

namespace
{
	std::size_t scalar_size(std::string_view text)
	{
		const auto lead = static_cast<unsigned char>(text.front());
		const std::size_t size = lead >= 0xf0 && lead <= 0xf4 ? 4 : lead >= 0xe0 && lead <= 0xef ? 3 : lead >= 0xc2 && lead <= 0xdf ? 2 : 1;
		if (size == 1 || size > text.size())
			return 1;
		const auto second = static_cast<unsigned char>(text[1]);
		if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second >= 0xa0) ||
			(lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second >= 0x90))
			return 1;
		for (std::size_t i = 1; i < size; ++i)
			if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80)
				return 1;
		return size;
	}

	using symbols = std::vector<xl::symbol>;

	void add_symbol(const xl::document &doc, const x::ast_node &node, symbols &items, int parent_kind = 0);

	template<typename T>
	void add_symbols(const xl::document &doc, const std::vector<std::shared_ptr<T>> &nodes, symbols &items, int parent_kind)
	{
		for (const auto &node : nodes)
			add_symbol(doc, *node, items, parent_kind);
	}

	void add_symbol(const xl::document &doc, const x::ast_node &node, symbols &items, int parent_kind)
	{
		using namespace x;
		xl::symbol item{};
		const auto *syntax = &node;
		if (const auto *generic = dynamic_cast<const template_declaration *>(&node))
		{
			if (generic->function)
				syntax = generic->function.get();
			else if (generic->nominal)
				syntax = generic->nominal.get();
			else
			{
				item.name = generic->name;
				item.kind = 5;
				add_symbols(doc, generic->members, item.children, item.kind);
			}
		}
		const auto *function = dynamic_cast<const function_declaration *>(syntax);
		if (function)
		{
			item.name = function->name;
			item.kind = function->is_constructor ? 9 : function->ast_type() == astnode_t::operator_declaration ? 25 :
				parent_kind == 5 || parent_kind == 11 ? 6 : 12;
		}
		else if (const auto *value = dynamic_cast<const namespace_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = 3;
			add_symbols(doc, value->members, item.children, item.kind);
		}
		else if (const auto *value = dynamic_cast<const class_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = 5;
			add_symbols(doc, value->members, item.children, item.kind);
		}
		else if (const auto *value = dynamic_cast<const interface_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = 11;
			add_symbols(doc, value->members, item.children, item.kind);
		}
		else if (const auto *value = dynamic_cast<const struct_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = 23;
			add_symbols(doc, value->variables, item.children, item.kind);
		}
		else if (const auto *value = dynamic_cast<const enum_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = 10;
			add_symbols(doc, value->values, item.children, item.kind);
		}
		else if (const auto *value = dynamic_cast<const enumvalue_node *>(syntax))
		{
			item.name = value->name;
			item.kind = 22;
		}
		else if (const auto *value = dynamic_cast<const variable_declaration *>(syntax))
		{
			item.name = value->name;
			item.kind = parent_kind == 5 || parent_kind == 23 ? 8 : value->is_const ? 14 : 13;
		}
		else if (const auto *value = dynamic_cast<const using_node *>(syntax))
		{
			item.name = value->name;
			item.kind = 26;
		}
		if (item.name.empty())
			return;

		const auto *declaration = dynamic_cast<const x::declaration *>(&node);
		const auto start = declaration && declaration->start_line ? doc.extent_at(declaration->start_line, declaration->start_column).begin :
			doc.extent_at(node.line(), node.column()).begin;
		const auto end = declaration && declaration->end_line ? doc.extent_at(declaration->end_line, declaration->end_column).end : start;
	const auto *named = dynamic_cast<const x::declaration *>(syntax);
	const auto name_start = named && named->name_line ? doc.extent_at(named->name_line, named->name_column).begin :
			doc.extent_at(syntax->line(), syntax->column()).begin;
		auto name = doc.token_starting_at(name_start);
	const auto spelling = item.kind == 25 ? std::string_view("operator") : std::string_view(item.name);
	while (name < doc.tokens.size() && doc.spans[name].begin <= std::max(end, name_start) && doc.spelling(name) != spelling)
			++name;
		if (name == doc.tokens.size() || doc.spans[name].begin > std::max(end, name_start))
			return;
		item.name_span = doc.spans[name];
		item.extent = {start, std::max(end, item.name_span.end)};
		item.exported = declaration && declaration->access_modifier == access_modifier_t::public_;
		if (function)
		{
			const auto stop = function->body ? doc.extent_at(function->body->line(), function->body->column()).begin : item.extent.end;
			auto header_end = item.name_span.end;
			for (auto index = name + 1; index < doc.tokens.size() && doc.spans[index].begin < stop; ++index)
				if (!doc.tokens[index].is_comment() && !doc.tokens[index].is(operator_t::semicolon_))
					header_end = doc.spans[index].end;
			item.detail = doc.source.slice({item.name_span.begin, header_end});
			for (const auto &parameter : function->parameters)
				item.parameters.push_back(parameter->name);
		}
		items.push_back(std::move(item));
	}
}

xl::source_text::source_text(std::string text) : _text(std::move(text)), _lines{0}
{
	const auto input = std::string_view(_text);
	std::size_t extra = 0;
	for (std::size_t i = 0; i < input.size();)
	{
		if (input[i] == '\n' || (input[i] == '\r' && (i + 1 == input.size() || input[i + 1] != '\n')))
			_lines.push_back(i + 1);
		const auto width = scalar_size(input.substr(i));
		i += width;
		if (width > 1)
		{
			extra += width - (width == 4 ? 2 : 1);
			_corrections.push_back({i, extra});
		}
	}
}

std::size_t xl::source_text::bom_size() const
{
	return _text.starts_with("\xef\xbb\xbf") ? 3 : 0;
}

std::size_t xl::source_text::line_end(std::size_t line) const
{
	if (line + 1 == lines())
		return _text.size();
	const auto newline = _lines[line + 1] - 1;
	return _text[newline] == '\n' && newline > _lines[line] && _text[newline - 1] == '\r' ? newline - 1 : newline;
}

std::optional<std::size_t> xl::source_text::offset(position value) const
{
	if (value.line >= lines())
		return {};
	auto index = _lines[value.line];
	const auto end = line_end(value.line);
	for (std::size_t units = 0; index < end && units < value.character;)
	{
		const auto width = scalar_size(std::string_view(_text).substr(index, end - index));
		units += width == 4 ? 2 : 1;
		if (units > value.character)
			return {};
		index += width;
	}
	return index;
}

std::size_t xl::source_text::compiler_offset(std::size_t line, std::size_t column) const
{
	line = std::clamp<std::size_t>(line, 1, lines()) - 1;
	auto index = _lines[line] + (line == 0 ? bom_size() : 0);
	const auto end = line_end(line);
	for (std::size_t scalar = 1; scalar < column && index < end; ++scalar)
		index += scalar_size(std::string_view(_text).substr(index, end - index));
	return index;
}

xl::position xl::source_text::position_at(std::size_t offset) const
{
	offset = std::min(offset, _text.size());
	const auto line = static_cast<std::size_t>(std::ranges::upper_bound(_lines, offset) - _lines.begin() - 1);
	return {line, utf16_offset(std::min(offset, line_end(line))) - utf16_offset(_lines[line])};
}

std::size_t xl::source_text::utf16_offset(std::size_t offset) const
{
	const auto after = std::ranges::upper_bound(_corrections, offset, {}, &correction::offset);
	return offset - (after == _corrections.begin() ? 0 : (after - 1)->extra_bytes);
}

std::string xl::source_text::range(span extent) const
{
	const auto start = position_at(extent.begin);
	const auto end = position_at(extent.end);
	return std::format(R"({{"start":{{"line":{},"character":{}}},"end":{{"line":{},"character":{}}}}})",
		start.line, start.character, end.line, end.character);
}

std::size_t xl::source_text::utf16_length(std::string_view text)
{
	std::size_t units = 0;
	while (!text.empty())
	{
		const auto width = scalar_size(text);
		text.remove_prefix(width);
		units += width == 4 ? 2 : 1;
	}
	return units;
}

xl::document::document(std::string_view path, std::int64_t version, std::string text)
	: version(version), source(std::move(text))
{
	const auto bom = source.bom_size();
	tokens = x::scanner().tokens(path, std::string_view(source.text()).substr(bom), &spans);
	closing_tokens.resize(tokens.size(), tokens.size());
	std::vector<std::size_t> openings;
	std::vector<x::token> syntax;
	for (std::size_t i = 0; i < tokens.size(); ++i)
	{
		spans[i].begin += bom;
		spans[i].end += bom;
		const auto &token = tokens[i];
		if (token.is(x::token_t::unknown) && diagnostics.size() < 100)
			diagnostics.push_back({spans[i], "scan", token.value()});
		if (!token.is_comment())
			syntax.push_back(token);
		if (!token.is_operator())
			continue;
		const auto text = spelling(i);
		if (text == "(" || text == "[" || text == "{")
			openings.push_back(i);
		else if (!openings.empty())
		{
			const auto left = spelling(openings.back());
			if ((left == "(" && text == ")") || (left == "[" && text == "]") || (left == "{" && text == "}"))
			{
				closing_tokens[openings.back()] = i;
				openings.pop_back();
			}
		}
	}
	const bool scanned = diagnostics.empty();
	x::parser parser([&](const x::token &token, std::string_view message) {
		if (scanned && diagnostics.size() < 100)
			diagnostics.push_back({extent_at(token.line(), token.column()), "parse", std::string(message)});
	});
	program = std::dynamic_pointer_cast<x::program_node>(parser.parse(syntax, true));
	if (program)
		add_symbols(*this, program->nodes, symbols, 0);
}

std::optional<std::size_t> xl::document::token_at(std::size_t offset) const
{
	const auto after = std::ranges::upper_bound(spans, offset, {}, &span::begin);
	if (after == spans.begin() || offset >= (after - 1)->end)
		return {};
	return static_cast<std::size_t>(after - spans.begin() - 1);
}

std::size_t xl::document::token_starting_at(std::size_t offset) const
{
	return std::ranges::lower_bound(spans, offset, {}, &span::begin) - spans.begin();
}

xl::span xl::document::extent_at(std::size_t line, std::size_t column) const
{
	const auto offset = source.compiler_offset(line, column);
	if (const auto token = token_at(offset))
		return spans[*token];
	return {offset, offset};
}

std::string xl::document::location(std::string_view uri, span extent) const
{
	return std::format(R"({{"uri":{},"range":{}}})", x::quote_json(uri), source.range(extent));
}

std::string xl::json_array(const std::vector<std::string> &items)
{
	std::string result = "[";
	for (const auto &item : items)
	{
		if (result.size() > 1)
			result += ',';
		result += item;
	}
	return result + ']';
}
