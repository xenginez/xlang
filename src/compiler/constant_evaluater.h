/*!
 * \file	constant_evaluater.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/19
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <variant>
#include <optional>

#include "ast_visitor.h"

namespace x
{
	class constant_evaluater : public x::ast_visitor
	{
	public:
		constant_evaluater() = default;
		~constant_evaluater() = default;

	public:
		std::optional<x::constant_value> evaluate(const std::shared_ptr<x::expression> &node, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(binary_expression &node) override;
		void visit(unary_expression &node) override;
		void visit(ternary_expression &node) override;
		void visit(member_expression &node) override;
		void visit(identifier_expression &node) override;
		void visit(cast_expression &node) override;
		void visit(true_expression &node) override;
		void visit(false_expression &node) override;
		void visit(integer_literal &node) override;
		void visit(unsigned_literal &node) override;
		void visit(floating_literal &node) override;
		void visit(string_literal &node) override;

	public:
		void push(const x::constant_value &value);
		x::constant_value pop();

	private:
		x::constant_value apply_unary_op(x::operator_t op, const x::constant_value &operand) const;
		x::constant_value apply_binary_op(x::operator_t op, const x::constant_value &left, const x::constant_value &right) const;

	private:
		std::deque<x::constant_value> _values;
		std::shared_ptr<x::symbol_table> _table;
	};
}