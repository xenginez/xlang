#include "scanner.h"

#include <map>
#include <utility>

namespace
{
	constexpr char32_t invalid_utf8 = 0x110000;

	bool is_digit(char32_t ch)
	{
		return ch >= U'0' && ch <= U'9';
	}

	bool is_identifier_start(char32_t ch)
	{
		return (ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z') || ch == U'_';
	}
}

std::vector<x::token> x::scanner::tokens(std::string_view path, std::string_view source, std::vector<token_span> *spans)
{
	_path = path;
	_source = source;
	_pos = 0;
	_line = 1;
	_column = 1;

	std::vector<x::token> tokens;
	if (spans)
		spans->clear();

	while (true)
	{
		skip_whitespace();
		const auto begin = _pos;
		tokens.push_back(next_token());
		if (spans)
		{
			auto end = _pos;
			if (tokens.back().is_comment() && source.substr(begin, 2) == "//" && (source[end - 1] == '\n' || source[end - 1] == '\r'))
			{
				if (source[--end] == '\n' && source[end - 1] == '\r')
					--end;
			}
			spans->push_back({begin, end});
		}
		if (tokens.back().is(x::token_t::end_of_file))
			break;
	}

	return tokens;
}

x::token x::scanner::next_token(std::size_t interpolation_depth)
{
	x::token token;

	if (is_eof())
	{
		return {x::token_t::end_of_file, "", _path, _line, _column};
	}

	unicode ch = peek();
	if (is_identifier_start(ch))
	{
		token = scan_identifier_or_keyword();
	}
	else if (is_digit(ch))
	{
		token = scan_number();
	}
	else if (ch == U'"' || ch == U'\'')
	{
		token = scan_string();
	}
	else if (ch == U'$' && _pos + 1 < _source.size() && _source[_pos + 1] == '"')
	{
		token = scan_string(interpolation_depth + 1);
	}
	else if (ch == U'/' && (_pos + 1 < _source.size()) && (_source[_pos + 1] == U'/' || _source[_pos + 1] == U'*'))
	{
		token = scan_comment();
	}
	else if (ch != 0 && std::u32string_view(U"+-*/=<>!&|^%~?:.,;(){}[]").find(ch) != std::u32string_view::npos)
	{
		token = scan_operator();
	}
	else
	{
		const auto line = _line;
		const auto column = _column;
		get();
		std::string message;
		if (ch == invalid_utf8)
			message = "invalid UTF-8 sequence";
		else if (ch == 0)
			message = "unexpected NUL byte";
		else
		{
			message = "unexpected character '";
			push(message, ch);
			message += "'";
		}
		token = {x::token_t::unknown, message, _path, line, column};
	}

	return token;
}

bool x::scanner::is_eof() const
{
	return _pos >= _source.size();
}

x::scanner::unicode x::scanner::get()
{
	if (is_eof())
	{
		return U'\0';
	}

	const auto first = static_cast<unsigned char>(_source[_pos++]);
	unicode ch = first;
	if (first >= 0x80)
	{
		std::size_t trailing = 0;
		if (first >= 0xC2 && first <= 0xDF)
		{
			trailing = 1;
			ch = first & 0x1F;
		}
		else if (first >= 0xE0 && first <= 0xEF)
		{
			trailing = 2;
			ch = first & 0x0F;
		}
		else if (first >= 0xF0 && first <= 0xF4)
		{
			trailing = 3;
			ch = first & 0x07;
		}

		if (trailing == 0 || trailing > _source.size() - _pos)
			ch = invalid_utf8;
		else
		{
			for (std::size_t i = 0; i < trailing; ++i)
			{
				const auto byte = static_cast<unsigned char>(_source[_pos + i]);
				if ((byte & 0xC0) != 0x80)
				{
					ch = invalid_utf8;
					break;
				}
				ch = (ch << 6) | (byte & 0x3F);
			}
			if ((trailing == 2 && ch < 0x800) || (trailing == 3 && ch < 0x10000)
				|| (ch >= 0xD800 && ch <= 0xDFFF) || ch >= invalid_utf8)
				ch = invalid_utf8;
			else
				_pos += trailing;
		}
	}

	if (ch == U'\n' || (ch == U'\r' && (_pos == _source.size() || _source[_pos] != '\n')))
	{
		_line++;
		_column = 1;
	}
	else
	{
		_column++;
	}

	return ch;
}

x::scanner::unicode x::scanner::peek()
{
	unicode ch = 0;

	size_t pos = _pos;
	size_t line = _line;
	size_t column = _column;

	ch = get();

	_column = column;
	_line = line;
	_pos = pos;

	return ch;
}

void x::scanner::skip_whitespace()
{
	while (!is_eof())
	{
		unicode ch = peek();
		if (ch == U' ' || ch == U'\t' || ch == U'\n' || ch == U'\r')
		{
			get();
		}
		else
		{
			break;
		}
	}
}

x::token x::scanner::scan_number()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	while (!is_eof() && is_digit(peek()))
	{
		push(value, get());
	}

	if (!is_eof() && peek() == U'.' && _pos + 1 < _source.size() && is_digit(_source[_pos + 1]))
	{
		push(value, get());

		while (!is_eof() && is_digit(peek()))
		{
			push(value, get());
		}
	}

	if (peek() == U'e' || peek() == U'E')
	{
		push(value, get());
		if (peek() == U'+' || peek() == U'-')
			push(value, get());
		if (!is_digit(peek()))
			return {x::token_t::unknown, "expected digits in floating-point exponent", _path, start_line, start_column};
		while (is_digit(peek()))
			push(value, get());
	}

	return {x::token_t::number, value, _path, start_line, start_column};
}

x::token x::scanner::scan_string(std::size_t interpolation_depth)
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;
	std::vector<interpolation_part> parts;
	if (interpolation_depth != 0)
	{
		get(); // '$'
		if (interpolation_depth > 64)
			return {token_t::unknown, "string interpolation nesting limit exceeded", _path, start_line, start_column};
	}

	unicode quote = get();

	while (!is_eof())
	{
		unicode ch = get();
		if (ch == invalid_utf8)
			return {x::token_t::unknown, "invalid UTF-8 in string literal", _path, start_line, start_column};
		if (ch == quote)
		{
			if (interpolation_depth != 0)
			{
				parts.push_back({std::move(value), {}});
				return {_path, start_line, start_column, std::move(parts)};
			}
			return {x::token_t::string, value, _path, start_line, start_column};
		}
		else if (interpolation_depth != 0 && (ch == U'{' || ch == U'}'))
		{
			if (peek() == ch)
			{
				push(value, get());
				continue;
			}
			if (ch == U'}')
				return {token_t::unknown, "unescaped '}' in interpolated string", _path, _line, _column - 1};

			auto &part = parts.emplace_back(interpolation_part{std::exchange(value, {}), {}});
			std::size_t braces = 0;
			for (;;)
			{
				skip_whitespace();
				auto token = next_token(interpolation_depth);
				if (token.is(token_t::unknown))
					return token;
				if (token.is(token_t::end_of_file))
					return {token_t::unknown, "unterminated string interpolation", _path, start_line, start_column};
				if (token.is(operator_t::rightbrace_) && braces == 0)
				{
					part.expression.emplace_back(token_t::end_of_file, "", _path, token.line(), token.column());
					break;
				}
				if (token.is(operator_t::leftbrace_))
					++braces;
				else if (token.is(operator_t::rightbrace_))
					--braces;
				if (!token.is_comment())
					part.expression.push_back(std::move(token));
			}
		}
		else if (ch == U'\\')
		{
			if (is_eof())
				break;
			unicode next_ch = get();
			switch (next_ch)
			{
			case U'n':
				push(value, U'\n');
				break;
			case U't':
				push(value, U'\t');
				break;
			case U'r':
				push(value, U'\r');
				break;
			case U'"':
				push(value, U'"');
				break;
			case U'\'':
				push(value, U'\'');
				break;
			case U'\\':
				push(value, U'\\');
				break;
			default:
				return {x::token_t::unknown, "invalid string escape", _path, start_line, start_column};
			}
		}
		else
		{
			push(value, ch);
		}
	}

	return {x::token_t::unknown, "unterminated string literal", _path, start_line, start_column};
}

x::token x::scanner::scan_comment()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	get();
	unicode second_char = peek();

	if (second_char == U'/')
	{
		get();

		while (!is_eof())
		{
			unicode ch = get();
			if (ch == invalid_utf8)
				return {x::token_t::unknown, "invalid UTF-8 in comment", _path, start_line, start_column};
			if (ch == U'\n' || ch == U'\r')
			{
				if (ch == U'\r' && peek() == U'\n')
					get();
				break;
			}
			push(value, ch);
		}
	}
	else if (second_char == U'*')
	{
		get();

		while (!is_eof())
		{
			unicode ch = get();
			if (ch == invalid_utf8)
				return {x::token_t::unknown, "invalid UTF-8 in comment", _path, start_line, start_column};
			if (ch == U'*' && peek() == U'/')
			{
				get();
				return {x::token_t::comment, value, _path, start_line, start_column};
			}
			push(value, ch);
		}
		return {x::token_t::unknown, "unterminated block comment", _path, start_line, start_column};
	}

	return {x::token_t::comment, value, _path, start_line, start_column};
}

x::token x::scanner::scan_operator()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	unicode ch = get();
	push(value, ch);

	unicode next_ch = peek();
	if (ch == U'.' && next_ch == U'.')
	{
		push(value, get());
		if (peek() == U'=' || peek() == U'.')
			push(value, get());
		return {x::token_t::operator_, value, _path, start_line, start_column};
	}
	// Keep bare angle brackets separate so nested types can end with ">>".
	if ((ch == U'<' || ch == U'>') && next_ch == ch &&
		_source.size() - _pos >= 2 && _source[_pos + 1] == '=')
	{
		push(value, get());
		push(value, get());
		return {x::token_t::operator_, value, _path, start_line, start_column};
	}
	if ((ch == U'+' && next_ch == U'+') ||
		(ch == U'-' && next_ch == U'-') ||
		(ch == U'&' && next_ch == U'&') ||
		(ch == U'|' && next_ch == U'|') ||
		(ch == U'+' && next_ch == U'=') ||
		(ch == U'-' && next_ch == U'=') ||
		(ch == U'*' && next_ch == U'=') ||
		(ch == U'/' && next_ch == U'=') ||
		(ch == U'%' && next_ch == U'=') ||
		(ch == U'=' && next_ch == U'=') ||
		(ch == U'=' && next_ch == U'>') ||
		(ch == U'!' && next_ch == U'=') ||
		(ch == U'<' && next_ch == U'=') ||
		(ch == U'>' && next_ch == U'=') ||
		(ch == U'&' && next_ch == U'=') ||
		(ch == U'^' && next_ch == U'=') ||
		(ch == U'|' && next_ch == U'='))
	{
		get();
		push(value, next_ch);
	}

	return {x::token_t::operator_, value, _path, start_line, start_column};
}

x::token x::scanner::scan_identifier_or_keyword()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	while (!is_eof())
	{
		unicode ch = peek();
		if (is_identifier_start(ch) || is_digit(ch))
		{
			push(value, get());
		}
		else
		{
			break;
		}
	}

#define KEYWORD(kw)              \
	{                            \
		#kw, x::keyword_t::kw##_ \
	}
	static const std::map<std::string, x::keyword_t> keyword_map = {
		KEYWORD(as),
		KEYWORD(if),
		KEYWORD(else),
		KEYWORD(do),
		KEYWORD(while),
		KEYWORD(for),
		KEYWORD(foreach),
		KEYWORD(switch),
		KEYWORD(match),
		KEYWORD(case),
		KEYWORD(break),
		KEYWORD(continue),
		KEYWORD(await),
		KEYWORD(yield),
		KEYWORD(defer),
		KEYWORD(tuple),
		KEYWORD(new),
		KEYWORD(this),
		KEYWORD(base),
		KEYWORD(cast),
		KEYWORD(throw),
		KEYWORD(try),
		KEYWORD(catch),
		KEYWORD(finally),
		KEYWORD(sizeof),
		KEYWORD(return),
		KEYWORD(null),
		KEYWORD(true),
		KEYWORD(false),
		KEYWORD(void),
		KEYWORD(bool),
		KEYWORD(byte),
		KEYWORD(int8),
		KEYWORD(int16),
		KEYWORD(int32),
		KEYWORD(int64),
		KEYWORD(uint8),
		KEYWORD(uint16),
		KEYWORD(uint32),
		KEYWORD(uint64),
		KEYWORD(float16),
		KEYWORD(float32),
		KEYWORD(float64),
		KEYWORD(string),
		KEYWORD(object),
		KEYWORD(cptr),
		KEYWORD(var),
		KEYWORD(func),
		KEYWORD(enum),
		KEYWORD(class),
		KEYWORD(struct),
		KEYWORD(using),
		KEYWORD(import),
		KEYWORD(template),
		KEYWORD(interface),
		KEYWORD(namespace),
		KEYWORD(public),
		KEYWORD(private),
		KEYWORD(protected),
		KEYWORD(async),
		KEYWORD(const),
		KEYWORD(final),
		KEYWORD(static),
		KEYWORD(virtual),
		KEYWORD(override),
		KEYWORD(operator),
		KEYWORD(thread_local),
	};
#undef KEYWORD

	auto it = keyword_map.find(value);
	if (it != keyword_map.end())
	{
		return {x::token_t::keyword, value, _path, start_line, start_column};
	}
	else
	{
		return {x::token_t::identifier, value, _path, start_line, start_column};
	}
}

size_t x::scanner::push(std::string &value, unicode ch) const
{
	if (ch <= 0x7F)
	{
		value.push_back(static_cast<char>(ch));
		return 1;
	}
	else if (ch <= 0x7FF)
	{
		value.push_back(static_cast<char>(0xC0 | ((ch >> 6) & 0x1F)));
		value.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
		return 2;
	}
	else if (ch <= 0xFFFF)
	{
		value.push_back(static_cast<char>(0xE0 | ((ch >> 12) & 0x0F)));
		value.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
		value.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
		return 3;
	}
	else
	{
		value.push_back(static_cast<char>(0xF0 | ((ch >> 18) & 0x07)));
		value.push_back(static_cast<char>(0x80 | ((ch >> 12) & 0x3F)));
		value.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
		value.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
		return 4;
	}
}
