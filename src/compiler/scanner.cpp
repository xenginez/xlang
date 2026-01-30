#include "scanner.h"

#include <map>

std::vector<x::token> x::scanner::tokens(std::string_view path, std::string_view source)
{
	_path = path;
	_source = source;
	_pos = 0;
	_line = 1;
	_column = 1;

	std::vector<x::token> tokens;

	while (!is_eof())
	{
		x::token token = next_token();
		tokens.push_back(token);
	}

	return tokens;
}

x::token x::scanner::next_token()
{
	x::token token;

	if (is_eof())
	{
		return {x::token_t::end_of_file, "", _path, _line, _column};
	}

	skip_whitespace();

	unicode ch = peek();
	if (std::isalpha(ch) || ch == U'_')
	{
		token = scan_identifier_or_keyword();
	}
	else if (std::isdigit(ch))
	{
		token = scan_number();
	}
	else if (ch == U'"' || ch == U'\'')
	{
		token = scan_string();
	}
	else if (ch == U'/' && (_pos + 1 < _source.size()) && (_source[_pos + 1] == U'/' || _source[_pos + 1] == U'*'))
	{
		token = scan_comment();
	}
	else if (ch == U'+' || ch == U'-' || ch == U'*' || ch == U'=' || ch == U'<' || ch == U'>' || ch == U'!' || ch == U'&' || ch == U'|' || ch == U'^' || ch == U'%' || ch == U'~' || ch == U'?' || ch == U':' || ch == U'.' || ch == U',' || ch == U';' || ch == U'(' || ch == U')' || ch == U'{' || ch == U'}' || ch == U'[' || ch == U']')
	{
		token = scan_operator();
	}
	else
	{
		get();
		token = {x::token_t::unknown, std::string(1, static_cast<char>(ch)), _path, _line, _column};
	}

	return token;
}

x::token x::scanner::peek_token()
{
	size_t pos = _pos;
	size_t line = _line;
	size_t column = _column;
	x::token token = next_token();
	_pos = pos;
	_line = line;
	_column = column;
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

	unicode ch = 0;

	unsigned char byte1 = static_cast<unsigned char>(_source[_pos]);
	if ((byte1 & 0x80) == 0)
	{
		ch = byte1;
		_pos += 1;
	}
	else if ((byte1 & 0xE0) == 0xC0)
	{
		if (_pos + 1 < _source.size())
		{
			unsigned char byte2 = static_cast<unsigned char>(_source[_pos + 1]);
			ch = ((byte1 & 0x1F) << 6) | (byte2 & 0x3F);
			_pos += 2;
		}
	}
	else if ((byte1 & 0xF0) == 0xE0)
	{
		if (_pos + 2 < _source.size())
		{
			unsigned char byte2 = static_cast<unsigned char>(_source[_pos + 1]);
			unsigned char byte3 = static_cast<unsigned char>(_source[_pos + 2]);
			ch = ((byte1 & 0x0F) << 12) | ((byte2 & 0x3F) << 6) | (byte3 & 0x3F);
			_pos += 3;
		}
	}
	else if ((byte1 & 0xF8) == 0xF0)
	{
		if (_pos + 3 < _source.size())
		{
			unsigned char byte2 = static_cast<unsigned char>(_source[_pos + 1]);
			unsigned char byte3 = static_cast<unsigned char>(_source[_pos + 2]);
			unsigned char byte4 = static_cast<unsigned char>(_source[_pos + 3]);
			ch = ((byte1 & 0x07) << 18) | ((byte2 & 0x3F) << 12) | ((byte3 & 0x3F) << 6) | (byte4 & 0x3F);
			_pos += 4;
		}
	}

	if (ch == U'\n')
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

	while (!is_eof() && std::isdigit(peek()))
	{
		push(value, get());
	}

	if (!is_eof() && peek() == U'.' && _pos + 1 < _source.size() && std::isdigit(_source[_pos + 1]))
	{
		push(value, get());

		while (!is_eof() && std::isdigit(peek()))
		{
			push(value, get());
		}
	}

	return {x::token_t::number, value, _path, start_line, start_column};
}

x::token x::scanner::scan_string()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	unicode quote = get();

	while (!is_eof())
	{
		unicode ch = get();
		if (ch == quote)
		{
			break;
		}
		else if (ch == U'\\')
		{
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
				push(value, next_ch);
				break;
			}
		}
		else
		{
			push(value, ch);
		}
	}

	return {x::token_t::string, value, _path, start_line, start_column};
}

x::token x::scanner::scan_comment()
{
	std::string value;
	size_t start_line = _line;
	size_t start_column = _column;

	unicode first_slash = get();
	unicode second_char = peek();

	if (second_char == U'/')
	{
		get();

		while (!is_eof())
		{
			unicode ch = get();
			if (ch == U'\n')
			{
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
			if (ch == U'*' && peek() == U'/')
			{
				get();
				break;
			}
			push(value, ch);
		}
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
	if ((ch == U'+' && next_ch == U'+') ||
		(ch == U'-' && next_ch == U'-') ||
		(ch == U'&' && next_ch == U'&') ||
		(ch == U'|' && next_ch == U'|') ||
		(ch == U'+' && next_ch == U'=') ||
		(ch == U'-' && next_ch == U'=') ||
		(ch == U'=' && next_ch == U'=') ||
		(ch == U'!' && next_ch == U'=') ||
		(ch == U'<' && next_ch == U'=') ||
		(ch == U'>' && next_ch == U'=') ||
		(ch == U'&' && next_ch == U'=') ||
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
		if (std::isalnum(ch) || ch == U'_')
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
		KEYWORD(var),
		KEYWORD(func),
		KEYWORD(enum),
		KEYWORD(class),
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