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

namespace llvm
{
	class Module;
	class LLVMContext;
}

namespace x
{
	class type_info;

	class code_generation : public ast_visitor
	{
	private:
		struct private_p;

	public:
		using base_t = ast_visitor;

	public:
		code_generation();
		~code_generation() override;

	public:
		std::shared_ptr<llvm::Module> generate(const std::shared_ptr<x::program_node> &ast,
											   const std::shared_ptr<x::symbol_table> &table,
											   const std::shared_ptr<llvm::LLVMContext> &context);

	public:
		// Program and declarations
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

	private:
		private_p *_p;
	};
}