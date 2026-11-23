#include "ast_node.h"

#include "ast_visitor.h"

void x::program_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::base_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::array_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::tuple_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::scope_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::function_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::template_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::qualified_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::identifier_type::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::attribute_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::enumvalue_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::parameter_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::enum_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::class_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::struct_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::variable_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::function_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::operator_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::template_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::interface_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::namespace_declaration::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::block_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::local_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::closure_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::if_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::while_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::do_while_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::for_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::foreach_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::switch_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::case_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::break_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::continue_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::return_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::throw_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::try_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::catch_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::finally_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::using_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::import_node::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::await_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::yield_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::defer_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::tuple_statement::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::binary_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::unary_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::assignment_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::ternary_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::call_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::member_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::index_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::array_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::tuple_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::object_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::identifier_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::cast_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::new_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::this_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::base_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::null_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::true_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::false_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::integer_literal::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::unsigned_literal::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::floating_literal::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::string_literal::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::interpolation_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}

void x::match_expression::accept(ast_visitor &visitor)
{
	visitor.visit(*this);
}
