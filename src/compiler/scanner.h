/*!
 * \file	scanner.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/07
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <vector>

#include "token.h"

namespace x
{
	class scanner
	{
	public:
		using unicode = char32_t;

	public:
		scanner() = default;
		~scanner() = default;

	public:
		std::vector<x::token> tokens(std::string_view path, std::string_view source);

	private:
		x::token next_token();
		x::token peek_token();
		bool is_eof() const;

	private:
		unicode get();
		unicode peek();
		void skip_whitespace();
		x::token scan_number();
		x::token scan_string();
		x::token scan_comment();
		x::token scan_operator();
		x::token scan_identifier_or_keyword();

	private:
		size_t push(std::string &value, unicode ch) const;

	private:
		size_t _pos = 0;
		size_t _line = 1;
		size_t _column = 1;
		std::string _path;
		std::string _source;
	};
}
