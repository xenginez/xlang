#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "frontend/scanner.h"

namespace x { class program_node; }

namespace xl
{
	struct position
	{
		std::size_t line;
		std::size_t character;
	};

	using span = x::token_span;

	class source_text
	{
	public:
		explicit source_text(std::string text);
		const std::string &text() const { return _text; }
		std::size_t bom_size() const;
		std::size_t lines() const { return _lines.size(); }
		std::size_t line_end(std::size_t line) const;
		std::optional<std::size_t> offset(position value) const;
		std::size_t compiler_offset(std::size_t line, std::size_t column) const;
		position position_at(std::size_t offset) const;
		std::string range(span extent) const;
		std::string_view slice(span extent) const { return std::string_view(_text).substr(extent.begin, extent.end - extent.begin); }

		static std::size_t utf16_length(std::string_view text);

	private:
		std::size_t utf16_offset(std::size_t offset) const;
		struct correction
		{
			std::size_t offset;
			std::size_t extra_bytes;
		};
		std::string _text;
		std::vector<std::size_t> _lines;
		std::vector<correction> _corrections;
	};

	struct diagnostic
	{
		span extent;
		std::string code;
		std::string message;
	};

	struct symbol
	{
		std::string name;
		int kind;
		span extent;
		span name_span;
		std::string detail;
		std::vector<std::string> parameters;
		std::vector<symbol> children;
		bool exported = false;
	};

	struct document
	{
		document(std::string_view path, std::int64_t version, std::string text);
		std::optional<std::size_t> token_at(std::size_t offset) const;
		std::size_t token_starting_at(std::size_t offset) const;
		span extent_at(std::size_t line, std::size_t column) const;
		std::string location(std::string_view uri, span extent) const;
		std::string_view spelling(std::size_t index) const { return source.slice(spans[index]); }

		std::int64_t version;
		source_text source;
		std::vector<x::token> tokens;
		std::vector<span> spans;
		std::vector<std::size_t> closing_tokens;
		std::shared_ptr<x::program_node> program;
		std::vector<symbol> symbols;
		std::vector<diagnostic> diagnostics;
	};

	using open_documents = std::map<std::string, std::shared_ptr<const document>, std::less<>>;
	std::string json_array(const std::vector<std::string> &items);
}
