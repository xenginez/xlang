/*!
 * \file	symbol_table.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/10
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <map>
#include <stack>
#include <vector>
#include <variant>

#include "ast_node.h"

namespace x
{
	class type_info;
	class scope_info;
	class symbol_info;
	class symbol_table;
	class constant_value;

	class constant_value
	{
	public:
		std::shared_ptr<x::type_info> type;
		std::variant<bool, int64_t, uint64_t, double, std::string> value;
	};

	class type_info : public std::enable_shared_from_this<type_info>
	{
	public:
		struct using_info
		{
			std::shared_ptr<x::type_info> target_type;
		};
		struct array_info
		{
			size_t dimensions;
			std::shared_ptr<x::type_info> element_type;
		};
		struct tuple_info
		{
			std::vector<std::shared_ptr<type_info>> element_types;
		};
		struct class_info
		{
			std::shared_ptr<x::type_info> base_type;
			std::vector<std::shared_ptr<x::type_info>> interface_types;
		};
		struct template_info
		{
			std::vector<std::shared_ptr<x::type_info>> specialization_types;
		};
		struct qualified_info
		{
			x::qualified_t qualifier;
			std::shared_ptr<x::type_info> base_type;
		};
		struct specialization_info
		{
			std::string template_name;
			std::shared_ptr<x::type_info> template_type;
			std::vector<std::shared_ptr<type_info>> types;
		};

	public:
		type_info(std::string_view name, x::type_kind_t kind);

	public:
		size_t size = 0;
		std::string name;
		type_kind_t kind;
		std::shared_ptr<x::ast_node> type;
		std::variant<std::monostate, using_info, array_info, tuple_info, class_info, qualified_info, specialization_info> info;
	};

	class scope_info : public std::enable_shared_from_this<scope_info>
	{
	public:
		scope_info(scope_info *parent = nullptr, std::string_view name = "", std::string_view path = "");
		~scope_info() = default;

	public:
		scope_info *parent() const;
		std::string_view name() const;
		std::string_view path() const;
		std::string fullname() const;
		std::string fullname(std::string_view name) const;
		const std::vector<std::shared_ptr<x::symbol_info>> &symbols() const;

	public:
		bool insert(std::shared_ptr<x::symbol_info> symbol);
		std::shared_ptr<x::symbol_info> lookup(std::string_view name, bool recursive = true) const;
		std::vector<std::shared_ptr<x::symbol_info>> lookup_all(std::string_view name, bool recursive = true) const;

	private:
		std::string _name;
		std::string _path;
		scope_info *_parent;
		std::vector<std::shared_ptr<x::symbol_info>> _symbols;
	};

	class symbol_info : public std::enable_shared_from_this<symbol_info>
	{
	public:
		symbol_info(std::string_view name, x::symbol_kind_t kind);

	public:
		size_t line;
		size_t column;
		std::string name;
		std::string fullname;
		x::symbol_kind_t kind;
		x::qualified_t qualified;
		std::shared_ptr<x::type_info> type;
		x::access_modifier_t access_modifier;
		std::shared_ptr<x::ast_node> declaration;
		scope_info *parent_scope;
		scope_info *defined_scope;
	};

	class symbol_table
	{
	public:
		symbol_table();
		~symbol_table() = default;

	public:
		x::scope_info *enter_scope(std::string_view name, std::string_view path = "");
		void exit_scope();
		x::scope_info *find_scope(std::string_view name) const;
		x::scope_info *global_scope() const;
		x::scope_info *current_scope() const;

	public:
		bool insert_type(std::shared_ptr<x::type_info> type);
		bool insert_symbol(std::shared_ptr<x::symbol_info> symbol);
		std::shared_ptr<x::type_info> lookup_type(std::string_view name);
		std::shared_ptr<x::symbol_info> lookup_symbol(std::string_view name, bool recursive = true) const;
		std::vector<std::shared_ptr<x::symbol_info>> lookup_symbol_all(std::string_view name, bool recursive = true) const;

	public:
		void insert_type_cache(const std::shared_ptr<x::type_node> &node, const std::shared_ptr<x::type_info> &type);
		void insert_symbol_cache(const std::shared_ptr<x::ast_node> &node, const std::shared_ptr<x::symbol_info> &sym);
		std::shared_ptr<x::type_info> lookup_type_cache(const std::shared_ptr<x::type_node> &node);
		std::shared_ptr<x::symbol_info> lookup_symbol_cache(const std::shared_ptr<x::ast_node> &node);

	public:
		std::shared_ptr<x::symbol_info> create_enum(const std::shared_ptr<x::enum_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_using(const std::shared_ptr<x::using_node> &ast_node);
		std::shared_ptr<x::symbol_info> create_class(const std::shared_ptr<x::class_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_variable(const std::shared_ptr<x::variable_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_function(const std::shared_ptr<x::function_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_operator(const std::shared_ptr<x::operator_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_template(const std::shared_ptr<x::template_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_interface(const std::shared_ptr<x::interface_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_namespace(const std::shared_ptr<x::namespace_declaration> &ast_node);
		std::shared_ptr<x::symbol_info> create_local(const std::shared_ptr<x::local_statement> &ast_node);
		std::shared_ptr<x::symbol_info> create_closure(const std::shared_ptr<x::closure_expression> &ast_node);
		std::shared_ptr<x::symbol_info> create_enumvalue(const std::shared_ptr<x::enumvalue_node> &ast_node, const std::shared_ptr<x::symbol_info> &enum_symbol);
		std::shared_ptr<x::symbol_info> create_parameter(const std::shared_ptr<x::parameter_node> &ast_node, const std::shared_ptr<x::symbol_info> &function_symbol);

	public:
		std::string anonymous_name(std::string_view prefix, const std::shared_ptr<x::ast_node> &block) const;
		bool is_same_type(const std::shared_ptr<x::type_info> &a, const std::shared_ptr<x::type_info> &b) const;
		bool can_implicit_convert(const std::shared_ptr<x::type_info> &from, const std::shared_ptr<x::type_info> &to) const;
		std::shared_ptr<x::symbol_info> select_template_specialization(std::shared_ptr<x::type_info> &specialization_type) const;

	private:
		void builtin_types();

	private:
		std::stack<x::scope_info *> _scope_stack;
		std::shared_ptr<x::scope_info> _global_scope;
		std::map<std::string, std::shared_ptr<x::scope_info>> _scopes;
		std::map<std::string_view, std::shared_ptr<x::type_info>> _types;
		std::map<std::shared_ptr<x::type_node>, std::shared_ptr<x::type_info>> _type_caches;
		std::map<std::shared_ptr<x::ast_node>, std::shared_ptr<x::symbol_info>> _symbol_caches;
	};
}
