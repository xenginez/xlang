#include "formatter.h"

#include <format>
#include <stdexcept>

#include "common/module.h"
#include "frontend/scanner.h"

namespace
{
	using namespace x;
	constexpr std::string_view bom = "\xEF\xBB\xBF";

	struct lexical_source
	{
		std::string_view source;
		std::vector<token_span> spans;
		std::vector<token> tokens;

		lexical_source(std::string_view path, std::string_view text)
			: source(text), tokens(scanner().tokens(path, text, &spans)) {}

		std::string_view spelling(std::size_t index) const
		{
			const auto [begin, end] = spans[index];
			return source.substr(begin, end - begin);
		}
	};

	bool is_closer(std::string_view text)
	{
		return text == ")" || text == "]" || text == "}";
	}

	bool keyword_before_expression(std::string_view text)
	{
		return text == "if" || text == "while" || text == "for" || text == "foreach" || text == "switch" ||
			text == "catch" || text == "return" || text == "throw" || text == "await" || text == "case";
	}

	bool prefix_operator(const lexical_source &input, std::size_t index)
	{
		const auto symbol = input.spelling(index);
		if (symbol == "!" || symbol == "~")
			return true;
		if (symbol != "+" && symbol != "-")
			return false;
		if (index == 0)
			return true;
		const auto before = input.spelling(index - 1);
		return (input.tokens[index - 1].is_operator() && !is_closer(before) && before != "++" && before != "--") ||
			keyword_before_expression(before);
	}

	bool needs_space(const lexical_source &input, std::size_t index, bool separated)
	{
		const auto left = input.spelling(index - 1);
		const auto right = input.spelling(index);
		const auto &left_token = input.tokens[index - 1];
		const auto &right_token = input.tokens[index];
		if (left == ">" && index >= 2 && input.spelling(index - 2) == "-" &&
			input.spans[index - 2].end == input.spans[index - 1].begin)
			return true;
		// Angle adjacency distinguishes template calls and shifts from comparisons.
		if (left == "<" || left == ">" || right == "<" || right == ">" || left == "++" || left == "--" ||
			right == "++" || right == "--" || right == ":" ||
			(left == "." && right_token.is_number()) || (right == "." && left_token.is_number()))
			return separated;
		if (left_token.is_comment() || right_token.is_comment())
			return true;
		if (left == "(" || left == "[" || left == "." || right == ")" || right == "]" || right == "," ||
			right == ";" || right == "." || (left == "{" && right == "}"))
			return false;
		if (right == "(" && !keyword_before_expression(left) &&
			(left_token.is_identifier() || left == "func" || left == "tuple" || left == ")" || left == "]" ||
				(index >= 2 && input.spelling(index - 2) == "operator")))
			return false;
		if (right == "[" && !keyword_before_expression(left) && (left_token.is_identifier() || left_token.is_keyword() || left == "]"))
			return false;
		if (!right_token.is_operator() && prefix_operator(input, index - 1))
			return false;
		return true;
	}

	void append_line_breaks(std::string &output, std::string_view gap)
	{
		for (auto line = gap.find_first_of("\r\n"); line != std::string_view::npos; line = gap.find_first_of("\r\n"))
		{
			const auto width = gap.substr(line).starts_with("\r\n") ? 2 : 1;
			output += gap.substr(line, width);
			gap.remove_prefix(line + width);
		}
	}

	std::string apply_layout(const lexical_source &input, bool inline_spaces, std::string_view indentation)
	{
		std::string output;
		output.reserve(input.source.size());
		std::size_t depth = 0;
		std::size_t previous_end = 0;
		const auto count = input.tokens.size() - 1;
		for (std::size_t index = 0; index < count; ++index)
		{
			const auto text = input.spelling(index);
			const auto [begin, end] = input.spans[index];
			const auto gap = input.source.substr(previous_end, begin - previous_end);
			if (is_closer(text) && depth != 0)
				--depth;
			if (index == 0 || gap.find_first_of("\r\n") != std::string_view::npos)
			{
				append_line_breaks(output, gap);
				auto indent = depth;
				for (auto next = index + 1; is_closer(text) && indent != 0 && next < count &&
					input.tokens[next].line() == input.tokens[index].line() && is_closer(input.spelling(next)); ++next)
					--indent;
				if (output.size() > module::max_file_size ||
					(!indentation.empty() && indent > (module::max_file_size - output.size()) / indentation.size()))
					throw std::runtime_error("formatted file exceeds 16 MiB");
				for (std::size_t level = 0; level < indent; ++level)
					output += indentation;
			}
			else if (!inline_spaces)
				output += gap;
			else if (needs_space(input, index, !gap.empty()))
				output += ' ';
			output += text;
			if (output.size() > module::max_file_size)
				throw std::runtime_error("formatted file exceeds 16 MiB");
			if (text == "(" || text == "[" || text == "{")
				++depth;
			previous_end = end;
		}
		if (count != 0)
		{
			const auto newline = input.source.find_first_of("\r\n");
			if (newline == std::string_view::npos)
				output += '\n';
			else
				output += input.source.substr(newline, input.source.substr(newline).starts_with("\r\n") ? 2 : 1);
		}
		return output;
	}

	bool same_tokens(const lexical_source &input, const lexical_source &output)
	{
		if (input.tokens.size() != output.tokens.size())
			return false;
		for (std::size_t index = 0; index < input.tokens.size(); ++index)
			if (input.tokens[index].type() != output.tokens[index].type() || input.spelling(index) != output.spelling(index))
				return false;
		return true;
	}
}

std::string x::format_source(std::string_view path, std::string_view source, std::string_view indentation)
{
	const auto has_bom = source.starts_with(bom);
	if (has_bom)
		source.remove_prefix(bom.size());
	const lexical_source input(path, source);
	for (const auto &token : input.tokens)
		if (token.is(token_t::unknown))
			throw std::runtime_error(std::format("{}({}:{}): {}", path, token.line(), token.column(), token.value()));
	auto output = apply_layout(input, true, indentation);
	if (!same_tokens(input, lexical_source(path, output)))
	{
		output = apply_layout(input, false, indentation);
		if (!same_tokens(input, lexical_source(path, output)))
			throw std::runtime_error("formatting would change the token stream");
	}
	if (has_bom)
		output.insert(0, bom);
	if (output.size() > module::max_file_size)
		throw std::runtime_error("formatted file exceeds 16 MiB");
	return output;
}
