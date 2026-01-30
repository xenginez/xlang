/*!
 * \file	type_checker.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/20
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include "ast_visitor.h"

namespace x
{
	class type_checker : public x::ast_visitor
	{
	public:
		using base_t = x::ast_visitor;

	public:
		type_checker() = default;
		~type_checker() = default;

	public:
		void check(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(class_declaration &node) override;
		void visit(variable_declaration &node) override;
		void visit(function_declaration &node) override;
		void visit(operator_declaration &node) override;

	public:
		void visit(local_statement &node) override;
		void visit(return_statement &node) override;

	public:
		void visit(binary_expression &node) override;
		void visit(unary_expression &node) override;
		void visit(assignment_expression &node) override;
		void visit(call_expression &node) override;
		void visit(cast_expression &node) override;
		void visit(index_expression &node) override;

	public:
		void visit(array_type &node) override;

	private:
		bool is_numeric_type(const std::shared_ptr<x::type_info> &type) const;
		bool is_integer_type(const std::shared_ptr<x::type_info> &type) const;
		bool is_floating_type(const std::shared_ptr<x::type_info> &type) const;
		bool is_boolean_compatible(const std::shared_ptr<x::type_info> &type) const;
		bool is_comparable_type(const std::shared_ptr<x::type_info> &type) const;
		bool is_cast_valid(const std::shared_ptr<x::type_info> &from, const std::shared_ptr<x::type_info> &to) const;
		void error(const std::string &message, std::string_view path, size_t line, size_t column);

	private:
		std::shared_ptr<x::symbol_table> _table;
	};
}
