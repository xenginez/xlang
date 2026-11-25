#include "token.h"

x::token::token(x::token_t type, std::string_view value, std::string_view path, size_t line, size_t column)
	: _type(type), _value(value), _path(path), _line(line), _column(column)
{
}

x::token::token(std::string_view path, size_t line, size_t column, std::vector<interpolation_part> parts)
	: token(token_t::interpolated_string, {}, path, line, column)
{
	_interpolation = std::make_shared<const std::vector<interpolation_part>>(std::move(parts));
}

bool x::token::is(x::token_t type) const
{
	return _type == type;
}

bool x::token::is(x::keyword_t keyword) const
{
	if (_type == x::token_t::keyword)
	{
#define CASE(kw)              \
	case x::keyword_t::kw##_: \
		return _value == #kw;
		switch (keyword)
		{
			CASE(as);
			CASE(if);
			CASE(else);
			CASE(do);
			CASE(while);
			CASE(for);
			CASE(foreach);
			CASE(switch);
			CASE(case);
			CASE(break);
			CASE(continue);
			CASE(await);
			CASE(defer);
			CASE(yield);
			CASE(tuple);
			CASE(new);
			CASE(this);
			CASE(base);
			CASE(cast);
			CASE(throw);
			CASE(try);
			CASE(catch);
			CASE(finally);
			CASE(sizeof);
			CASE(return);
			CASE(null);
			CASE(true);
			CASE(false);
			CASE(void);
			CASE(bool);
			CASE(byte);
			CASE(int8);
			CASE(int16);
			CASE(int32);
			CASE(int64);
			CASE(uint8);
			CASE(uint16);
			CASE(uint32);
			CASE(uint64);
			CASE(float16);
			CASE(float32);
			CASE(float64);
			CASE(string);
			CASE(object);
			CASE(cptr);
			CASE(var);
			CASE(func);
			CASE(enum);
			CASE(class);
			CASE(struct);
			CASE(using);
			CASE(import);
			CASE(template);
			CASE(interface);
			CASE(namespace);
			CASE(public);
			CASE(private);
			CASE(protected);
			CASE(async);
			CASE(const);
			CASE(final);
			CASE(static);
			CASE(virtual);
			CASE(override);
			CASE(operator);
			CASE(thread_local);
			CASE(match);
		}
#undef CASE
	}

	return false;
}

bool x::token::is(x::operator_t operator_) const
{
	if (_type == x::token_t::operator_)
	{
		switch (operator_)
		{
#define CASE(op, sym)          \
	case x::operator_t::op##_: \
		return _value == sym;
			CASE(add, "+");
			CASE(sub, "-");
			CASE(mul, "*");
			CASE(div, "/");
			CASE(mod, "%");
			CASE(and, "&&");
			CASE(or, "||");
			CASE(bitand, "&");
			CASE(bitor, "|");
			CASE(bitxor, "^");
			CASE(bitnot, "~");
			CASE(inc, "++");
			CASE(dec, "--");
			CASE(not, "!");
			CASE(sleft, "<<");
			CASE(sright, ">>");
			CASE(gre, ">");
			CASE(less, "<");
			CASE(equal, "==");
			CASE(notequal, "!=");
			CASE(greequal, ">=");
			CASE(lessequal, "<=");
			CASE(cmp, "<=>");
			CASE(assign, "=");
			CASE(addassign, "+=");
			CASE(subassign, "-=");
			CASE(mulassign, "*=");
			CASE(divassign, "/=");
			CASE(modassign, "%=");
			CASE(sleftassign, "<<=");
			CASE(srightassign, ">>=");
			CASE(andassign, "&=");
			CASE(orassign, "|=");
			CASE(xorassign, "^=");
			CASE(comma, ",");
			CASE(colon, ":");
			CASE(semicolon, ";");
			CASE(question, "?");
			CASE(dot, ".");
			CASE(range, "..");
			CASE(range_inclusive, "..=");
			CASE(match_arrow, "=>");
			CASE(varargs, "...");
			CASE(leftparent, "(");
			CASE(rightparent, ")");
			CASE(leftbracket, "[");
			CASE(rightbracket, "]");
			CASE(leftbrace, "{");
			CASE(rightbrace, "}");
		}
#undef CASE
	}

	return false;
}

bool x::token::is_comment() const
{
	return _type == x::token_t::comment;
}

bool x::token::is_string() const
{
	return _type == x::token_t::string;
}

bool x::token::is_number() const
{
	return _type == x::token_t::number;
}

bool x::token::is_boolean() const
{
	return _type == x::token_t::keyword && (_value == "true" || _value == "false");
}

bool x::token::is_integer() const
{
	return _type == x::token_t::number && _value.find_first_of(".eE") == std::string_view::npos;
}

bool x::token::is_unsigned() const
{
	return is_integer() && _value.size() > 1 && (_value[0] == 'u' || _value[0] == 'U');
}

bool x::token::is_floating() const
{
	return _type == x::token_t::number && _value.find_first_of(".eE") != std::string_view::npos;
}

bool x::token::is_literal() const
{
	return is_string() || is_number() || is_boolean();
}

bool x::token::is_keyword() const
{
	return _type == x::token_t::keyword;
}

bool x::token::is_operator() const
{
	return _type == x::token_t::operator_;
}

bool x::token::is_identifier() const
{
	return _type == x::token_t::identifier;
}

size_t x::token::line() const
{
	return _line;
}

size_t x::token::column() const
{
	return _column;
}

x::token_t x::token::type() const
{
	return _type;
}

std::string_view x::token::path() const
{
	return _path;
}

std::string x::token::value() const
{
	return _value;
}

x::keyword_t x::token::get_keyword() const
{
	if (is_keyword())
	{
#define CASE(kw)       \
	if (_value == #kw) \
		return x::keyword_t::kw##_;
		CASE(as);
		CASE(if);
		CASE(else);
		CASE(do);
		CASE(while);
		CASE(for);
		CASE(foreach);
		CASE(switch);
		CASE(case);
		CASE(break);
		CASE(continue);
		CASE(await);
		CASE(defer);
		CASE(yield);
		CASE(tuple);
		CASE(new);
		CASE(this);
		CASE(base);
		CASE(cast);
		CASE(throw);
		CASE(try);
		CASE(catch);
		CASE(finally);
		CASE(sizeof);
		CASE(return);
		CASE(null);
		CASE(true);
		CASE(false);
		CASE(void);
		CASE(bool);
		CASE(byte);
		CASE(int8);
		CASE(int16);
		CASE(int32);
		CASE(int64);
		CASE(uint8);
		CASE(uint16);
		CASE(uint32);
		CASE(uint64);
		CASE(float16);
		CASE(float32);
		CASE(float64);
		CASE(string);
		CASE(object);
		CASE(cptr);
		CASE(var);
		CASE(func);
		CASE(enum);
		CASE(class);
		CASE(struct);
		CASE(using);
		CASE(import);
		CASE(template);
		CASE(interface);
		CASE(namespace);
		CASE(public);
		CASE(private);
		CASE(protected);
		CASE(async);
		CASE(const);
		CASE(final);
		CASE(static);
		CASE(virtual);
		CASE(override);
		CASE(operator);
		CASE(thread_local);
		CASE(match);
#undef CASE
	}

	return x::keyword_t();
}

x::operator_t x::token::get_operator() const
{
	if (is_operator())
	{
#define CASE(op, sym)  \
	if (_value == sym) \
		return x::operator_t::op##_;
		CASE(add, "+");
		CASE(sub, "-");
		CASE(mul, "*");
		CASE(div, "/");
		CASE(mod, "%");
		CASE(and, "&&");
		CASE(or, "||");
		CASE(bitand, "&");
		CASE(bitor, "|");
		CASE(bitxor, "^");
		CASE(bitnot, "~");
		CASE(inc, "++");
		CASE(dec, "--");
		CASE(not, "!");
		CASE(sleft, "<<");
		CASE(sright, ">>");
		CASE(gre, ">");
		CASE(less, "<");
		CASE(equal, "==");
		CASE(notequal, "!=");
		CASE(greequal, ">=");
		CASE(lessequal, "<=");
		CASE(cmp, "<=>");
		CASE(assign, "=");
		CASE(addassign, "+=");
		CASE(subassign, "-=");
		CASE(mulassign, "*=");
		CASE(divassign, "/=");
		CASE(modassign, "%=");
		CASE(sleftassign, "<<=");
		CASE(srightassign, ">>=");
		CASE(andassign, "&=");
		CASE(orassign, "|=");
		CASE(xorassign, "^=");
		CASE(comma, ",");
		CASE(colon, ":");
		CASE(semicolon, ";");
		CASE(question, "?");
		CASE(dot, ".");
		CASE(range, "..");
		CASE(range_inclusive, "..=");
		CASE(match_arrow, "=>");
		CASE(varargs, "...");
		CASE(leftparent, "(");
		CASE(rightparent, ")");
		CASE(leftbracket, "[");
		CASE(rightbracket, "]");
		CASE(leftbrace, "{");
		CASE(rightbrace, "}");
#undef CASE
	}

	return x::operator_t();
}
