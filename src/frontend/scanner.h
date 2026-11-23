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

#include "common/token.h"

namespace x
{
	struct token_span
	{
		std::size_t begin;
		std::size_t end;
	};

	class scanner
	{
	public:
		using unicode = char32_t;

	public:
		scanner() = default;
		~scanner() = default;

	public:
		std::vector<x::token> tokens(std::string_view path, std::string_view source, std::vector<token_span> *spans = nullptr);

	private:
		x::token next_token(std::size_t interpolation_depth = 0);
		bool is_eof() const;

	private:
		unicode get();
		unicode peek();
		void skip_whitespace();
		x::token scan_number();
		x::token scan_string(std::size_t interpolation_depth = 0);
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
