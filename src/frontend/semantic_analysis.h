/*!
 * \file	semantic_analysis.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/11
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <set>
#include <map>
#include <variant>

#include "ast_visitor.h"

namespace x
{
	class semantic_analysis : public x::scope_visitor
	{
	public:
		using base_t = x::scope_visitor;

	public:
		semantic_analysis() = default;
		~semantic_analysis() = default;

	public:
		void analyze(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(program_node &node) override;

	public:
		void visit(variable_declaration &node) override;
		void visit(function_declaration &node) override;
		void visit(operator_declaration &node) override;
		void visit(class_declaration &node) override;
		void visit(template_declaration &node) override;

	public:
		void visit(local_statement &node) override;
		void visit(assignment_expression &node) override;
		void visit(binary_expression &node) override;
		void visit(unary_expression &node) override;
		void visit(identifier_expression &node) override;
		void visit(return_statement &node) override;
		void visit(try_statement &node) override;
		void visit(catch_statement &node) override;
		void visit(throw_statement &node) override;
		void visit(block_statement &node) override;

	private:
		// 异常处理检查
		void check_exception_handling(const std::shared_ptr<x::ast_node> &node);
		bool is_in_try_block() const;
		bool is_exception_handled(const std::shared_ptr<x::type_info> &exception_type) const;

		// 变量使用检查
		void mark_variable_used(const std::string &name);
		void mark_variable_initialized(const std::string &name);
		void check_variable_initialized(const std::string &name, size_t line, size_t column);
		void check_unused_variables();

		// 常量检查
		void check_const_assignment(const std::shared_ptr<x::ast_node> &target, size_t line, size_t column);
		bool is_const_qualified(const std::shared_ptr<x::type_info> &type) const;

		// 整数运算检查
		void check_division_by_zero(const std::shared_ptr<x::ast_node> &divisor, size_t line, size_t column);
		void check_integer_overflow(x::operator_t op, const std::shared_ptr<x::ast_node> &left, const std::shared_ptr<x::ast_node> &right, size_t line, size_t column);

		// 返回值检查
		void check_function_return_paths(const std::shared_ptr<x::ast_node> &body, const std::shared_ptr<x::type_info> &return_type, const std::string &function_name);
		bool all_paths_return(const std::shared_ptr<x::ast_node> &node);
		bool has_return_statement(const std::shared_ptr<x::ast_node> &node);

		// 模板实例化检查
		void check_template_instantiation(const std::shared_ptr<x::template_declaration> &node);
		void check_template_constraints(const std::shared_ptr<x::type_info> &type, const std::shared_ptr<x::template_declaration> &template_decl);

		// 辅助函数
		void enter_function_scope(const std::string &name, const std::shared_ptr<x::type_info> &return_type);
		void exit_function_scope();
		void enter_try_block();
		void exit_try_block();
		void add_catch_clause(const std::shared_ptr<x::type_info> &exception_type);

	private:
		struct variable_info
		{
			bool is_used = false;
			bool is_initialized = false;
			bool is_const = false;
			size_t line = 0;
			size_t column = 0;
			std::string name;
		};

		struct function_context
		{
			std::string name;
			std::shared_ptr<x::type_info> return_type;
			bool has_return = false;
		};

		struct exception_context
		{
			bool in_try_block = false;
			std::vector<std::shared_ptr<x::type_info>> caught_exceptions;
		};

	private:
		std::shared_ptr<x::symbol_table> _table;
		std::map<std::string, variable_info> _variables;
		std::vector<function_context> _function_stack;
		std::vector<exception_context> _exception_stack;
	};
}
