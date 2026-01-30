/*!
 * \file	code_generation.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/30
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include "ast_visitor.h"

namespace x
{
	class code_generation : public ast_visitor
	{
	public:
		code_generation();
		~code_generation() override;

	public:
	};
}
