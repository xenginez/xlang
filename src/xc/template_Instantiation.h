/*!
 * \file	template_Instantiation.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/15
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <set>

#include "ast_visitor.h"

namespace x
{
	class template_instantiation : public x::copy_visitor
	{
	public:
		using base_t = x::copy_visitor;

	public:
		template_instantiation() = default;
		~template_instantiation() = default;

	public:
		std::shared_ptr<x::template_declaration> instantiate(
			const std::shared_ptr<x::template_declaration> &decl,
			const std::shared_ptr<x::template_type> &type,
			const std::shared_ptr<x::symbol_table> &table);

	public:
		void visit(using_node &node) override;
		void visit(identifier_type &node) override;

	private:
		bool uses_template_types(
			const std::shared_ptr<x::function_declaration> &func,
			const std::set<std::string> &template_params);

		bool uses_template_types(
			const std::shared_ptr<x::operator_declaration> &op,
			const std::set<std::string> &template_params);

		bool type_uses_template(
			const std::shared_ptr<x::type_node> &type,
			const std::set<std::string> &template_params);

	private:
		std::shared_ptr<x::symbol_table> _table;
	};
}
