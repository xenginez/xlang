/*!
 * \file	ast_visitor.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/24
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <deque>

#include "ast_node.h"
#include "symbol_table.h"

namespace x
{
	class ast_visitor
	{
	public:
		ast_visitor() = default;
		virtual ~ast_visitor() = default;

	public:
		virtual void visit(ast_node &node);

	public:
		virtual void visit(program_node &node);

	public:
		virtual void visit(using_node &node);
		virtual void visit(import_node &node);

	public:
		virtual void visit(base_type &node);
		virtual void visit(array_type &node);
		virtual void visit(scope_type &node);
		virtual void visit(tuple_type &node);
		virtual void visit(function_type &node);
		virtual void visit(template_type &node);
		virtual void visit(qualified_type &node);
		virtual void visit(identifier_type &node);

	public:
		virtual void visit(attribute_node &node);
		virtual void visit(enumvalue_node &node);
		virtual void visit(parameter_node &node);

	public:
		virtual void visit(enum_declaration &node);
		virtual void visit(class_declaration &node);
		virtual void visit(struct_declaration &node);
		virtual void visit(variable_declaration &node);
		virtual void visit(function_declaration &node);
		virtual void visit(operator_declaration &node);
		virtual void visit(template_declaration &node);
		virtual void visit(interface_declaration &node);
		virtual void visit(namespace_declaration &node);

	public:
		virtual void visit(block_statement &node);
		virtual void visit(local_statement &node);
		virtual void visit(closure_expression &node);
		virtual void visit(if_statement &node);
		virtual void visit(while_statement &node);
		virtual void visit(do_while_statement &node);
		virtual void visit(for_statement &node);
		virtual void visit(foreach_statement &node);
		virtual void visit(switch_statement &node);
		virtual void visit(case_statement &node);
		virtual void visit(break_statement &node);
		virtual void visit(continue_statement &node);
		virtual void visit(return_statement &node);
		virtual void visit(throw_statement &node);
		virtual void visit(try_statement &node);
		virtual void visit(catch_statement &node);
		virtual void visit(finally_statement &node);
		virtual void visit(await_statement &node);
		virtual void visit(yield_statement &node);
		virtual void visit(defer_statement &node);
		virtual void visit(tuple_statement &node);

	public:
		virtual void visit(binary_expression &node);
		virtual void visit(unary_expression &node);
		virtual void visit(assignment_expression &node);
		virtual void visit(ternary_expression &node);
		virtual void visit(call_expression &node);
		virtual void visit(member_expression &node);
		virtual void visit(index_expression &node);
		virtual void visit(array_expression &node);
		virtual void visit(tuple_expression &node);
		virtual void visit(object_expression &node);
		virtual void visit(identifier_expression &node);
		virtual void visit(cast_expression &node);
		virtual void visit(new_expression &node);
		virtual void visit(this_expression &node);
		virtual void visit(base_expression &node);
		virtual void visit(null_expression &node);
		virtual void visit(true_expression &node);
		virtual void visit(false_expression &node);
		virtual void visit(integer_literal &node);
		virtual void visit(unsigned_literal &node);
		virtual void visit(floating_literal &node);
		virtual void visit(string_literal &node);
		virtual void visit(interpolation_expression &node);
		virtual void visit(match_expression &node);
	};

	class scope_visitor : public ast_visitor
	{
	public:
		using base_t = ast_visitor;
		using base_t::visit;

	public:
		void visitor(const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(program_node &node) override;

	public:
		void visit(enum_declaration &node) override;
		void visit(class_declaration &node) override;
		void visit(struct_declaration &node) override;
		void visit(function_declaration &node) override;
		void visit(operator_declaration &node) override;
		void visit(template_declaration &node) override;
		void visit(interface_declaration &node) override;
		void visit(namespace_declaration &node) override;

	public:
		void visit(block_statement &node) override;
		void visit(closure_expression &node) override;

	private:
		std::shared_ptr<x::symbol_table> _table;
	};

	class copy_visitor : public ast_visitor
	{
	public:
		using base_t = ast_visitor;
		using base_t::visit;

	public:
		std::shared_ptr<ast_node> copy(const std::shared_ptr<ast_node> &node);

	public:
		void visit(program_node &node) override;

	public:
		void visit(using_node &node) override;
		void visit(import_node &node) override;

	public:
		void visit(base_type &node) override;
		void visit(array_type &node) override;
		void visit(scope_type &node) override;
		void visit(tuple_type &node) override;
		void visit(function_type &node) override;
		void visit(template_type &node) override;
		void visit(qualified_type &node) override;
		void visit(identifier_type &node) override;

	public:
		void visit(attribute_node &node) override;
		void visit(enumvalue_node &node) override;
		void visit(parameter_node &node) override;

	public:
		void visit(enum_declaration &node) override;
		void visit(class_declaration &node) override;
		void visit(struct_declaration &node) override;
		void visit(variable_declaration &node) override;
		void visit(function_declaration &node) override;
		void visit(operator_declaration &node) override;
		void visit(template_declaration &node) override;
		void visit(interface_declaration &node) override;
		void visit(namespace_declaration &node) override;

	public:
		void visit(block_statement &node) override;
		void visit(local_statement &node) override;
		void visit(if_statement &node) override;
		void visit(while_statement &node) override;
		void visit(do_while_statement &node) override;
		void visit(for_statement &node) override;
		void visit(foreach_statement &node) override;
		void visit(switch_statement &node) override;
		void visit(case_statement &node) override;
		void visit(break_statement &node) override;
		void visit(continue_statement &node) override;
		void visit(return_statement &node) override;
		void visit(throw_statement &node) override;
		void visit(try_statement &node) override;
		void visit(catch_statement &node) override;
		void visit(finally_statement &node) override;
		void visit(await_statement &node) override;
		void visit(yield_statement &node) override;
		void visit(defer_statement &node) override;
		void visit(tuple_statement &node) override;

	public:
		void visit(binary_expression &node) override;
		void visit(unary_expression &node) override;
		void visit(assignment_expression &node) override;
		void visit(ternary_expression &node) override;
		void visit(call_expression &node) override;
		void visit(member_expression &node) override;
		void visit(index_expression &node) override;
		void visit(array_expression &node) override;
		void visit(tuple_expression &node) override;
		void visit(object_expression &node) override;
		void visit(closure_expression &node) override;
		void visit(identifier_expression &node) override;
		void visit(cast_expression &node) override;
		void visit(new_expression &node) override;
		void visit(this_expression &node) override;
		void visit(base_expression &node) override;
		void visit(null_expression &node) override;
		void visit(true_expression &node) override;
		void visit(false_expression &node) override;
		void visit(integer_literal &node) override;
		void visit(unsigned_literal &node) override;
		void visit(floating_literal &node) override;
		void visit(string_literal &node) override;
		void visit(interpolation_expression &node) override;
		void visit(match_expression &node) override;

	public:
		void push(const std::shared_ptr<ast_node> &node);
		std::shared_ptr<ast_node> pop();

	private:
		std::deque<std::shared_ptr<ast_node>> _stack;
	};
}
