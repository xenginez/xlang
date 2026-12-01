#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace xl
{
	struct document
	{
		std::int64_t version;
		std::string text;
	};

	using open_documents = std::map<std::string, document, std::less<>>;

	class source_text
	{
	public:
		explicit source_text(std::string_view text);

		std::string_view view() const { return _text; }
		std::size_t lines() const { return _lines.size(); }
		std::size_t utf16_column(std::size_t line, std::size_t column) const;
		std::size_t scalar_width(std::size_t line, std::size_t column) const;

		static std::size_t utf16_length(std::string_view text);

	private:
		std::string_view line_text(std::size_t line) const;

		std::string_view _text;
		std::vector<std::size_t> _lines;
	};

	std::string find_definition(const open_documents &documents, std::string_view uri,
		std::size_t line, std::size_t character);
}
