/*!
 * \file	hir_node.h
 *
 * \author	ZhengYuanQing
 * \date	2026/03/01
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <map>
#include <memory>
#include <vector>
#include <string>
#include <variant>

#include "global.h"

namespace x
{
	class hir_visitor;

	// forward declarations
	class hir_node;
	class hir_type;
	class hir_module;
	class hir_function;
	class hir_parameter;
	class hir_closure;
	class hir_type_ref;
	class hir_enum_decl;
	class hir_class_decl;
	class hir_struct_decl;
	class hir_interface_decl;
	class hir_namespace_decl;
	class hir_statement;
	class hir_block_stmt;
	class hir_local_stmt;
	class hir_if_stmt;
	class hir_while_stmt;
	class hir_do_while_stmt;
	class hir_for_stmt;
	class hir_foreach_stmt;
	class hir_switch_stmt;
	class hir_case_stmt;
	class hir_break_stmt;
	class hir_continue_stmt;
	class hir_return_stmt;
	class hir_tuple_stmt;
	class hir_throw_stmt;
	class hir_try_stmt;
	class hir_catch_stmt;
	class hir_finally_stmt;
	class hir_await_stmt;
	class hir_yield_stmt;
	class hir_defer_stmt;
	class hir_expr_stmt;
	class hir_expression;
	class hir_literal_expr;
	class hir_identifier_expr;
	class hir_binary_expr;
	class hir_unary_expr;
	class hir_assign_expr;
	class hir_ternary_expr;
	class hir_match_expr;
	class hir_call_expr;
	class hir_member_expr;
	class hir_index_expr;
	class hir_array_expr;
	class hir_object_expr;
	class hir_closure_expr;
	class hir_cast_expr;
	class hir_new_expr;
	class hir_this_expr;
	class hir_base_expr;
	class hir_null_expr;
	class hir_sizeof_expr;
	class hir_typeof_expr;
	class hir_tuple_expr;

	// HIR type system
	class hir_type : public std::enable_shared_from_this<hir_type>
	{
	public:
		hir_type(x::basetype_t base_type);
		hir_type(std::string_view name, x::type_kind_t kind);
		~hir_type() = default;

	public:
		size_t size() const;
		bool is_base() const;
		bool is_void() const;
		bool is_bool() const;
		bool is_signed() const;
		bool is_unsigned() const;
		bool is_floating() const;
		bool is_integer() const;
		bool is_reference() const;
		bool is_nullable() const;

	public:
		std::string name;
		std::string fullname;
		x::type_kind_t kind;
		x::basetype_t base_type = x::basetype_t::void_;
		bool nullable = false;

		// for qualified type
		x::qualified_t qualified = x::qualified_t::none_;

		// for array type
		size_t dimensions = 0;
		std::shared_ptr<hir_type> element_type;

		// for tuple type
		std::vector<std::shared_ptr<hir_type>> element_types;

		// for function type
		std::shared_ptr<hir_type> return_type;
		std::vector<std::shared_ptr<hir_type>> param_types;

		// for class/struct type
		std::shared_ptr<hir_type> base_class;
		std::vector<std::shared_ptr<hir_type>> interfaces;
		std::vector<std::pair<std::string, std::shared_ptr<hir_type>>> fields;
		std::vector<std::pair<std::string, std::shared_ptr<hir_type>>> methods;

		// for template type
		std::vector<std::shared_ptr<hir_type>> template_args;
		std::shared_ptr<hir_type> template_def;
	};

	// HIR base node
	class hir_node : public std::enable_shared_from_this<hir_node>
	{
	public:
		hir_node(x::hirnode_t type);
		virtual ~hir_node() = default;

	public:
		virtual void accept(hir_visitor &visitor) = 0;

	public:
		x::hirnode_t kind() const { return _type; }
		size_t line() const { return _line; }
		size_t column() const { return _column; }
		void set_location(size_t line, size_t column)
		{
			_line = line;
			_column = column;
		}

	protected:
		size_t _line = 0;
		size_t _column = 0;
		x::hirnode_t _type;
	};

	// HIR type reference
	class hir_type_ref : public hir_node
	{
	public:
		hir_type_ref();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> resolved_type;
		std::string name;
		std::string fullname;
	};

	// HIR parameter
	class hir_parameter : public hir_node
	{
	public:
		hir_parameter();
		void accept(hir_visitor &visitor) override;

	public:
		std::string name;
		uint32_t index = 0;
		bool is_vararg = false;
		std::shared_ptr<hir_type> type;
		std::shared_ptr<hir_expression> default_value;
	};

	// HIR function
	class hir_function : public hir_node
	{
	public:
		hir_function(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		bool is_external = false;
		bool foreign_static = false;
		bool foreign_threaded = false;
		bool foreign_infer_arguments = false;
		std::uint32_t foreign_fixed_arguments = 0;
		std::string foreign_library;
		std::string foreign_symbol;
		std::string imported_module;
		std::string imported_symbol;
		bool is_imported_member = false;
		bool is_native = false;
		bool is_virtual = false;
		bool is_override = false;
		bool is_static = false;
		bool is_async = false;
		hir_function *generator_body = nullptr;
		std::shared_ptr<hir_type> yield_type;
		bool is_operator = false;
		bool is_constructor = false;
		bool is_abstract = false;
		x::access_modifier_t access = x::access_modifier_t::public_;
		x::qualified_t qualified = x::qualified_t::none_;
		x::operator_t operator_kind = x::operator_t::add_;

		std::shared_ptr<hir_type> return_type;
		std::shared_ptr<hir_parameter> receiver;
		std::vector<std::shared_ptr<hir_parameter>> parameters;
		std::shared_ptr<hir_block_stmt> body;
		std::string source_path;
		std::string debug_name;
		size_t name_line = 0;
		size_t name_column = 0;
		std::vector<std::shared_ptr<hir_type_ref>> template_params;

		// parent class/struct/interface/namespace
		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR closure
	class hir_closure : public hir_node
	{
	public:
		hir_closure();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> return_type;
		std::vector<std::shared_ptr<hir_parameter>> parameters;
		std::shared_ptr<hir_block_stmt> body;
		std::vector<std::string> captures;
	};

	// HIR enum declaration
	class hir_enum_decl : public hir_node
	{
	public:
		hir_enum_decl(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		x::access_modifier_t access = x::access_modifier_t::public_;
		std::shared_ptr<hir_type> type;
		std::map<std::string, std::int32_t> values;
		std::string imported_module;
		std::string imported_symbol;
		bool is_exported = false;
		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR class declaration
	struct hir_interface_binding
	{
		std::shared_ptr<hir_type> type;
		std::vector<hir_function *> methods;
	};

	class hir_class_decl : public hir_node
	{
	public:
		hir_class_decl(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		bool is_final = false;
		bool is_abstract = false;
		std::string imported_module;
		std::string imported_symbol;
		bool is_exported = false;
		x::access_modifier_t access = x::access_modifier_t::public_;
		std::shared_ptr<hir_type> type;
		std::vector<hir_function *> constructors;

		std::shared_ptr<hir_type> base_class;
		std::vector<std::shared_ptr<hir_type>> interfaces;
		std::vector<std::shared_ptr<hir_type_ref>> template_params;

		std::vector<std::shared_ptr<hir_local_stmt>> fields;
		std::vector<std::shared_ptr<hir_function>> methods;
		std::vector<hir_function *> virtual_methods;
		std::vector<hir_interface_binding> interface_bindings;
		std::vector<std::shared_ptr<hir_function>> operators;
		std::vector<std::shared_ptr<hir_class_decl>> nested_classes;
		std::vector<std::shared_ptr<hir_struct_decl>> nested_structs;
		std::vector<std::shared_ptr<hir_enum_decl>> nested_enums;

		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR struct declaration
	class hir_struct_decl : public hir_node
	{
	public:
		hir_struct_decl(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		x::access_modifier_t access = x::access_modifier_t::public_;
		std::shared_ptr<hir_type> type;
		std::string imported_module;
		std::string imported_symbol;
		bool is_exported = false;

		std::vector<std::shared_ptr<hir_type>> interfaces;
		std::vector<std::shared_ptr<hir_type_ref>> template_params;

		std::vector<std::shared_ptr<hir_local_stmt>> fields;
		std::vector<std::shared_ptr<hir_function>> methods;
		std::vector<std::shared_ptr<hir_function>> operators;

		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR interface declaration
	class hir_interface_decl : public hir_node
	{
	public:
		hir_interface_decl(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		x::access_modifier_t access = x::access_modifier_t::public_;
		std::string imported_module;
		std::string imported_symbol;
		bool is_exported = false;
		std::shared_ptr<hir_type> type;

		std::vector<std::shared_ptr<hir_type>> base_interfaces;
		std::vector<std::shared_ptr<hir_type_ref>> template_params;
		std::vector<std::shared_ptr<hir_function>> declared_methods;
		std::vector<std::shared_ptr<hir_function>> methods; // Includes inherited signatures for member lookup.

		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR namespace declaration
	class hir_namespace_decl : public hir_node
	{
	public:
		hir_namespace_decl(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		std::vector<std::shared_ptr<hir_function>> functions;
		std::vector<std::shared_ptr<hir_local_stmt>> variables;
		std::vector<std::shared_ptr<hir_enum_decl>> enums;
		std::vector<std::shared_ptr<hir_class_decl>> classes;
		std::vector<std::shared_ptr<hir_struct_decl>> structs;
		std::vector<std::shared_ptr<hir_interface_decl>> interfaces;
		std::vector<std::shared_ptr<hir_namespace_decl>> namespaces;

		hir_node *parent = nullptr;

	private:
		std::string _name;
		std::string _fullname;
	};

	// HIR module
	class hir_module : public hir_node
	{
	public:
		hir_module(std::string_view name = "");
		void accept(hir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }
		const std::string &path() const { return _path; }
		void set_path(std::string_view path) { _path = path; }

	public:
		void add_function(std::shared_ptr<hir_function> func);
		void add_type(std::shared_ptr<hir_type> type);

		hir_function *find_function(std::string_view fullname) const;
		std::shared_ptr<hir_type> find_type(std::string_view name) const;

	public:
		// imports and usings
		std::vector<std::pair<std::string, std::string>> imports;  // alias -> source
		std::vector<std::pair<std::string, std::shared_ptr<hir_type>>> usings;  // alias -> type

		// Built-in types
		std::shared_ptr<hir_type> type_void;
		std::shared_ptr<hir_type> type_bool;
		std::shared_ptr<hir_type> type_byte;
		std::shared_ptr<hir_type> type_int8;
		std::shared_ptr<hir_type> type_int16;
		std::shared_ptr<hir_type> type_int32;
		std::shared_ptr<hir_type> type_int64;
		std::shared_ptr<hir_type> type_uint8;
		std::shared_ptr<hir_type> type_uint16;
		std::shared_ptr<hir_type> type_uint32;
		std::shared_ptr<hir_type> type_uint64;
		std::shared_ptr<hir_type> type_float16;
		std::shared_ptr<hir_type> type_float32;
		std::shared_ptr<hir_type> type_float64;
		std::shared_ptr<hir_type> type_string;
		std::shared_ptr<hir_type> type_object;

		// declarations
		std::vector<std::shared_ptr<hir_function>> functions;
		hir_function *entry = nullptr;
		hir_function *initializer = nullptr;
		std::vector<std::pair<std::string, hir_function *>> function_exports;
		std::vector<std::pair<std::string, hir_local_stmt *>> global_exports;
		std::vector<std::pair<std::string, std::shared_ptr<hir_type>>> type_alias_exports;
		std::vector<std::string> module_imports;
		std::vector<std::shared_ptr<hir_local_stmt>> globals;
		std::vector<std::shared_ptr<hir_enum_decl>> enums;
		std::vector<std::shared_ptr<hir_class_decl>> classes;
		std::vector<std::shared_ptr<hir_struct_decl>> structs;
		std::vector<std::shared_ptr<hir_interface_decl>> interfaces;
		std::vector<std::shared_ptr<hir_namespace_decl>> namespaces;

		std::map<std::string, std::shared_ptr<hir_type>> types;

	private:
		void init_builtin_types();

	private:
		std::string _name;
		std::string _path;
	};

	// ============================================
	// HIR Statements
	// ============================================

	// HIR statement base
	class hir_statement : public hir_node
	{
	public:
		hir_statement(x::hirnode_t type);
	};

	// HIR block statement
	class hir_block_stmt : public hir_statement
	{
	public:
		hir_block_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::vector<std::shared_ptr<hir_statement>> statements;
	};

	// HIR local variable statement
	class hir_local_stmt : public hir_statement
	{
	public:
		hir_local_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string name;
		std::string imported_module;
		std::string imported_symbol;
		std::shared_ptr<hir_type> type;
		std::shared_ptr<hir_expression> init_value;
		hir_class_decl *declaring_class = nullptr;
		x::access_modifier_t access = x::access_modifier_t::private_;
		x::qualified_t qualified = x::qualified_t::none_;
	};

	// HIR if statement
	class hir_if_stmt : public hir_statement
	{
	public:
		hir_if_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> condition;
		std::shared_ptr<hir_statement> then_branch;
		std::shared_ptr<hir_statement> else_branch;
	};

	// HIR while statement
	class hir_while_stmt : public hir_statement
	{
	public:
		hir_while_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;
		std::shared_ptr<hir_expression> condition;
		std::shared_ptr<hir_statement> body;
	};

	// HIR do-while statement
	class hir_do_while_stmt : public hir_statement
	{
	public:
		hir_do_while_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;
		std::shared_ptr<hir_statement> body;
		std::shared_ptr<hir_expression> condition;
	};

	// HIR for statement
	class hir_for_stmt : public hir_statement
	{
	public:
		hir_for_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;
		std::shared_ptr<hir_statement> init;
		std::shared_ptr<hir_expression> condition;
		std::shared_ptr<hir_expression> increment;
		std::shared_ptr<hir_statement> body;
	};

	// HIR foreach statement
	class hir_foreach_stmt : public hir_statement
	{
	public:
		hir_foreach_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;
		std::shared_ptr<hir_local_stmt> value_variable;
		std::shared_ptr<hir_local_stmt> index_variable;
		std::shared_ptr<hir_expression> iterable;
		std::shared_ptr<hir_expression> range_end;
		bool range_inclusive = false;
		std::shared_ptr<hir_statement> body;
	};

	// HIR switch statement
	class hir_switch_stmt : public hir_statement
	{
	public:
		hir_switch_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> condition;
		std::vector<std::shared_ptr<hir_case_stmt>> cases;
		std::shared_ptr<hir_block_stmt> default_case;
	};

	// HIR case statement
	class hir_case_stmt : public hir_statement
	{
	public:
		hir_case_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::vector<std::shared_ptr<hir_expression>> values;
		std::shared_ptr<hir_block_stmt> body;
	};

	// HIR break statement
	class hir_break_stmt : public hir_statement
	{
	public:
		hir_break_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;  // optional label for labeled break
	};

	// HIR continue statement
	class hir_continue_stmt : public hir_statement
	{
	public:
		hir_continue_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string label;  // optional label for labeled continue
	};

	// HIR return statement
	class hir_return_stmt : public hir_statement
	{
	public:
		hir_return_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> value;
	};

	// HIR throw statement
	class hir_tuple_stmt : public hir_statement
	{
	public:
		hir_tuple_stmt() : hir_statement(hirnode_t::stmt_tuple) {}
		void accept(hir_visitor &visitor) override;

		std::vector<std::shared_ptr<hir_expression>> targets;
		std::shared_ptr<hir_expression> value;
	};

	class hir_throw_stmt : public hir_statement
	{
	public:
		hir_throw_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> exception;
	};

	// HIR try statement
	class hir_try_stmt : public hir_statement
	{
	public:
		hir_try_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_block_stmt> try_block;
		std::vector<std::shared_ptr<hir_catch_stmt>> catch_blocks;
		std::shared_ptr<hir_finally_stmt> finally_block;
	};

	// HIR catch statement
	class hir_catch_stmt : public hir_statement
	{
	public:
		hir_catch_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::string exception_name;
		std::shared_ptr<hir_type> exception_type;
		std::shared_ptr<hir_block_stmt> body;
	};

	// HIR finally statement
	class hir_finally_stmt : public hir_statement
	{
	public:
		hir_finally_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_block_stmt> body;
	};

	// HIR await statement
	class hir_await_stmt : public hir_statement
	{
	public:
		hir_await_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> expression;
	};

	// HIR yield statement
	class hir_yield_stmt : public hir_statement
	{
	public:
		hir_yield_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> value;
	};

	// HIR defer statement
	class hir_defer_stmt : public hir_statement
	{
	public:
		hir_defer_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_statement> body;
	};

	// HIR expression statement
	class hir_expr_stmt : public hir_statement
	{
	public:
		hir_expr_stmt();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> expression;
	};

	// ============================================
	// HIR Expressions
	// ============================================

	// HIR expression base
	class hir_expression : public hir_node
	{
	public:
		hir_expression(x::hirnode_t type);

	public:
		std::shared_ptr<hir_type> result_type;
		bool is_lvalue = false;
		bool is_constexpr = false;
	};

	// HIR literal expression
	class hir_literal_expr : public hir_expression
	{
	public:
		hir_literal_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::variant<bool, int64_t, uint64_t, double, std::string> value;
		x::basetype_t literal_type = x::basetype_t::int32_;
	};

	// HIR identifier expression
	class hir_identifier_expr : public hir_expression
	{
	public:
		hir_identifier_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::string name;
		std::string fullname;
		hir_node *resolved = nullptr;  // resolved to local/param/global/field
	};

	// HIR binary expression
	class hir_binary_expr : public hir_expression
	{
	public:
		hir_binary_expr();
		void accept(hir_visitor &visitor) override;

	public:
		x::operator_t op;
		std::shared_ptr<hir_expression> left;
		std::shared_ptr<hir_expression> right;
	};

	// HIR unary expression
	class hir_unary_expr : public hir_expression
	{
	public:
		hir_unary_expr();
		void accept(hir_visitor &visitor) override;

	public:
		x::operator_t op;
		bool is_prefix = true;
		std::shared_ptr<hir_expression> operand;
	};

	// HIR assignment expression
	class hir_assign_expr : public hir_expression
	{
	public:
		hir_assign_expr();
		void accept(hir_visitor &visitor) override;

	public:
		x::operator_t op = x::operator_t::assign_;
		std::shared_ptr<hir_expression> target;
		std::shared_ptr<hir_expression> value;
	};

	// HIR ternary expression
	class hir_ternary_expr : public hir_expression
	{
	public:
		hir_ternary_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> condition;
		std::shared_ptr<hir_expression> then_expr;
		std::shared_ptr<hir_expression> else_expr;
	};

	struct hir_match_pattern
	{
		std::shared_ptr<hir_local_stmt> binding;
		std::shared_ptr<hir_expression> value;
		std::shared_ptr<hir_expression> range_end;
		bool range_inclusive = false;
		std::vector<hir_match_pattern> elements;
	};

	class hir_match_expr : public hir_expression
	{
	public:
		hir_match_expr();
		void accept(hir_visitor &visitor) override;
		struct arm
		{
			hir_match_pattern pattern;
			std::shared_ptr<hir_expression> guard;
			std::shared_ptr<hir_expression> result;
		};
		std::shared_ptr<hir_expression> subject;
		std::vector<arm> arms;
	};

	// HIR call expression
	class hir_call_expr : public hir_expression
	{
	public:
		hir_call_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> callee;
		std::shared_ptr<hir_expression> receiver;
		std::vector<std::shared_ptr<hir_expression>> arguments;
		std::vector<std::shared_ptr<hir_type>> template_args;
		hir_function *resolved_function = nullptr;
		bool direct_dispatch = false;
		bool indirect = false;
	};

	// HIR member expression
	class hir_member_expr : public hir_expression
	{
	public:
		hir_member_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> object;
		std::string member_name;
		hir_node *resolved_member = nullptr;
		std::uint32_t field_index = 0;
		bool is_dynamic = false;
	};

	// HIR index expression
	class hir_index_expr : public hir_expression
	{
	public:
		hir_index_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> object;
		std::shared_ptr<hir_expression> index;
	};

	// HIR array expression
	class hir_array_expr : public hir_expression
	{
	public:
		hir_array_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> element_type;
		std::vector<std::shared_ptr<hir_expression>> elements;
	};

	// HIR object expression
	class hir_object_expr : public hir_expression
	{
	public:
		hir_object_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> object_type;
		std::vector<std::pair<std::string, std::shared_ptr<hir_expression>>> fields;
	};

	// HIR closure expression
	class hir_closure_expr : public hir_expression
	{
	public:
		hir_closure_expr();
		void accept(hir_visitor &visitor) override;

	public:
		hir_function *target = nullptr;
		std::vector<std::shared_ptr<hir_expression>> captures;
	};

	// HIR cast expression
	class hir_cast_expr : public hir_expression
	{
	public:
		hir_cast_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_expression> operand;
		std::shared_ptr<hir_type> target_type;
		bool is_implicit = false;
		cast_mode mode = cast_mode::checked_;
	};

	// HIR new expression
	class hir_new_expr : public hir_expression
	{
	public:
		hir_new_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> target_type;
		std::vector<std::shared_ptr<hir_expression>> arguments;
		std::shared_ptr<hir_object_expr> initializer;
		bool is_array = false;
		std::shared_ptr<hir_expression> array_size;
		hir_function *constructor = nullptr;
	};

	// HIR this expression
	class hir_this_expr : public hir_expression
	{
	public:
		hir_this_expr();
		void accept(hir_visitor &visitor) override;

	public:
		hir_node *resolved_class = nullptr;
	};

	// HIR base expression
	class hir_base_expr : public hir_expression
	{
	public:
		hir_base_expr();
		void accept(hir_visitor &visitor) override;

	public:
		hir_node *resolved_base_class = nullptr;
	};

	// HIR null expression
	class hir_null_expr : public hir_expression
	{
	public:
		hir_null_expr();
		void accept(hir_visitor &visitor) override;
	};

	// HIR sizeof expression
	class hir_sizeof_expr : public hir_expression
	{
	public:
		hir_sizeof_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> target_type;
		std::shared_ptr<hir_expression> target_expr;
	};

	// HIR typeof expression
	class hir_typeof_expr : public hir_expression
	{
	public:
		hir_typeof_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::shared_ptr<hir_type> target_type;
		std::shared_ptr<hir_expression> target_expr;
	};

	// HIR tuple expression
	class hir_tuple_expr : public hir_expression
	{
	public:
		hir_tuple_expr();
		void accept(hir_visitor &visitor) override;

	public:
		std::vector<std::shared_ptr<hir_expression>> elements;
	};

	// ============================================
	// HIR Visitor
	// ============================================

	class hir_visitor
	{
	public:
		virtual ~hir_visitor() = default;

	public:
		// Module and declarations
		virtual void visit(hir_module &node) = 0;
		virtual void visit(hir_function &node) = 0;
		virtual void visit(hir_parameter &node) = 0;
		virtual void visit(hir_closure &node) = 0;
		virtual void visit(hir_type_ref &node) = 0;
		virtual void visit(hir_enum_decl &node) = 0;
		virtual void visit(hir_class_decl &node) = 0;
		virtual void visit(hir_struct_decl &node) = 0;
		virtual void visit(hir_interface_decl &node) = 0;
		virtual void visit(hir_namespace_decl &node) = 0;

		// Statements
		virtual void visit(hir_block_stmt &node) = 0;
		virtual void visit(hir_local_stmt &node) = 0;
		virtual void visit(hir_if_stmt &node) = 0;
		virtual void visit(hir_while_stmt &node) = 0;
		virtual void visit(hir_do_while_stmt &node) = 0;
		virtual void visit(hir_for_stmt &node) = 0;
		virtual void visit(hir_foreach_stmt &node) = 0;
		virtual void visit(hir_switch_stmt &node) = 0;
		virtual void visit(hir_case_stmt &node) = 0;
		virtual void visit(hir_break_stmt &node) = 0;
		virtual void visit(hir_continue_stmt &node) = 0;
		virtual void visit(hir_return_stmt &node) = 0;
		virtual void visit(hir_tuple_stmt &node) = 0;
		virtual void visit(hir_throw_stmt &node) = 0;
		virtual void visit(hir_try_stmt &node) = 0;
		virtual void visit(hir_catch_stmt &node) = 0;
		virtual void visit(hir_finally_stmt &node) = 0;
		virtual void visit(hir_await_stmt &node) = 0;
		virtual void visit(hir_yield_stmt &node) = 0;
		virtual void visit(hir_defer_stmt &node) = 0;
		virtual void visit(hir_expr_stmt &node) = 0;

		// Expressions
		virtual void visit(hir_literal_expr &node) = 0;
		virtual void visit(hir_identifier_expr &node) = 0;
		virtual void visit(hir_binary_expr &node) = 0;
		virtual void visit(hir_unary_expr &node) = 0;
		virtual void visit(hir_assign_expr &node) = 0;
		virtual void visit(hir_ternary_expr &node) = 0;
		virtual void visit(hir_match_expr &node) = 0;
		virtual void visit(hir_call_expr &node) = 0;
		virtual void visit(hir_member_expr &node) = 0;
		virtual void visit(hir_index_expr &node) = 0;
		virtual void visit(hir_array_expr &node) = 0;
		virtual void visit(hir_object_expr &node) = 0;
		virtual void visit(hir_closure_expr &node) = 0;
		virtual void visit(hir_cast_expr &node) = 0;
		virtual void visit(hir_new_expr &node) = 0;
		virtual void visit(hir_this_expr &node) = 0;
		virtual void visit(hir_base_expr &node) = 0;
		virtual void visit(hir_null_expr &node) = 0;
		virtual void visit(hir_sizeof_expr &node) = 0;
		virtual void visit(hir_typeof_expr &node) = 0;
		virtual void visit(hir_tuple_expr &node) = 0;
	};

}
