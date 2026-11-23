/*!
 * \file	token.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/07
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/global.h"

namespace x
{
	struct interpolation_part;

	class token
	{
	public:
		token(x::token_t type = x::token_t::unknown, std::string_view value = {}, std::string_view path = {}, size_t line = 0, size_t column = 0);
		token(std::string_view path, size_t line, size_t column, std::vector<interpolation_part> parts);

	public:
		bool is(x::token_t type) const;
		bool is(x::keyword_t keyword) const;
		bool is(x::operator_t operator_) const;
		bool is_comment() const;
		bool is_string() const;
		bool is_number() const;
		bool is_boolean() const;
		bool is_integer() const;
		bool is_unsigned() const;
		bool is_floating() const;
		bool is_literal() const;
		bool is_keyword() const;
		bool is_operator() const;
		bool is_identifier() const;

	public:
		size_t line() const;
		size_t column() const;
		x::token_t type() const;
		std::string_view path() const;
		std::string value() const;
		const std::vector<interpolation_part> &interpolation_parts() const { return *_interpolation; }

	public:
		x::keyword_t get_keyword() const;
		x::operator_t get_operator() const;

	private:
		size_t _line;
		size_t _column;
		x::token_t _type;
		std::string _path;
		std::string _value;
		std::shared_ptr<const std::vector<interpolation_part>> _interpolation;
	};

	struct interpolation_part
	{
		std::string text;
		std::vector<token> expression;
	};
}
