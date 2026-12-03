/*!
 * \file	parser.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/07
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <functional>
#include <span>
#include <memory>
#include <optional>
#include <vector>

#include "token.h"
#include "ast_node.h"

namespace x
{
	class parser
	{
	public:
		using error_handler = std::function<void(const token &, std::string_view)>;
		explicit parser(error_handler report = {}) : _report(std::move(report)) {}
		~parser() = default;

	public:
		std::shared_ptr<x::ast_node> parse(const std::span<const x::token> &tokens, bool allow_partial = false);

	private:
		std::shared_ptr<x::ast_node> parse_program();

	private:
		std::shared_ptr<x::declaration> parse_using_node();
		std::shared_ptr<x::ast_node> parse_import_node();

	private:
		std::shared_ptr<x::type_node> parse_type_node();
		std::shared_ptr<x::type_node> parse_qualified_type();
		std::shared_ptr<x::type_node> parse_scope_type();
		std::shared_ptr<x::type_node> parse_array_type();
		std::shared_ptr<x::type_node> parse_template_type();
		std::shared_ptr<x::type_node> parse_function_type();
		std::shared_ptr<x::type_node> parse_primary_type();
		std::shared_ptr<x::type_node> parse_tuple_type();

	private:
		std::shared_ptr<x::declaration> parse_declaration(access_modifier_t default_access = access_modifier_t::private_);
		std::shared_ptr<x::declaration> parse_enum_declaration();
		std::shared_ptr<x::declaration> parse_class_declaration();
		std::shared_ptr<x::declaration> parse_struct_declaration();
		std::shared_ptr<x::declaration> parse_variable_declaration();
		std::shared_ptr<x::declaration> parse_function_declaration(bool constructor = false);
		std::shared_ptr<x::declaration> parse_operator_declaration();
		std::shared_ptr<x::declaration> parse_template_declaration();
		std::shared_ptr<x::declaration> parse_interface_declaration();
		std::shared_ptr<x::declaration> parse_namespace_declaration();

	private:
		std::shared_ptr<x::statement> parse_statement();
		std::shared_ptr<x::statement> parse_block_statement();
		std::shared_ptr<x::statement> parse_local_statement();
		std::shared_ptr<x::statement> parse_if_statement();
		std::shared_ptr<x::statement> parse_while_statement(std::string label);
		std::shared_ptr<x::statement> parse_do_while_statement(std::string label);
		std::shared_ptr<x::statement> parse_for_statement(std::string label);
		std::shared_ptr<x::statement> parse_foreach_statement(std::string label);
		std::shared_ptr<x::statement> parse_switch_statement();
		std::shared_ptr<x::statement> parse_throw_statement();
		std::shared_ptr<x::statement> parse_try_statement();
		std::shared_ptr<x::statement> parse_catch_statement();
		std::shared_ptr<x::statement> parse_finally_statement();
		std::shared_ptr<x::case_statement> parse_case_statement();
		bool at_default_label() const;
		std::shared_ptr<x::statement> parse_break_statement();
		std::shared_ptr<x::statement> parse_continue_statement();
		std::shared_ptr<x::statement> parse_return_statement();
		std::shared_ptr<x::statement> parse_yield_statement();
		std::shared_ptr<x::statement> parse_defer_statement();
		std::shared_ptr<x::statement> parse_tuple_statement();

	private:
		std::shared_ptr<x::expression> parse_expression();
		std::shared_ptr<x::expression> parse_assignment();
		std::shared_ptr<x::expression> parse_ternary();
		std::shared_ptr<x::expression> parse_logical_or();
		std::shared_ptr<x::expression> parse_logical_and();
		std::shared_ptr<x::expression> parse_bitwise_or();
		std::shared_ptr<x::expression> parse_bitwise_xor();
		std::shared_ptr<x::expression> parse_bitwise_and();
		std::shared_ptr<x::expression> parse_equality();
		std::shared_ptr<x::expression> parse_relational();
		std::shared_ptr<x::expression> parse_shift();
		std::shared_ptr<x::expression> parse_additive();
		std::shared_ptr<x::expression> parse_multiplicative();
		std::shared_ptr<x::expression> parse_unary();
		std::shared_ptr<x::expression> parse_postfix();
		bool starts_template_call() const;
		std::shared_ptr<x::expression> parse_closure();
		std::shared_ptr<x::expression> parse_primary();
		std::shared_ptr<x::expression> parse_interpolation(const token &source);
		std::shared_ptr<x::expression> parse_match_expression();
		std::optional<match_pattern> parse_match_pattern();

	private:
		access_modifier_t parse_access_modifier();
		std::shared_ptr<x::attribute_node> parse_attribute();
		std::vector<std::shared_ptr<x::attribute_node>> parse_attributes();
		std::vector<std::shared_ptr<x::expression>> parse_arguments();
		std::shared_ptr<x::parameter_node> parse_parameter();
		std::vector<std::shared_ptr<x::parameter_node>> parse_parameters();

	private:
		x::token get();
		x::token prev() const;
		x::token peek() const;
		bool match(x::token_t type);
		bool match(x::keyword_t keyword);
		bool match(x::operator_t op);
		bool check(x::token_t type) const;
		bool check(x::keyword_t keyword) const;
		bool check(x::operator_t op) const;
		bool is_at_end() const;

	private:
		void error(const std::string &message);

	private:
		class nesting_guard;
		error_handler _report;
		size_t _current = 0;
		size_t _nesting = 0;
		bool _has_error = false;
		std::span<const x::token> _tokens;
	};
}
