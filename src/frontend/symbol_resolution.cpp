#include "symbol_resolution.h"

void x::symbol_resolution::resolve(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table)
{
	_table = symbol_table;

	ast->accept(*this);
}

void x::symbol_resolution::visit(using_node &node)
{
	_table->create_using(std::static_pointer_cast<x::using_node>(node.shared_from_this()));
}

void x::symbol_resolution::visit(enum_declaration &node)
{
	auto sym = _table->create_enum(std::static_pointer_cast<x::enum_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(class_declaration &node)
{
	auto sym = _table->create_class(std::static_pointer_cast<x::class_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(variable_declaration &node)
{
	_table->create_variable(std::static_pointer_cast<x::variable_declaration>(node.shared_from_this()));
}

void x::symbol_resolution::visit(function_declaration &node)
{
	auto sym = _table->create_function(std::static_pointer_cast<x::function_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(operator_declaration &node)
{
	auto sym = _table->create_operator(std::static_pointer_cast<x::operator_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(template_declaration &node)
{
	/// TODO: 暂不处理模板
}

void x::symbol_resolution::visit(interface_declaration &node)
{
	auto sym = _table->create_interface(std::static_pointer_cast<x::interface_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(namespace_declaration &node)
{
	auto sym = _table->create_namespace(std::static_pointer_cast<x::namespace_declaration>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}

void x::symbol_resolution::visit(local_statement &node)
{
	_table->create_local(std::static_pointer_cast<x::local_statement>(node.shared_from_this()));
}

void x::symbol_resolution::visit(closure_expression &node)
{
	auto sym = _table->create_closure(std::static_pointer_cast<x::closure_expression>(node.shared_from_this()));

	base_t::visit(node);

	sym->defined_scope = _table->find_scope(sym->fullname);
}
