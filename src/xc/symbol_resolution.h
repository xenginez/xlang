/*!
 * \file	symbol_resolution.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/11
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include "ast_visitor.h"

namespace x
{
	class symbol_resolution : public x::scope_visitor
	{
	public:
		using base_t = x::scope_visitor;

	public:
		symbol_resolution() = default;
		~symbol_resolution() = default;

	public:
		void resolve(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(using_node &node) override;
		void visit(enum_declaration &node) override;
		void visit(class_declaration &node) override;
		void visit(variable_declaration &node) override;
		void visit(function_declaration &node) override;
		void visit(operator_declaration &node) override;
		void visit(template_declaration &node) override;
		void visit(interface_declaration &node) override;
		void visit(namespace_declaration &node) override;
		void visit(local_statement &node) override;
		void visit(closure_expression &node) override;

	private:
		std::shared_ptr<x::symbol_table> _table;
	};
}
