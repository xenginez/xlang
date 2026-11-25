#include "hir_node.h"

#include <algorithm>

// hir_type implementation
x::hir_type::hir_type(x::basetype_t base_type)
	: kind(x::type_kind_t::base_), base_type(base_type)
{
	switch (base_type)
	{
	case x::basetype_t::void_:
		name = "void";
		break;
	case x::basetype_t::bool_:
		name = "bool";
		break;
	case x::basetype_t::byte_:
		name = "byte";
		break;
	case x::basetype_t::int8_:
		name = "int8";
		break;
	case x::basetype_t::int16_:
		name = "int16";
		break;
	case x::basetype_t::int32_:
		name = "int32";
		break;
	case x::basetype_t::int64_:
		name = "int64";
		break;
	case x::basetype_t::uint8_:
		name = "uint8";
		break;
	case x::basetype_t::uint16_:
		name = "uint16";
		break;
	case x::basetype_t::uint32_:
		name = "uint32";
		break;
	case x::basetype_t::uint64_:
		name = "uint64";
		break;
	case x::basetype_t::float16_:
		name = "float16";
		break;
	case x::basetype_t::float32_:
		name = "float32";
		break;
	case x::basetype_t::float64_:
		name = "float64";
		break;
	case x::basetype_t::string_:
		name = "string";
		break;
	case x::basetype_t::object_:
		name = "object";
		break;
	case x::basetype_t::cptr_:
		name = "cptr";
		break;
	}
	fullname = name;
}

x::hir_type::hir_type(std::string_view name, x::type_kind_t kind)
	: name(name), fullname(name), kind(kind)
{
}

size_t x::hir_type::size() const
{
	if (kind == x::type_kind_t::base_)
	{
		switch (base_type)
		{
		case x::basetype_t::void_:
			return 0;
		case x::basetype_t::bool_:
			return 1;
		case x::basetype_t::byte_:
			return 1;
		case x::basetype_t::int8_:
			return 1;
		case x::basetype_t::int16_:
			return 2;
		case x::basetype_t::int32_:
			return 4;
		case x::basetype_t::int64_:
			return 8;
		case x::basetype_t::uint8_:
			return 1;
		case x::basetype_t::uint16_:
			return 2;
		case x::basetype_t::uint32_:
			return 4;
		case x::basetype_t::uint64_:
			return 8;
		case x::basetype_t::float16_:
			return 2;
		case x::basetype_t::float32_:
			return 4;
		case x::basetype_t::float64_:
			return 8;
		case x::basetype_t::string_:
			return 8; // pointer size
		case x::basetype_t::object_:
			return 8; // pointer size
		case x::basetype_t::cptr_:
			return sizeof(void *);
		}
	}
	else if (kind == x::type_kind_t::array_)
	{
		return 8; // array reference
	}
	else if (kind == x::type_kind_t::tuple_ || kind == x::type_kind_t::struct_)
	{
		size_t total = 0;
		for (const auto &elem : element_types)
		{
			total += elem->size();
		}
		return total;
	}
	else if (kind == x::type_kind_t::class_ || kind == x::type_kind_t::interface_)
	{
		return 8; // object reference
	}
	return 8; // default pointer size
}

bool x::hir_type::is_base() const
{
	return kind == x::type_kind_t::base_;
}

bool x::hir_type::is_void() const
{
	return kind == x::type_kind_t::base_ && base_type == x::basetype_t::void_;
}

bool x::hir_type::is_bool() const
{
	return kind == x::type_kind_t::base_ && base_type == x::basetype_t::bool_;
}

bool x::hir_type::is_signed() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::int8_:
	case x::basetype_t::int16_:
	case x::basetype_t::int32_:
	case x::basetype_t::int64_:
		return true;
	default:
		return false;
	}
}

bool x::hir_type::is_unsigned() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::byte_:
	case x::basetype_t::uint8_:
	case x::basetype_t::uint16_:
	case x::basetype_t::uint32_:
	case x::basetype_t::uint64_:
		return true;
	default:
		return false;
	}
}

bool x::hir_type::is_floating() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::float16_:
	case x::basetype_t::float32_:
	case x::basetype_t::float64_:
		return true;
	default:
		return false;
	}
}

bool x::hir_type::is_integer() const
{
	return is_signed() || is_unsigned();
}

bool x::hir_type::is_reference() const
{
	if (kind == x::type_kind_t::class_ ||
		kind == x::type_kind_t::interface_ ||
		kind == x::type_kind_t::array_)
	{
		return true;
	}
	if (kind == x::type_kind_t::base_)
	{
		return base_type == x::basetype_t::string_ || base_type == x::basetype_t::object_;
	}
	return false;
}

bool x::hir_type::is_nullable() const
{
	return nullable || is_reference();
}

// hir_node implementation
x::hir_node::hir_node(x::hirnode_t type)
	: _type(type)
{
}

// hir_type_ref implementation
x::hir_type_ref::hir_type_ref()
	: hir_node(x::hirnode_t::type_ref)
{
}

void x::hir_type_ref::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_parameter implementation
x::hir_parameter::hir_parameter()
	: hir_node(x::hirnode_t::parameter)
{
}

void x::hir_parameter::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_function implementation
x::hir_function::hir_function(std::string_view name)
	: hir_node(x::hirnode_t::function), _name(name)
{
}

void x::hir_function::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_closure implementation
x::hir_closure::hir_closure()
	: hir_node(x::hirnode_t::closure)
{
}

void x::hir_closure::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_enum_decl implementation
x::hir_enum_decl::hir_enum_decl(std::string_view name)
	: hir_node(x::hirnode_t::enum_decl), _name(name)
{
}

void x::hir_enum_decl::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_class_decl implementation
x::hir_class_decl::hir_class_decl(std::string_view name)
	: hir_node(x::hirnode_t::class_decl), _name(name)
{
}

void x::hir_class_decl::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_struct_decl implementation
x::hir_struct_decl::hir_struct_decl(std::string_view name)
	: hir_node(x::hirnode_t::struct_decl), _name(name)
{
}

void x::hir_struct_decl::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_interface_decl implementation
x::hir_interface_decl::hir_interface_decl(std::string_view name)
	: hir_node(x::hirnode_t::interface_decl), _name(name)
{
}

void x::hir_interface_decl::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_namespace_decl implementation
x::hir_namespace_decl::hir_namespace_decl(std::string_view name)
	: hir_node(x::hirnode_t::namespace_decl), _name(name)
{
}

void x::hir_namespace_decl::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_module implementation
x::hir_module::hir_module(std::string_view name)
	: hir_node(x::hirnode_t::module), _name(name)
{
	init_builtin_types();
}

void x::hir_module::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

void x::hir_module::init_builtin_types()
{
	type_void = std::make_shared<hir_type>(x::basetype_t::void_);
	type_bool = std::make_shared<hir_type>(x::basetype_t::bool_);
	type_byte = std::make_shared<hir_type>(x::basetype_t::byte_);
	type_int8 = std::make_shared<hir_type>(x::basetype_t::int8_);
	type_int16 = std::make_shared<hir_type>(x::basetype_t::int16_);
	type_int32 = std::make_shared<hir_type>(x::basetype_t::int32_);
	type_int64 = std::make_shared<hir_type>(x::basetype_t::int64_);
	type_uint8 = std::make_shared<hir_type>(x::basetype_t::uint8_);
	type_uint16 = std::make_shared<hir_type>(x::basetype_t::uint16_);
	type_uint32 = std::make_shared<hir_type>(x::basetype_t::uint32_);
	type_uint64 = std::make_shared<hir_type>(x::basetype_t::uint64_);
	type_float16 = std::make_shared<hir_type>(x::basetype_t::float16_);
	type_float32 = std::make_shared<hir_type>(x::basetype_t::float32_);
	type_float64 = std::make_shared<hir_type>(x::basetype_t::float64_);
	type_string = std::make_shared<hir_type>(x::basetype_t::string_);
	type_object = std::make_shared<hir_type>(x::basetype_t::object_);

	types["void"] = type_void;
	types["bool"] = type_bool;
	types["byte"] = type_byte;
	types["int8"] = type_int8;
	types["int16"] = type_int16;
	types["int32"] = type_int32;
	types["int64"] = type_int64;
	types["uint8"] = type_uint8;
	types["uint16"] = type_uint16;
	types["uint32"] = type_uint32;
	types["uint64"] = type_uint64;
	types["float16"] = type_float16;
	types["float32"] = type_float32;
	types["float64"] = type_float64;
	types["string"] = type_string;
	types["object"] = type_object;
	types["cptr"] = std::make_shared<hir_type>(x::basetype_t::cptr_);
}

void x::hir_module::add_function(std::shared_ptr<hir_function> func)
{
	functions.push_back(std::move(func));
}

void x::hir_module::add_type(std::shared_ptr<hir_type> type)
{
	types[type->fullname] = std::move(type);
}

x::hir_function *x::hir_module::find_function(std::string_view fullname) const
{
	for (const auto &func : functions)
	{
		if (func->fullname() == fullname)
		{
			return func.get();
		}
	}
	return nullptr;
}

std::shared_ptr<x::hir_type> x::hir_module::find_type(std::string_view name) const
{
	auto it = types.find(std::string(name));
	if (it != types.end())
	{
		return it->second;
	}
	return nullptr;
}

// ============================================
// HIR Statements Implementation
// ============================================

// hir_statement implementation
x::hir_statement::hir_statement(x::hirnode_t type)
	: hir_node(type)
{
}

// hir_block_stmt implementation
x::hir_block_stmt::hir_block_stmt()
	: hir_statement(x::hirnode_t::stmt_block)
{
}

void x::hir_block_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_local_stmt implementation
x::hir_local_stmt::hir_local_stmt()
	: hir_statement(x::hirnode_t::stmt_local)
{
}

void x::hir_local_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_if_stmt implementation
x::hir_if_stmt::hir_if_stmt()
	: hir_statement(x::hirnode_t::stmt_if)
{
}

void x::hir_if_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_while_stmt implementation
x::hir_while_stmt::hir_while_stmt()
	: hir_statement(x::hirnode_t::stmt_while)
{
}

void x::hir_while_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_do_while_stmt implementation
x::hir_do_while_stmt::hir_do_while_stmt()
	: hir_statement(x::hirnode_t::stmt_do_while)
{
}

void x::hir_do_while_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_for_stmt implementation
x::hir_for_stmt::hir_for_stmt()
	: hir_statement(x::hirnode_t::stmt_for)
{
}

void x::hir_for_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_foreach_stmt implementation
x::hir_foreach_stmt::hir_foreach_stmt()
	: hir_statement(x::hirnode_t::stmt_foreach)
{
}

void x::hir_foreach_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_switch_stmt implementation
x::hir_switch_stmt::hir_switch_stmt()
	: hir_statement(x::hirnode_t::stmt_switch)
{
}

void x::hir_switch_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_case_stmt implementation
x::hir_case_stmt::hir_case_stmt()
	: hir_statement(x::hirnode_t::stmt_case)
{
}

void x::hir_case_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_break_stmt implementation
x::hir_break_stmt::hir_break_stmt()
	: hir_statement(x::hirnode_t::stmt_break)
{
}

void x::hir_break_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_continue_stmt implementation
x::hir_continue_stmt::hir_continue_stmt()
	: hir_statement(x::hirnode_t::stmt_continue)
{
}

void x::hir_continue_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_return_stmt implementation
x::hir_return_stmt::hir_return_stmt()
	: hir_statement(x::hirnode_t::stmt_return)
{
}

void x::hir_return_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

void x::hir_tuple_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_throw_stmt implementation
x::hir_throw_stmt::hir_throw_stmt()
	: hir_statement(x::hirnode_t::stmt_throw)
{
}

void x::hir_throw_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_try_stmt implementation
x::hir_try_stmt::hir_try_stmt()
	: hir_statement(x::hirnode_t::stmt_try)
{
}

void x::hir_try_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_catch_stmt implementation
x::hir_catch_stmt::hir_catch_stmt()
	: hir_statement(x::hirnode_t::stmt_catch)
{
}

void x::hir_catch_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_finally_stmt implementation
x::hir_finally_stmt::hir_finally_stmt()
	: hir_statement(x::hirnode_t::stmt_finally)
{
}

void x::hir_finally_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_await_stmt implementation
x::hir_await_stmt::hir_await_stmt()
	: hir_statement(x::hirnode_t::stmt_await)
{
}

void x::hir_await_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_yield_stmt implementation
x::hir_yield_stmt::hir_yield_stmt()
	: hir_statement(x::hirnode_t::stmt_yield)
{
}

void x::hir_yield_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_defer_stmt implementation
x::hir_defer_stmt::hir_defer_stmt()
	: hir_statement(x::hirnode_t::stmt_defer)
{
}

void x::hir_defer_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_expr_stmt implementation
x::hir_expr_stmt::hir_expr_stmt()
	: hir_statement(x::hirnode_t::stmt_expr)
{
}

void x::hir_expr_stmt::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// ============================================
// HIR Expressions Implementation
// ============================================

// hir_expression implementation
x::hir_expression::hir_expression(x::hirnode_t type)
	: hir_node(type)
{
}

// hir_literal_expr implementation
x::hir_literal_expr::hir_literal_expr()
	: hir_expression(x::hirnode_t::expr_literal)
{
}

void x::hir_literal_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_identifier_expr implementation
x::hir_identifier_expr::hir_identifier_expr()
	: hir_expression(x::hirnode_t::expr_identifier)
{
	is_lvalue = true;
}

void x::hir_identifier_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_binary_expr implementation
x::hir_binary_expr::hir_binary_expr()
	: hir_expression(x::hirnode_t::expr_binary)
{
}

void x::hir_binary_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_unary_expr implementation
x::hir_unary_expr::hir_unary_expr()
	: hir_expression(x::hirnode_t::expr_unary)
{
}

void x::hir_unary_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_assign_expr implementation
x::hir_assign_expr::hir_assign_expr()
	: hir_expression(x::hirnode_t::expr_assign)
{
}

void x::hir_assign_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_ternary_expr implementation
x::hir_ternary_expr::hir_ternary_expr()
	: hir_expression(x::hirnode_t::expr_ternary)
{
}

void x::hir_ternary_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

x::hir_match_expr::hir_match_expr() : hir_expression(hirnode_t::expr_match)
{
}

void x::hir_match_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_call_expr implementation
x::hir_call_expr::hir_call_expr()
	: hir_expression(x::hirnode_t::expr_call)
{
}

void x::hir_call_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_member_expr implementation
x::hir_member_expr::hir_member_expr()
	: hir_expression(x::hirnode_t::expr_member)
{
	is_lvalue = true;
}

void x::hir_member_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_index_expr implementation
x::hir_index_expr::hir_index_expr()
	: hir_expression(x::hirnode_t::expr_index)
{
	is_lvalue = true;
}

void x::hir_index_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_array_expr implementation
x::hir_array_expr::hir_array_expr()
	: hir_expression(x::hirnode_t::expr_array)
{
}

void x::hir_array_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_object_expr implementation
x::hir_object_expr::hir_object_expr()
	: hir_expression(x::hirnode_t::expr_object)
{
}

void x::hir_object_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_closure_expr implementation
x::hir_closure_expr::hir_closure_expr()
	: hir_expression(x::hirnode_t::expr_closure)
{
}

void x::hir_closure_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_cast_expr implementation
x::hir_cast_expr::hir_cast_expr()
	: hir_expression(x::hirnode_t::expr_cast)
{
}

void x::hir_cast_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_new_expr implementation
x::hir_new_expr::hir_new_expr()
	: hir_expression(x::hirnode_t::expr_new)
{
}

void x::hir_new_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_this_expr implementation
x::hir_this_expr::hir_this_expr()
	: hir_expression(x::hirnode_t::expr_this)
{
	is_lvalue = true;
}

void x::hir_this_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_base_expr implementation
x::hir_base_expr::hir_base_expr()
	: hir_expression(x::hirnode_t::expr_base)
{
}

void x::hir_base_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_null_expr implementation
x::hir_null_expr::hir_null_expr()
	: hir_expression(x::hirnode_t::expr_null)
{
	is_constexpr = true;
}

void x::hir_null_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_sizeof_expr implementation
x::hir_sizeof_expr::hir_sizeof_expr()
	: hir_expression(x::hirnode_t::expr_sizeof)
{
	is_constexpr = true;
}

void x::hir_sizeof_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_typeof_expr implementation
x::hir_typeof_expr::hir_typeof_expr()
	: hir_expression(x::hirnode_t::expr_typeof)
{
}

void x::hir_typeof_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}

// hir_tuple_expr implementation
x::hir_tuple_expr::hir_tuple_expr()
	: hir_expression(x::hirnode_t::expr_tuple)
{
}

void x::hir_tuple_expr::accept(hir_visitor &visitor)
{
	visitor.visit(*this);
}
