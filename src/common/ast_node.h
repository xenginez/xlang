/*!
 * \file	ast_node.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/07
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <memory>
#include <optional>
#include <vector>
#include <string>

#include "global.h"

namespace x
{
	class ast_visitor;

	class ast_node;
	class program_node;
	class using_node;
	class import_node;
	class type_node;
	class base_type;
	class array_type;
	class scope_type;
	class tuple_type;
	class function_type;
	class template_type;
	class qualified_type;
	class identifier_type;
	class attribute_node;
	class enumvalue_node;
	class parameter_node;
	class declaration;
	class enum_declaration;
	class class_declaration;
	class struct_declaration;
	class variable_declaration;
	class function_declaration;
	class operator_declaration;
	class template_declaration;
	class interface_declaration;
	class namespace_declaration;
	class statement;
	class block_statement;
	class local_statement;
	class closure_expression;
	class if_statement;
	class while_statement;
	class do_while_statement;
	class for_statement;
	class foreach_statement;
	class switch_statement;
	class case_statement;
	class break_statement;
	class continue_statement;
	class return_statement;
	class throw_statement;
	class try_statement;
	class catch_statement;
	class finally_statement;
	class await_statement;
	class yield_statement;
	class defer_statement;
	class tuple_statement;
	class expression;
	class binary_expression;
	class unary_expression;
	class assignment_expression;
	class ternary_expression;
	class call_expression;
	class member_expression;
	class index_expression;
	class array_expression;
	class tuple_expression;
	class object_expression;
	class identifier_expression;
	class literal_expression;
	class cast_expression;
	class new_expression;
	class this_expression;
	class base_expression;
	class null_expression;
	class true_expression;
	class false_expression;
	class integer_literal;
	class unsigned_literal;
	class floating_literal;
	class string_literal;
	class interpolation_expression;
	class match_expression;

	class ast_node : public std::enable_shared_from_this<ast_node>
	{
	public:
		ast_node(x::astnode_t type_node, size_t line, size_t column)
			: _type(type_node), _line(line), _column(column) {}
		virtual ~ast_node() = default;

	public:
		virtual void accept(ast_visitor &visitor) = 0;

	public:
		x::astnode_t ast_type() const { return _type; }
		size_t line() const { return _line; }
		size_t column() const { return _column; }

	protected:
		size_t _line;
		size_t _column;
		x::astnode_t _type;
	};

	class program_node : public ast_node
	{
	public:
		program_node(std::string_view path, size_t line, size_t column) : ast_node(x::astnode_t::program, line, column), _path(path) {}
		std::vector<std::shared_ptr<ast_node>> nodes;
		void accept(ast_visitor &visitor) override;

	public:
		std::string_view path() const { return _path; }

	private:
		std::string _path;
	};

	class import_node : public ast_node
	{
	public:
		import_node(size_t line, size_t column) : ast_node(x::astnode_t::import_node, line, column) {}
		std::string alias;
		std::string source;
		std::string version;
		std::optional<std::string> hash;
		std::optional<std::string> header;
		arch_t arch = arch_t::none;
		platform_t platform = platform_t::none;
		import_t import_type = import_t::source_;
		void accept(ast_visitor &visitor) override;
	};

	class type_node : public ast_node
	{
	public:
		type_node(x::astnode_t type_kind, size_t line, size_t column) : ast_node(type_kind, line, column) {}
	};

	class base_type : public type_node
	{
	public:
		base_type(x::basetype_t type_kind, size_t line, size_t column) : type_node(x::astnode_t::base_type, line, column), type_kind(type_kind) {}
		x::basetype_t type_kind;
		void accept(ast_visitor &visitor) override;
	};

	class array_type : public type_node
	{
	public:
		array_type(size_t line, size_t column) : type_node(x::astnode_t::array_type, line, column) {}
		std::shared_ptr<type_node> element_type;
		size_t dimensions = 0;
		bool has_fixed_length = false;
		void accept(ast_visitor &visitor) override;
	};

	class tuple_type : public type_node
	{
	public:
		tuple_type(size_t line, size_t column) : type_node(x::astnode_t::tuple_type, line, column) {}
		std::vector<std::shared_ptr<type_node>> element_types;
		void accept(ast_visitor &visitor) override;
	};

	class scope_type : public type_node
	{
	public:
		scope_type(size_t line, size_t column) : type_node(x::astnode_t::scope_type, line, column) {}
		std::shared_ptr<type_node> left_type;
		std::shared_ptr<type_node> right_type;
		void accept(ast_visitor &visitor) override;
	};

	class function_type : public type_node
	{
	public:
		function_type(size_t line, size_t column) : type_node(x::astnode_t::function_type, line, column) {}
		std::shared_ptr<type_node> return_type;
		std::vector<std::shared_ptr<type_node>> parameter_types;
		void accept(ast_visitor &visitor) override;
	};

	class template_type : public type_node
	{
	public:
		template_type(size_t line, size_t column) : type_node(x::astnode_t::template_type, line, column) {}
		std::shared_ptr<type_node> identifier;
		std::vector<std::shared_ptr<type_node>> type_arguments;
		void accept(ast_visitor &visitor) override;
	};

	class qualified_type : public type_node
	{
	public:
		qualified_type(size_t line, size_t column) : type_node(x::astnode_t::qualified_type, line, column) {}
		qualified_t qualifier;
		std::shared_ptr<type_node> base_type;
		void accept(ast_visitor &visitor) override;
	};

	class identifier_type : public type_node
	{
	public:
		identifier_type(size_t line, size_t column) : type_node(x::astnode_t::identifier_type, line, column) {}
		std::string name;
		void accept(ast_visitor &visitor) override;
	};

	class attribute_node : public ast_node
	{
	public:
		attribute_node(size_t line, size_t column) : ast_node(x::astnode_t::attribute_node, line, column) {}
		std::string name;
		std::shared_ptr<expression> argument;
		void accept(ast_visitor &visitor) override;
	};

	class enumvalue_node : public ast_node
	{
	public:
		enumvalue_node(size_t line, size_t column) : ast_node(x::astnode_t::enumvalue_node, line, column) {}
		std::string name;
		std::shared_ptr<expression> value;
		void accept(ast_visitor &visitor) override;
	};

	class parameter_node : public ast_node
	{
	public:
		parameter_node(size_t line, size_t column) : ast_node(x::astnode_t::parameter_node, line, column) {}
		std::string name;
		size_t name_line = 0;
		size_t name_column = 0;
		std::shared_ptr<x::type_node> type;
		void accept(ast_visitor &visitor) override;
	};

	class declaration : public ast_node
	{
	public:
		declaration(x::astnode_t type_node, size_t line, size_t column) : ast_node(type_node, line, column) {}
		std::vector<std::shared_ptr<attribute_node>> attributes;
		access_modifier_t access_modifier;
		size_t name_line = 0;
		size_t name_column = 0;
		size_t start_line = 0;
		size_t start_column = 0;
		size_t end_line = 0;
		size_t end_column = 0;
	};

	class using_node : public declaration
	{
	public:
		using_node(size_t line, size_t column) : declaration(x::astnode_t::using_node, line, column) {}
		std::string name;
		std::shared_ptr<x::type_node> alias;
		void accept(ast_visitor &visitor) override;
	};

	class enum_declaration : public declaration
	{
	public:
		enum_declaration(size_t line, size_t column) : declaration(x::astnode_t::enum_declaration, line, column) {}
		std::string name;
		std::vector<std::shared_ptr<enumvalue_node>> values;
		void accept(ast_visitor &visitor) override;
	};

	class class_declaration : public declaration
	{
	public:
		class_declaration(size_t line, size_t column) : declaration(x::astnode_t::class_declaration, line, column) {}
		std::string name;
		bool is_final = false;
		bool is_abstract = false;
		std::shared_ptr<x::type_node> base_class;
		std::vector<std::shared_ptr<x::type_node>> interfaces;
		std::vector<std::shared_ptr<x::ast_node>> members;
		void accept(ast_visitor &visitor) override;
	};

	class struct_declaration : public declaration
	{
	public:
		struct_declaration(size_t line, size_t column) : declaration(x::astnode_t::struct_declaration, line, column) {}
		std::string name;
		std::shared_ptr<x::type_node> base_struct;
		std::vector<std::shared_ptr<x::variable_declaration>> variables;
		void accept(ast_visitor &visitor) override;
	};

	class variable_declaration : public declaration
	{
	public:
		variable_declaration(size_t line, size_t column) : declaration(x::astnode_t::variable_declaration, line, column) {}
		std::string name;
		bool is_const = false;
		bool is_thread_local = false;
		std::shared_ptr<x::type_node> type;
		std::shared_ptr<x::expression> initializer;
		void accept(ast_visitor &visitor) override;
	};

	class function_declaration : public declaration
	{
	public:
		function_declaration(size_t line, size_t column) : declaration(x::astnode_t::function_declaration, line, column) {}
		std::string name;
		bool is_constructor = false;
		bool is_generator = false;
		qualified_t qualifiers = qualified_t::none_;
		std::shared_ptr<x::type_node> return_type;
		std::vector<std::shared_ptr<x::parameter_node>> parameters;
		std::shared_ptr<x::ast_node> body;
		void accept(ast_visitor &visitor) override;

	protected:
		function_declaration(astnode_t kind, size_t line, size_t column) : declaration(kind, line, column) {}
	};

	class operator_declaration : public function_declaration
	{
	public:
		operator_declaration(size_t line, size_t column) : function_declaration(x::astnode_t::operator_declaration, line, column) {}
		x::operator_t operator_kind;
		void accept(ast_visitor &visitor) override;
	};

	class template_declaration : public declaration
	{
	public:
		struct parameter
		{
			std::shared_ptr<x::type_node> name;
			std::vector<std::shared_ptr<x::type_node>> bounds;
		};

		template_declaration(size_t line, size_t column) : declaration(x::astnode_t::template_declaration, line, column) {}
		struct source_range
		{
			std::size_t first_line = 0;
			std::size_t first_column = 0;
			std::size_t last_line = 0;
			std::size_t last_column = 0;
		};
		source_range source;
		std::string name;
		std::vector<parameter> parameters;
		std::shared_ptr<x::function_declaration> function;
		std::shared_ptr<x::declaration> nominal;
		std::shared_ptr<x::type_node> base_class;
		std::vector<std::shared_ptr<x::type_node>> interfaces;
		std::vector<std::shared_ptr<x::ast_node>> members;
		void accept(ast_visitor &visitor) override;
	};

	class interface_declaration : public declaration
	{
	public:
		interface_declaration(size_t line, size_t column) : declaration(x::astnode_t::interface_declaration, line, column) {}
		std::string name;
		std::vector<std::shared_ptr<x::type_node>> bases;
		std::vector<std::shared_ptr<ast_node>> members;
		void accept(ast_visitor &visitor) override;
	};

	class namespace_declaration : public declaration
	{
	public:
		namespace_declaration(size_t line, size_t column) : declaration(x::astnode_t::namespace_declaration, line, column) {}
		std::string name;
		std::vector<std::shared_ptr<ast_node>> members;
		void accept(ast_visitor &visitor) override;
	};

	class statement : public ast_node
	{
	public:
		statement(x::astnode_t type_node, size_t line, size_t column) : ast_node(type_node, line, column) {}
	};

	class block_statement : public statement
	{
	public:
		block_statement(size_t line, size_t column) : statement(x::astnode_t::block_statement, line, column) {}
		std::vector<std::shared_ptr<ast_node>> statements;
		void accept(ast_visitor &visitor) override;
	};

	class local_statement : public statement
	{
	public:
		local_statement(size_t line, size_t column) : statement(x::astnode_t::local_statement, line, column) {}
		std::string name;
		size_t name_line = 0;
		size_t name_column = 0;
		bool is_const = false;
		std::shared_ptr<x::type_node> type;
		std::shared_ptr<x::expression> initializer;
		void accept(ast_visitor &visitor) override;
	};

	class if_statement : public statement
	{
	public:
		if_statement(size_t line, size_t column) : statement(x::astnode_t::if_statement, line, column) {}
		std::shared_ptr<ast_node> condition;
		std::shared_ptr<ast_node> then_branch;
		std::shared_ptr<ast_node> else_branch;
		void accept(ast_visitor &visitor) override;
	};

	class while_statement : public statement
	{
	public:
		while_statement(size_t line, size_t column) : statement(x::astnode_t::while_statement, line, column) {}
		std::string label;
		std::shared_ptr<ast_node> condition;
		std::shared_ptr<ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class do_while_statement : public statement
	{
	public:
		do_while_statement(size_t line, size_t column) : statement(x::astnode_t::do_while_statement, line, column) {}
		std::string label;
		std::shared_ptr<ast_node> body;
		std::shared_ptr<ast_node> condition;
		void accept(ast_visitor &visitor) override;
	};

	class for_statement : public statement
	{
	public:
		for_statement(size_t line, size_t column) : statement(x::astnode_t::for_statement, line, column) {}
		std::string label;
		std::shared_ptr<x::ast_node> init;
		std::shared_ptr<x::ast_node> condition;
		std::shared_ptr<x::ast_node> increment;
		std::shared_ptr<x::ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class foreach_statement : public statement
	{
	public:
		foreach_statement(size_t line, size_t column) : statement(x::astnode_t::foreach_statement, line, column) {}
		std::string label;
		std::string iterator;
		std::string index;
		std::shared_ptr<ast_node> collection;
		std::shared_ptr<ast_node> range_end;
		bool range_inclusive = false;
		std::shared_ptr<ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class switch_statement : public statement
	{
	public:
		switch_statement(size_t line, size_t column) : statement(x::astnode_t::switch_statement, line, column) {}
		std::shared_ptr<ast_node> expression;
		std::vector<std::shared_ptr<case_statement>> cases;
		void accept(ast_visitor &visitor) override;
	};

	class case_statement : public statement
	{
	public:
		case_statement(size_t line, size_t column) : statement(x::astnode_t::case_statement, line, column) {}
		std::vector<std::shared_ptr<expression>> values;
		std::shared_ptr<block_statement> body;
		void accept(ast_visitor &visitor) override;
	};

	class break_statement : public statement
	{
	public:
		break_statement(size_t line, size_t column) : statement(x::astnode_t::break_statement, line, column) {}
		std::string label;
		void accept(ast_visitor &visitor) override;
	};

	class continue_statement : public statement
	{
	public:
		continue_statement(size_t line, size_t column) : statement(x::astnode_t::continue_statement, line, column) {}
		std::string label;
		void accept(ast_visitor &visitor) override;
	};

	class return_statement : public statement
	{
	public:
		return_statement(size_t line, size_t column) : statement(x::astnode_t::return_statement, line, column) {}
		std::vector<std::shared_ptr<ast_node>> expressions;
		void accept(ast_visitor &visitor) override;
	};

	class throw_statement : public statement
	{
	public:
		throw_statement(size_t line, size_t column) : statement(x::astnode_t::throw_statement, line, column) {}
		std::shared_ptr<ast_node> expression;
		void accept(ast_visitor &visitor) override;
	};

	class try_statement : public statement
	{
	public:
		try_statement(size_t line, size_t column) : statement(x::astnode_t::try_statement, line, column) {}
		std::shared_ptr<ast_node> body;
		std::vector<std::shared_ptr<ast_node>> catch_clauses;
		std::shared_ptr<ast_node> finally_clause;
		void accept(ast_visitor &visitor) override;
	};

	class catch_statement : public statement
	{
	public:
		catch_statement(size_t line, size_t column) : statement(x::astnode_t::catch_statement, line, column) {}
		std::string exception_var;
		std::shared_ptr<x::type_node> exception_type;
		std::shared_ptr<x::ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class finally_statement : public statement
	{
	public:
		finally_statement(size_t line, size_t column) : statement(x::astnode_t::finally_statement, line, column) {}
		std::shared_ptr<ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class await_statement : public statement
	{
	public:
		await_statement(size_t line, size_t column) : statement(x::astnode_t::await_statement, line, column) {}
		std::shared_ptr<ast_node> expression;
		void accept(ast_visitor &visitor) override;
	};

	class yield_statement : public statement
	{
	public:
		yield_statement(size_t line, size_t column) : statement(x::astnode_t::yield_statement, line, column) {}
		std::shared_ptr<ast_node> expression;
		void accept(ast_visitor &visitor) override;
	};

	class defer_statement : public statement
	{
	public:
		defer_statement(size_t line, size_t column) : statement(x::astnode_t::defer_statement, line, column) {}
		std::shared_ptr<ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class tuple_statement : public statement
	{
	public:
		tuple_statement(size_t line, size_t column) : statement(x::astnode_t::tuple_statement, line, column) {}
		std::vector<std::shared_ptr<ast_node>> elements;
		std::shared_ptr<ast_node> initializer;
		void accept(ast_visitor &visitor) override;
	};

	class expression : public statement
	{
	public:
		expression(x::astnode_t type_node, size_t line, size_t column) : statement(type_node, line, column) {}
	};

	class binary_expression : public expression
	{
	public:
		binary_expression(size_t line, size_t column) : expression(x::astnode_t::binary_expression, line, column) {}
		std::shared_ptr<ast_node> left;
		x::operator_t op;
		std::shared_ptr<ast_node> right;
		void accept(ast_visitor &visitor) override;
	};

	class unary_expression : public expression
	{
	public:
		unary_expression(size_t line, size_t column) : expression(x::astnode_t::unary_expression, line, column) {}
		x::operator_t op;
		bool is_prefix = true;
		std::shared_ptr<ast_node> operand;
		void accept(ast_visitor &visitor) override;
	};

	class assignment_expression : public expression
	{
	public:
		assignment_expression(size_t line, size_t column) : expression(x::astnode_t::assignment_expression, line, column) {}
		std::shared_ptr<ast_node> target;
		x::operator_t op;
		std::shared_ptr<ast_node> value;
		void accept(ast_visitor &visitor) override;
	};

	class ternary_expression : public expression
	{
	public:
		ternary_expression(size_t line, size_t column) : expression(x::astnode_t::ternary_expression, line, column) {}
		std::shared_ptr<ast_node> condition;
		std::shared_ptr<ast_node> true_expr;
		std::shared_ptr<ast_node> false_expr;
		void accept(ast_visitor &visitor) override;
	};

	class call_expression : public expression
	{
	public:
		call_expression(size_t line, size_t column) : expression(x::astnode_t::call_expression, line, column) {}
		std::shared_ptr<ast_node> callee;
		std::vector<std::shared_ptr<expression>> arguments;
		std::vector<std::shared_ptr<type_node>> type_arguments;
		void accept(ast_visitor &visitor) override;
	};

	class member_expression : public expression
	{
	public:
		member_expression(size_t line, size_t column) : expression(x::astnode_t::member_expression, line, column) {}
		std::shared_ptr<ast_node> object;
		std::string member;
		size_t name_line = 0;
		size_t name_column = 0;
		void accept(ast_visitor &visitor) override;
	};

	class index_expression : public expression
	{
	public:
		index_expression(size_t line, size_t column) : expression(x::astnode_t::index_expression, line, column) {}
		std::shared_ptr<ast_node> object;
		std::shared_ptr<ast_node> index;
		void accept(ast_visitor &visitor) override;
	};

	class array_expression : public expression
	{
	public:
		array_expression(size_t line, size_t column) : expression(x::astnode_t::array_expression, line, column) {}
		std::vector<std::shared_ptr<expression>> elements;
		void accept(ast_visitor &visitor) override;
	};

	class tuple_expression : public expression
	{
	public:
		tuple_expression(size_t line, size_t column) : expression(x::astnode_t::tuple_expression, line, column) {}
		std::vector<std::shared_ptr<expression>> elements;
		void accept(ast_visitor &visitor) override;
	};

	class object_expression : public expression
	{
	public:
		object_expression(size_t line, size_t column) : expression(x::astnode_t::object_expression, line, column) {}
		std::vector<std::pair<std::string, std::shared_ptr<x::ast_node>>> members;
		void accept(ast_visitor &visitor) override;
	};

	class closure_expression : public expression
	{
	public:
		closure_expression(size_t line, size_t column) : expression(x::astnode_t::closure_expression, line, column) {}
		std::shared_ptr<x::type_node> return_type;
		std::vector<std::shared_ptr<x::parameter_node>> parameters;
		struct capture
		{
			std::string name;
			std::size_t line;
			std::size_t column;
		};
		std::vector<capture> capture_list;
		std::shared_ptr<x::ast_node> body;
		void accept(ast_visitor &visitor) override;
	};

	class identifier_expression : public expression
	{
	public:
		identifier_expression(size_t line, size_t column) : expression(x::astnode_t::identifier_expression, line, column) {}
		std::string name;
		void accept(ast_visitor &visitor) override;
	};

	class cast_expression : public expression
	{
	public:
		cast_expression(size_t line, size_t column) : expression(x::astnode_t::cast_expression, line, column) {}
		cast_mode mode = cast_mode::checked_;
		std::shared_ptr<x::type_node> target_type;
		std::shared_ptr<ast_node> operand;
		void accept(ast_visitor &visitor) override;
	};

	class new_expression : public expression
	{
	public:
		new_expression(size_t line, size_t column) : expression(x::astnode_t::new_expression, line, column) {}
		std::shared_ptr<x::type_node> type;
		std::vector<std::shared_ptr<expression>> arguments;
		void accept(ast_visitor &visitor) override;
	};

	class this_expression : public expression
	{
	public:
		this_expression(size_t line, size_t column) : expression(x::astnode_t::this_expression, line, column) {}
		void accept(ast_visitor &visitor) override;
	};

	class base_expression : public expression
	{
	public:
		base_expression(size_t line, size_t column) : expression(x::astnode_t::base_expression, line, column) {}
		void accept(ast_visitor &visitor) override;
	};

	class null_expression : public expression
	{
	public:
		null_expression(size_t line, size_t column) : expression(x::astnode_t::null_expression, line, column) {}
		void accept(ast_visitor &visitor) override;
	};

	class true_expression : public expression
	{
	public:
		true_expression(size_t line, size_t column) : expression(x::astnode_t::true_expression, line, column) {}
		void accept(ast_visitor &visitor) override;
	};

	class false_expression : public expression
	{
	public:
		false_expression(size_t line, size_t column) : expression(x::astnode_t::false_expression, line, column) {}
		void accept(ast_visitor &visitor) override;
	};

	class integer_literal : public expression
	{
	public:
		integer_literal(size_t line, size_t column) : expression(x::astnode_t::integer_literal, line, column) {}
		int64_t value;
		void accept(ast_visitor &visitor) override;
	};

	class unsigned_literal : public expression
	{
	public:
		unsigned_literal(size_t line, size_t column) : expression(x::astnode_t::unsigned_literal, line, column) {}
		uint64_t value;
		void accept(ast_visitor &visitor) override;
	};

	class floating_literal : public expression
	{
	public:
		floating_literal(size_t line, size_t column) : expression(x::astnode_t::floating_literal, line, column) {}
		double value;
		void accept(ast_visitor &visitor) override;
	};

	class string_literal : public expression
	{
	public:
		string_literal(size_t line, size_t column) : expression(x::astnode_t::string_literal, line, column) {}
		std::string value;
		void accept(ast_visitor &visitor) override;
	};

	class interpolation_expression : public expression
	{
	public:
		interpolation_expression(size_t line, size_t column)
			: expression(astnode_t::interpolation_expression, line, column) {}
		std::vector<std::shared_ptr<expression>> parts;
		void accept(ast_visitor &visitor) override;
	};

	struct match_pattern
	{
		std::string binding;
		std::shared_ptr<expression> value;
		std::shared_ptr<expression> range_end;
		bool range_inclusive = false;
		std::vector<match_pattern> elements;
	};

	class match_expression : public expression
	{
	public:
		match_expression(size_t line, size_t column) : expression(astnode_t::match_expression, line, column) {}
		struct arm
		{
			match_pattern pattern;
			std::shared_ptr<expression> guard;
			std::shared_ptr<expression> result;
		};
		std::shared_ptr<expression> subject;
		std::vector<arm> arms;
		void accept(ast_visitor &visitor) override;
	};
}
