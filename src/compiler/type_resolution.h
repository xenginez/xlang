/*!
 * \file	type_resolution.h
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
	class type_resolution : public x::ast_visitor
	{
	public:
		using base_t = x::ast_visitor;

	public:
		type_resolution() = default;
		~type_resolution() = default;

	public:
		void resolve(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(x::using_node &node) override;
		void visit(x::class_declaration &node) override;
		void visit(x::template_declaration &node) override;

	public:
		void visit(x::base_type &node) override;
		void visit(x::array_type &node) override;
		void visit(x::scope_type &node) override;
		void visit(x::tuple_type &node) override;
		void visit(x::function_type &node) override;
		void visit(x::template_type &node) override;
		void visit(x::qualified_type &node) override;
		void visit(x::identifier_type &node) override;

	public:
		void visit(binary_expression &node) override;
		void visit(unary_expression &node) override;
		void visit(assignment_expression &node) override;
		void visit(ternary_expression &node) override;
		void visit(call_expression &node) override;
		void visit(member_expression &node) override;
		void visit(index_expression &node) override;
		void visit(array_expression &node) override;
		void visit(object_expression &node) override;
		void visit(identifier_expression &node) override;
		void visit(cast_expression &node) override;
		void visit(new_expression &node) override;
		void visit(this_expression &node) override;
		void visit(base_expression &node) override;
		void visit(true_expression &node) override;
		void visit(false_expression &node) override;
		void visit(integer_literal &node) override;
		void visit(unsigned_literal &node) override;
		void visit(floating_literal &node) override;
		void visit(string_literal &node) override;

	public:
		void error(const std::string &message, std::string_view path, size_t line, size_t column);

	private:
		std::shared_ptr<x::symbol_table> _table;
	};
}
