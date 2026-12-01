#include "navigation.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>

#include "common/hir_node.h"
#include "common/module_file.h"
#include "common/tool_json.h"
#include "frontend/hir_generation.h"
#include "frontend/scanner.h"
#include "frontend/source_module.h"

namespace
{
	std::size_t codepoint_bytes(unsigned char lead)
	{
		if (lead >= 0xf0 && lead <= 0xf4) return 4;
		if (lead >= 0xe0 && lead <= 0xef) return 3;
		if (lead >= 0xc2 && lead <= 0xdf) return 2;
		return 1;
	}

	unsigned hex_digit(char digit)
	{
		if (digit >= '0' && digit <= '9') return digit - '0';
		if (digit >= 'a' && digit <= 'f') return digit - 'a' + 10;
		if (digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
		return 16;
	}

	std::optional<std::filesystem::path> file_path(std::string_view uri)
	try
	{
		if (!uri.starts_with("file://"))
			return {};
		uri.remove_prefix(7);
		const auto slash = uri.find('/');
		if (slash == std::string_view::npos)
			return {};
		const auto host = uri.substr(0, slash);
		uri.remove_prefix(slash);
		std::string path;
		if (!host.empty() && host != "localhost")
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

	std::string file_uri(const std::filesystem::path &path)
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

	struct definition
	{
		std::string file;
		std::size_t line;
		std::size_t column;
		std::string name;

		bool operator==(const definition &) const = default;
	};
}

xl::source_text::source_text(std::string_view text) : _text(text)
{
	if (_text.starts_with("\xef\xbb\xbf"))
		_text.remove_prefix(3);
	_lines.push_back(0);
	for (std::size_t i = 0; i < _text.size(); ++i)
		if (_text[i] == '\n')
			_lines.push_back(i + 1);
}

std::string_view xl::source_text::line_text(std::size_t line) const
{
	const auto start = _lines.at(line);
	const auto end = line + 1 < _lines.size() ? _lines[line + 1] - 1 : _text.size();
	auto text = _text.substr(start, end - start);
	if (text.ends_with('\r'))
		text.remove_suffix(1);
	return text;
}

std::size_t xl::source_text::utf16_column(std::size_t line, std::size_t column) const
{
	const auto text = line_text(line);
	std::size_t units = 0;
	for (std::size_t scalar = 1, offset = 0; scalar < column && offset < text.size(); ++scalar)
	{
		const auto width = std::min(text.size() - offset, codepoint_bytes(text[offset]));
		offset += width;
		units += width == 4 ? 2 : 1;
	}
	return units;
}

std::size_t xl::source_text::scalar_width(std::size_t line, std::size_t column) const
{
	const auto text = line_text(line);
	std::size_t offset = 0;
	for (std::size_t scalar = 1; scalar < column && offset < text.size(); ++scalar)
		offset += std::min(text.size() - offset, codepoint_bytes(text[offset]));
	return offset == text.size() ? 0 : (codepoint_bytes(text[offset]) == 4 ? 2 : 1);
}

std::size_t xl::source_text::utf16_length(std::string_view text)
{
	std::size_t units = 0;
	for (std::size_t offset = 0; offset < text.size();)
	{
		const auto width = std::min(text.size() - offset, codepoint_bytes(text[offset]));
		offset += width;
		units += width == 4 ? 2 : 1;
	}
	return units;
}

std::string xl::find_definition(const open_documents &documents, std::string_view uri,
	std::size_t line, std::size_t character)
{
	const auto opened = documents.find(uri);
	const auto root = file_path(uri);
	if (!root || opened == documents.end())
		return "null";
	const source_text origin(opened->second.text);
	if (line >= origin.lines())
		return "null";

	x::scanner scanner;
	const auto tokens = scanner.tokens(uri, origin.view());
	const auto query = std::ranges::find_if(tokens, [&](const auto &token) {
		if (token.line() != line + 1 || !token.is_identifier())
			return false;
		const auto start = origin.utf16_column(line, token.column());
		return character >= start && character < start + source_text::utf16_length(token.value());
	});
	if (query == tokens.end())
		return "null";

	std::map<std::filesystem::path, open_documents::const_iterator> files;
	for (auto document = documents.begin(); document != documents.end(); ++document)
		if (const auto path = file_path(document->first))
			files.emplace(*path, document);
	const x::source_overlay overlay = [&](const auto &path) -> std::optional<std::string_view> {
		if (const auto found = files.find(path); found != files.end())
			return found->second->second.text;
		return {};
	};

	const auto root_text = root->generic_u8string();
	const std::string root_name(root_text.begin(), root_text.end());
	std::optional<definition> found;
	bool ambiguous = false;
	try
	{
		x::embedded_libraries embedded;
		const auto sources = x::load_source_modules(*root, root_name, embedded, nullptr, nullptr, false, nullptr, &overlay);
		if (!sources.empty())
		{
			x::generate_hir(sources, true, {}, root->parent_path(),
				[&](std::string_view path, std::size_t line, std::size_t column, const x::hir_function &target) {
					if (path != root_name || line != query->line() || column != query->column())
						return;
					definition candidate{target.source_path, target.name_line, target.name_column, std::string(target.name())};
					if (found && *found != candidate)
						ambiguous = true;
					else
						found = std::move(candidate);
				});
		}
	}
	catch (const std::runtime_error &)
	{
		// A definition found before an unrelated semantic error is still usable.
	}
	if (!found || ambiguous)
		return "null";

	try
	{
		const auto target_file = x::utf8_path(found->file);
		if (!target_file.is_absolute())
			return "null";
		const auto open_target = files.find(target_file);
		const auto target_uri = open_target == files.end() ? file_uri(target_file) : open_target->second->first;
		std::vector<std::byte> disk;
		std::string_view text;
		if (open_target == files.end())
		{
			disk = x::read_file(target_file);
			text = {disk.empty() ? "" : reinterpret_cast<const char *>(disk.data()), disk.size()};
		}
		else
			text = open_target->second->second.text;

		const source_text target(text);
		const auto target_line = found->line - 1;
		if (target_line >= target.lines())
			return "null";
		const auto start = target.utf16_column(target_line, found->column);
		const auto end = start + source_text::utf16_length(found->name);
		return std::format(R"({{"uri":{},"range":{{"start":{{"line":{},"character":{}}},"end":{{"line":{},"character":{}}}}}}})",
			x::quote_json(target_uri), target_line, start, target_line, end);
	}
	catch (const std::runtime_error &)
	{
		return "null";
	}
}
