/*!
 * \file	desugar.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/28
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include "ast_visitor.h"

namespace x
{
	class desugar : public x::scope_visitor
	{
	public:
		using base_t = x::scope_visitor;

	public:
		desugar() = default;
		~desugar() = default;

	public:
		void process(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table);

	public:
		void visit(foreach_statement &node) override;
		void visit(defer_statement &node) override;
		void visit(await_statement &node) override;
		void visit(yield_statement &node) override;
		void visit(tuple_statement &node) override;
		void visit(return_statement &node) override;
		void visit(object_expression &node) override;
		void visit(member_expression &node) override;
		void visit(ternary_expression &node) override;
		void visit(closure_expression &node) override;

	private:
		// 语法糖展开函数
		std::shared_ptr<x::ast_node> desugar_foreach(x::foreach_statement &node);
		std::shared_ptr<x::ast_node> desugar_defer(x::defer_statement &node);
		std::shared_ptr<x::ast_node> desugar_closure(x::closure_expression &node);
		std::shared_ptr<x::ast_node> desugar_async(x::await_statement &node);
		std::shared_ptr<x::ast_node> desugar_yield(x::yield_statement &node);
		std::shared_ptr<x::ast_node> desugar_tuple_destructure(x::tuple_statement &node);
		std::shared_ptr<x::ast_node> desugar_multi_return(x::return_statement &node);
		std::shared_ptr<x::ast_node> desugar_object_initializer(x::object_expression &node);
		std::shared_ptr<x::ast_node> desugar_method_call(x::member_expression &node);
		std::shared_ptr<x::ast_node> desugar_null_check(x::ternary_expression &node);

		// 辅助函数
		std::string generate_temp_name();
		std::shared_ptr<x::ast_node> create_iterator_pattern(
			const std::string &collection,
			const std::string &iterator,
			const std::string &index,
			const std::shared_ptr<x::ast_node> &body,
			size_t line,
			size_t column);
		std::shared_ptr<x::class_declaration> create_closure_class(
			x::closure_expression &node,
			const std::vector<std::string> &captures);
		std::shared_ptr<x::class_declaration> create_state_machine_class(
			const std::shared_ptr<x::type_node> &return_type,
			const std::shared_ptr<x::ast_node> &body,
			size_t line,
			size_t column);

	private:
		size_t _temp_counter = 0;
		std::shared_ptr<x::symbol_table> _table;
		std::vector<std::shared_ptr<x::ast_node>> _deferred_statements;
	};
}
