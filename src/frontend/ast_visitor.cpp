#include "ast_visitor.h"

void x::ast_visitor::visit(ast_node &node)
{
	node.accept(*this);
}

void x::ast_visitor::visit(program_node &node)
{
	for (auto &stmt : node.nodes)
	{
		if (stmt)
		{
			stmt->accept(*this);
		}
	}
}

void x::ast_visitor::visit(using_node &node)
{
}

void x::ast_visitor::visit(import_node &node)
{
}

void x::ast_visitor::visit(base_type &node)
{
}

void x::ast_visitor::visit(array_type &node)
{
	if (node.element_type)
	{
		node.element_type->accept(*this);
	}
}

void x::ast_visitor::visit(scope_type &node)
{
	if (node.left_type)
	{
		node.left_type->accept(*this);
	}
	if (node.right_type)
	{
		node.right_type->accept(*this);
	}
}

void x::ast_visitor::visit(tuple_type &node)
{
	for (auto &elem_type : node.element_types)
	{
		if (elem_type)
		{
			elem_type->accept(*this);
		}
	}
}

void x::ast_visitor::visit(function_type &node)
{
	if (node.return_type)
	{
		node.return_type->accept(*this);
	}
	for (auto &param_type : node.parameter_types)
	{
		if (param_type)
		{
			param_type->accept(*this);
		}
	}
}

void x::ast_visitor::visit(template_type &node)
{
	if (node.identifier)
	{
		node.identifier->accept(*this);
	}

	for (auto &type_arg : node.type_arguments)
	{
		if (type_arg)
		{
			type_arg->accept(*this);
		}
	}
}

void x::ast_visitor::visit(qualified_type &node)
{
	if (node.base_type)
	{
		node.base_type->accept(*this);
	}
}

void x::ast_visitor::visit(identifier_type &node)
{
}

void x::ast_visitor::visit(attribute_node &node)
{
	if (node.argument)
	{
		node.argument->accept(*this);
	}
}

void x::ast_visitor::visit(enumvalue_node &node)
{
	if (node.value)
	{
		node.value->accept(*this);
	}
}

void x::ast_visitor::visit(parameter_node &node)
{
	if (node.type)
	{
		node.type->accept(*this);
	}
}

void x::ast_visitor::visit(enum_declaration &node)
{
	for (auto &value : node.values)
	{
		if (value)
		{
			value->accept(*this);
		}
	}
}

void x::ast_visitor::visit(class_declaration &node)
{
	if (node.base_class)
	{
		node.base_class->accept(*this);
	}

	for (auto &interface : node.interfaces)
	{
		if (interface)
		{
			interface->accept(*this);
		}
	}

	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
		}
	}
}

void x::ast_visitor::visit(struct_declaration &node)
{
	if (node.base_struct)
	{
		node.base_struct->accept(*this);
	}

	for (auto &variable : node.variables)
	{
		if (variable)
		{
			variable->accept(*this);
		}
	}
}

void x::ast_visitor::visit(variable_declaration &node)
{
	if (node.type)
	{
		node.type->accept(*this);
	}

	if (node.initializer)
	{
		node.initializer->accept(*this);
	}
}

void x::ast_visitor::visit(function_declaration &node)
{
	if (node.return_type)
	{
		node.return_type->accept(*this);
	}

	for (auto &it : node.parameters)
	{
		it->accept(*this);
	}

	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(operator_declaration &node)
{
	if (node.return_type)
	{
		node.return_type->accept(*this);
	}

	for (auto &it : node.parameters)
	{
		it->accept(*this);
	}

	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(template_declaration &node)
{
	// Template bodies are visited in the context of their specialization.
}

void x::ast_visitor::visit(interface_declaration &node)
{
	for (auto &base : node.bases)
		base->accept(*this);
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
		}
	}
}

void x::ast_visitor::visit(namespace_declaration &node)
{
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
		}
	}
}

void x::ast_visitor::visit(block_statement &node)
{
	for (auto &stmt : node.statements)
	{
		if (stmt)
		{
			stmt->accept(*this);
		}
	}
}

void x::ast_visitor::visit(local_statement &node)
{
	if (node.type)
	{
		node.type->accept(*this);
	}
	if (node.initializer)
	{
		node.initializer->accept(*this);
	}
}

void x::ast_visitor::visit(closure_expression &node)
{
	if (node.return_type)
	{
		node.return_type->accept(*this);
	}

	for (auto &it : node.parameters)
	{
		it->accept(*this);
	}

	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(if_statement &node)
{
	if (node.condition)
	{
		node.condition->accept(*this);
	}
	if (node.then_branch)
	{
		node.then_branch->accept(*this);
	}
	if (node.else_branch)
	{
		node.else_branch->accept(*this);
	}
}

void x::ast_visitor::visit(while_statement &node)
{
	if (node.condition)
	{
		node.condition->accept(*this);
	}
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(do_while_statement &node)
{
	if (node.body)
	{
		node.body->accept(*this);
	}
	if (node.condition)
	{
		node.condition->accept(*this);
	}
}

void x::ast_visitor::visit(for_statement &node)
{
	if (node.init)
	{
		node.init->accept(*this);
	}
	if (node.condition)
	{
		node.condition->accept(*this);
	}
	if (node.increment)
	{
		node.increment->accept(*this);
	}
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(foreach_statement &node)
{
	if (node.collection)
	{
		node.collection->accept(*this);
	}
	if (node.range_end)
		node.range_end->accept(*this);
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(switch_statement &node)
{
	if (node.expression)
	{
		node.expression->accept(*this);
	}
	for (auto &case_stmt : node.cases)
	{
		if (case_stmt)
		{
			case_stmt->accept(*this);
		}
	}
}

void x::ast_visitor::visit(case_statement &node)
{
	for (const auto &value : node.values)
		value->accept(*this);
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(break_statement &node)
{
}

void x::ast_visitor::visit(continue_statement &node)
{
}

void x::ast_visitor::visit(return_statement &node)
{
	for (auto &node : node.expressions)
	{
		if (node)
		{
			node->accept(*this);
		}
	}
}

void x::ast_visitor::visit(throw_statement &node)
{
	if (node.expression)
	{
		node.expression->accept(*this);
	}
}

void x::ast_visitor::visit(try_statement &node)
{
	if (node.body)
	{
		node.body->accept(*this);
	}
	for (auto &catch_clause : node.catch_clauses)
	{
		if (catch_clause)
		{
			catch_clause->accept(*this);
		}
	}
	if (node.finally_clause)
	{
		node.finally_clause->accept(*this);
	}
}

void x::ast_visitor::visit(catch_statement &node)
{
	if (node.exception_type)
	{
		node.exception_type->accept(*this);
	}

	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(finally_statement &node)
{
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(await_statement &node)
{
	if (node.expression)
	{
		node.expression->accept(*this);
	}
}

void x::ast_visitor::visit(yield_statement &node)
{
	if (node.expression)
	{
		node.expression->accept(*this);
	}
}

void x::ast_visitor::visit(defer_statement &node)
{
	if (node.body)
	{
		node.body->accept(*this);
	}
}

void x::ast_visitor::visit(tuple_statement &node)
{
	for (auto &elem : node.elements)
	{
		if (elem)
		{
			elem->accept(*this);
		}
	}

	if (node.initializer)
	{
		node.initializer->accept(*this);
	}
}

void x::ast_visitor::visit(binary_expression &node)
{
	if (node.left)
	{
		node.left->accept(*this);
	}
	if (node.right)
	{
		node.right->accept(*this);
	}
}

void x::ast_visitor::visit(unary_expression &node)
{
	if (node.operand)
	{
		node.operand->accept(*this);
	}
}

void x::ast_visitor::visit(assignment_expression &node)
{
	if (node.target)
	{
		node.target->accept(*this);
	}
	if (node.value)
	{
		node.value->accept(*this);
	}
}

void x::ast_visitor::visit(ternary_expression &node)
{
	if (node.condition)
	{
		node.condition->accept(*this);
	}
	if (node.true_expr)
	{
		node.true_expr->accept(*this);
	}
	if (node.false_expr)
	{
		node.false_expr->accept(*this);
	}
}

void x::ast_visitor::visit(call_expression &node)
{
	if (node.callee)
	{
		node.callee->accept(*this);
	}
	for (const auto &type : node.type_arguments)
		type->accept(*this);
	for (auto &arg : node.arguments)
	{
		if (arg)
		{
			arg->accept(*this);
		}
	}
}

void x::ast_visitor::visit(member_expression &node)
{
	if (node.object)
	{
		node.object->accept(*this);
	}
}

void x::ast_visitor::visit(index_expression &node)
{
	if (node.object)
	{
		node.object->accept(*this);
	}
	if (node.index)
	{
		node.index->accept(*this);
	}
}

void x::ast_visitor::visit(array_expression &node)
{
	for (const auto &element : node.elements)
		element->accept(*this);
}

void x::ast_visitor::visit(tuple_expression &node)
{
	for (const auto &element : node.elements)
		element->accept(*this);
}

void x::ast_visitor::visit(object_expression &node)
{
	for (auto &member : node.members)
	{
		if (member.second)
		{
			member.second->accept(*this);
		}
	}
}

void x::ast_visitor::visit(identifier_expression &node)
{
}

void x::ast_visitor::visit(cast_expression &node)
{
	if (node.target_type)
	{
		node.target_type->accept(*this);
	}

	if (node.operand)
	{
		node.operand->accept(*this);
	}
}

void x::ast_visitor::visit(new_expression &node)
{
	if (node.type)
	{
		node.type->accept(*this);
	}
	for (auto &arg : node.arguments)
	{
		if (arg)
		{
			arg->accept(*this);
		}
	}
}

void x::ast_visitor::visit(this_expression &node)
{
}

void x::ast_visitor::visit(base_expression &node)
{
}

void x::ast_visitor::visit(null_expression &node)
{
}

void x::ast_visitor::visit(true_expression &node)
{
}

void x::ast_visitor::visit(false_expression &node)
{
}

void x::ast_visitor::visit(integer_literal &node)
{
}

void x::ast_visitor::visit(unsigned_literal &node)
{
}

void x::ast_visitor::visit(floating_literal &node)
{
}

void x::ast_visitor::visit(string_literal &node)
{
}

void x::ast_visitor::visit(interpolation_expression &node)
{
	for (const auto &part : node.parts)
		part->accept(*this);
}

void x::ast_visitor::visit(match_expression &node)
{
	const auto visit_pattern = [&](auto &self, const match_pattern &pattern) -> void {
		if (pattern.value)
			pattern.value->accept(*this);
		if (pattern.range_end)
			pattern.range_end->accept(*this);
		for (const auto &element : pattern.elements)
			self(self, element);
	};
	node.subject->accept(*this);
	for (const auto &arm : node.arms)
	{
		visit_pattern(visit_pattern, arm.pattern);
		if (arm.guard)
			arm.guard->accept(*this);
		arm.result->accept(*this);
	}
}

void x::scope_visitor::visitor(const std::shared_ptr<x::symbol_table> &symbol_table)
{
	_table = symbol_table;
}

void x::scope_visitor::visit(program_node &node)
{
	_table->enter_scope(node.path(), node.path());
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(enum_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(class_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(struct_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(function_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(operator_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(template_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(interface_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(namespace_declaration &node)
{
	_table->enter_scope(node.name);
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(block_statement &node)
{
	_table->enter_scope(_table->anonymous_name("block_", node.shared_from_this()));
	base_t::visit(node);
	_table->exit_scope();
}

void x::scope_visitor::visit(closure_expression &node)
{
	_table->enter_scope(_table->anonymous_name("closure_", node.shared_from_this()));
	base_t::visit(node);
	_table->exit_scope();
}

std::shared_ptr<x::ast_node> x::copy_visitor::copy(const std::shared_ptr<x::ast_node> &node)
{
	node->accept(*this);
	return pop();
}

void x::copy_visitor::visit(program_node &node)
{
	auto _node = std::make_shared<program_node>(node.path(), node.line(), node.column());
	for (auto &stmt : node.nodes)
	{
		if (stmt)
		{
			stmt->accept(*this);

			_node->nodes.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(using_node &node)
{
	auto _node = std::make_shared<using_node>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	for (const auto &attribute : node.attributes)
	{
		attribute->accept(*this);
		_node->attributes.push_back(std::dynamic_pointer_cast<attribute_node>(pop()));
	}
	if (node.alias)
	{
		node.alias->accept(*this);
		_node->alias = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(import_node &node)
{
	auto _node = std::make_shared<import_node>(node.line(), node.column());
	_node->source = node.source;
	_node->import_type = node.import_type;
	_node->arch = node.arch;
	_node->platform = node.platform;
	_node->version = node.version;
	push(_node);
}

void x::copy_visitor::visit(base_type &node)
{
	push(std::make_shared<base_type>(node.type_kind, node.line(), node.column()));
}

void x::copy_visitor::visit(array_type &node)
{
	auto _node = std::make_shared<array_type>(node.line(), node.column());
	_node->dimensions = node.dimensions;
	_node->has_fixed_length = node.has_fixed_length;
	if (node.element_type)
	{
		node.element_type->accept(*this);
		_node->element_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(scope_type &node)
{
	auto _node = std::make_shared<scope_type>(node.line(), node.column());
	if (node.left_type)
	{
		node.left_type->accept(*this);
		_node->left_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	if (node.right_type)
	{
		node.right_type->accept(*this);
		_node->right_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(tuple_type &node)
{
	auto _node = std::make_shared<tuple_type>(node.line(), node.column());
	for (auto &elem_type : node.element_types)
	{
		if (elem_type)
		{
			elem_type->accept(*this);
			_node->element_types.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(function_type &node)
{
	auto _node = std::make_shared<function_type>(node.line(), node.column());
	if (node.return_type)
	{
		node.return_type->accept(*this);
		_node->return_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &param_type : node.parameter_types)
	{
		if (param_type)
		{
			param_type->accept(*this);
			_node->parameter_types.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(template_type &node)
{
	auto _node = std::make_shared<template_type>(node.line(), node.column());
	if (node.identifier)
	{
		node.identifier->accept(*this);
		_node->identifier = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &type_arg : node.type_arguments)
	{
		if (type_arg)
		{
			type_arg->accept(*this);
			_node->type_arguments.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(qualified_type &node)
{
	auto _node = std::make_shared<qualified_type>(node.line(), node.column());
	_node->qualifier = node.qualifier;
	if (node.base_type)
	{
		node.base_type->accept(*this);
		_node->base_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(identifier_type &node)
{
	auto _node = std::make_shared<identifier_type>(node.line(), node.column());
	_node->name = node.name;
	push(_node);
}

void x::copy_visitor::visit(attribute_node &node)
{
	auto _node = std::make_shared<attribute_node>(node.line(), node.column());
	_node->name = node.name;
	if (node.argument)
	{
		node.argument->accept(*this);
		_node->argument = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(enumvalue_node &node)
{
	auto _node = std::make_shared<enumvalue_node>(node.line(), node.column());
	_node->name = node.name;
	if (node.value)
	{
		node.value->accept(*this);
		_node->value = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(parameter_node &node)
{
	auto _node = std::make_shared<parameter_node>(node.line(), node.column());
	_node->name = node.name;
	if (node.type)
	{
		node.type->accept(*this);
		_node->type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(enum_declaration &node)
{
	auto _node = std::make_shared<enum_declaration>(node.line(), node.column());
	_node->name = node.name;
	for (auto &value : node.values)
	{
		if (value)
		{
			value->accept(*this);
			_node->values.push_back(std::dynamic_pointer_cast<x::enumvalue_node>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(class_declaration &node)
{
	auto _node = std::make_shared<class_declaration>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	_node->is_final = node.is_final;
	_node->is_abstract = node.is_abstract;
	if (node.base_class)
	{
		node.base_class->accept(*this);
		_node->base_class = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &interface : node.interfaces)
	{
		if (interface)
		{
			interface->accept(*this);
			_node->interfaces.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
			_node->members.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(struct_declaration &node)
{
	auto _node = std::make_shared<struct_declaration>(node.line(), node.column());
	_node->name = node.name;
	for (auto &variable : node.variables)
	{
		if (variable)
		{
			variable->accept(*this);
			_node->variables.push_back(std::dynamic_pointer_cast<x::variable_declaration>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(variable_declaration &node)
{
	auto _node = std::make_shared<variable_declaration>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	_node->is_const = node.is_const;
	if (node.type)
	{
		node.type->accept(*this);
		_node->type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	if (node.initializer)
	{
		node.initializer->accept(*this);
		_node->initializer = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(function_declaration &node)
{
	auto _node = std::make_shared<function_declaration>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	_node->is_constructor = node.is_constructor;
	_node->is_generator = node.is_generator;
	_node->qualifiers = node.qualifiers;
	if (node.return_type)
	{
		node.return_type->accept(*this);
		_node->return_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &it : node.parameters)
	{
		it->accept(*this);
		_node->parameters.push_back(std::dynamic_pointer_cast<x::parameter_node>(pop()));
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(operator_declaration &node)
{
	auto _node = std::make_shared<operator_declaration>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	for (const auto &attribute : node.attributes)
	{
		attribute->accept(*this);
		_node->attributes.push_back(std::dynamic_pointer_cast<attribute_node>(pop()));
	}
	_node->operator_kind = node.operator_kind;
	if (node.return_type)
	{
		node.return_type->accept(*this);
		_node->return_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &it : node.parameters)
	{
		it->accept(*this);
		_node->parameters.push_back(std::dynamic_pointer_cast<x::parameter_node>(pop()));
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(template_declaration &node)
{
	auto _node = std::make_shared<template_declaration>(node.line(), node.column());
	_node->source = node.source;
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	if (node.function)
	{
		node.function->accept(*this);
		_node->function = std::dynamic_pointer_cast<x::function_declaration>(pop());
	}
	if (node.nominal)
	{
		node.nominal->accept(*this);
		_node->nominal = std::dynamic_pointer_cast<x::declaration>(pop());
	}
	for (auto &parameter : node.parameters)
	{
		parameter.name->accept(*this);
		auto &copy = _node->parameters.emplace_back(template_declaration::parameter{
			std::dynamic_pointer_cast<x::type_node>(pop()), {}});
		for (const auto &bound : parameter.bounds)
		{
			bound->accept(*this);
			copy.bounds.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	if (node.base_class)
	{
		node.base_class->accept(*this);
		_node->base_class = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &interface : node.interfaces)
	{
		if (interface)
		{
			interface->accept(*this);
			_node->interfaces.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
		}
	}
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
			_node->members.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(interface_declaration &node)
{
	auto _node = std::make_shared<interface_declaration>(node.line(), node.column());
	_node->name = node.name;
	_node->access_modifier = node.access_modifier;
	for (auto &base : node.bases)
	{
		base->accept(*this);
		_node->bases.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
	}
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
			_node->members.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(namespace_declaration &node)
{
	auto _node = std::make_shared<namespace_declaration>(node.line(), node.column());
	_node->name = node.name;
	for (auto &member : node.members)
	{
		if (member)
		{
			member->accept(*this);
			_node->members.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(block_statement &node)
{
	auto _node = std::make_shared<block_statement>(node.line(), node.column());
	for (auto &stmt : node.statements)
	{
		if (stmt)
		{
			stmt->accept(*this);
			_node->statements.push_back(pop());
		}
	}
	push(_node);
}

void x::copy_visitor::visit(local_statement &node)
{
	auto _node = std::make_shared<local_statement>(node.line(), node.column());
	_node->name = node.name;
	_node->is_const = node.is_const;
	if (node.type)
	{
		node.type->accept(*this);
		_node->type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	if (node.initializer)
	{
		node.initializer->accept(*this);
		_node->initializer = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(closure_expression &node)
{
	auto _node = std::make_shared<closure_expression>(node.line(), node.column());
	if (node.return_type)
	{
		node.return_type->accept(*this);
		_node->return_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &it : node.parameters)
	{
		it->accept(*this);
		_node->parameters.push_back(std::dynamic_pointer_cast<x::parameter_node>(pop()));
	}
	for (auto &it : node.capture_list)
	{
		_node->capture_list.push_back(it);
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(if_statement &node)
{
	auto _node = std::make_shared<if_statement>(node.line(), node.column());
	if (node.condition)
	{
		node.condition->accept(*this);
		_node->condition = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.then_branch)
	{
		node.then_branch->accept(*this);
		_node->then_branch = pop();
	}
	if (node.else_branch)
	{
		node.else_branch->accept(*this);
		_node->else_branch = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(while_statement &node)
{
	auto _node = std::make_shared<while_statement>(node.line(), node.column());
	_node->label = node.label;
	if (node.condition)
	{
		node.condition->accept(*this);
		_node->condition = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(do_while_statement &node)
{
	auto _node = std::make_shared<do_while_statement>(node.line(), node.column());
	_node->label = node.label;
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	if (node.condition)
	{
		node.condition->accept(*this);
		_node->condition = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(for_statement &node)
{
	auto _node = std::make_shared<for_statement>(node.line(), node.column());
	_node->label = node.label;
	if (node.init)
	{
		node.init->accept(*this);
		_node->init = std::dynamic_pointer_cast<x::statement>(pop());
	}
	if (node.condition)
	{
		node.condition->accept(*this);
		_node->condition = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.increment)
	{
		node.increment->accept(*this);
		_node->increment = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(foreach_statement &node)
{
	auto _node = std::make_shared<foreach_statement>(node.line(), node.column());
	_node->label = node.label;
	_node->iterator = node.iterator;
	_node->index = node.index;
	_node->range_inclusive = node.range_inclusive;
	if (node.collection)
	{
		node.collection->accept(*this);
		_node->collection = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.range_end)
	{
		node.range_end->accept(*this);
		_node->range_end = pop();
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(switch_statement &node)
{
	auto _node = std::make_shared<switch_statement>(node.line(), node.column());
	if (node.expression)
	{
		node.expression->accept(*this);
		_node->expression = std::dynamic_pointer_cast<x::expression>(pop());
	}
	for (auto &case_stmt : node.cases)
	{
		if (case_stmt)
		{
			case_stmt->accept(*this);
			_node->cases.push_back(std::dynamic_pointer_cast<x::case_statement>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(case_statement &node)
{
	auto _node = std::make_shared<case_statement>(node.line(), node.column());
	for (const auto &value : node.values)
	{
		value->accept(*this);
		_node->values.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = std::dynamic_pointer_cast<x::block_statement>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(break_statement &node)
{
	auto copy = std::make_shared<break_statement>(node.line(), node.column());
	copy->label = node.label;
	push(copy);
}

void x::copy_visitor::visit(continue_statement &node)
{
	auto copy = std::make_shared<continue_statement>(node.line(), node.column());
	copy->label = node.label;
	push(copy);
}

void x::copy_visitor::visit(return_statement &node)
{
	auto _node = std::make_shared<return_statement>(node.line(), node.column());
	for (auto &expr : node.expressions)
	{
		if (expr)
		{
			expr->accept(*this);
			_node->expressions.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(throw_statement &node)
{
	auto _node = std::make_shared<throw_statement>(node.line(), node.column());
	if (node.expression)
	{
		node.expression->accept(*this);
		_node->expression = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(try_statement &node)
{
	auto _node = std::make_shared<try_statement>(node.line(), node.column());
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	for (auto &catch_clause : node.catch_clauses)
	{
		if (catch_clause)
		{
			catch_clause->accept(*this);
			_node->catch_clauses.push_back(std::dynamic_pointer_cast<x::catch_statement>(pop()));
		}
	}
	if (node.finally_clause)
	{
		node.finally_clause->accept(*this);
		_node->finally_clause = std::dynamic_pointer_cast<x::finally_statement>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(catch_statement &node)
{
	auto _node = std::make_shared<catch_statement>(node.line(), node.column());
	_node->exception_var = node.exception_var;
	if (node.exception_type)
	{
		node.exception_type->accept(*this);
		_node->exception_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(finally_statement &node)
{
	auto _node = std::make_shared<finally_statement>(node.line(), node.column());
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(await_statement &node)
{
	auto _node = std::make_shared<await_statement>(node.line(), node.column());
	if (node.expression)
	{
		node.expression->accept(*this);
		_node->expression = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(yield_statement &node)
{
	auto _node = std::make_shared<yield_statement>(node.line(), node.column());
	if (node.expression)
	{
		node.expression->accept(*this);
		_node->expression = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(defer_statement &node)
{
	auto _node = std::make_shared<defer_statement>(node.line(), node.column());
	if (node.body)
	{
		node.body->accept(*this);
		_node->body = pop();
	}
	push(_node);
}

void x::copy_visitor::visit(tuple_statement &node)
{
	auto _node = std::make_shared<tuple_statement>(node.line(), node.column());
	for (auto &elem : node.elements)
	{
		if (elem)
		{
			elem->accept(*this);
			_node->elements.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
		}
	}
	if (node.initializer)
	{
		node.initializer->accept(*this);
		_node->initializer = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(binary_expression &node)
{
	auto _node = std::make_shared<binary_expression>(node.line(), node.column());
	_node->op = node.op;
	if (node.left)
	{
		node.left->accept(*this);
		_node->left = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.right)
	{
		node.right->accept(*this);
		_node->right = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(unary_expression &node)
{
	auto _node = std::make_shared<unary_expression>(node.line(), node.column());
	_node->op = node.op;
	_node->is_prefix = node.is_prefix;
	if (node.operand)
	{
		node.operand->accept(*this);
		_node->operand = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(assignment_expression &node)
{
	auto _node = std::make_shared<assignment_expression>(node.line(), node.column());
	if (node.target)
	{
		node.target->accept(*this);
		_node->target = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.value)
	{
		node.value->accept(*this);
		_node->value = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(ternary_expression &node)
{
	auto _node = std::make_shared<ternary_expression>(node.line(), node.column());
	if (node.condition)
	{
		node.condition->accept(*this);
		_node->condition = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.true_expr)
	{
		node.true_expr->accept(*this);
		_node->true_expr = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.false_expr)
	{
		node.false_expr->accept(*this);
		_node->false_expr = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(call_expression &node)
{
	auto _node = std::make_shared<call_expression>(node.line(), node.column());
	if (node.callee)
	{
		node.callee->accept(*this);
		_node->callee = std::dynamic_pointer_cast<x::expression>(pop());
	}
	for (const auto &type : node.type_arguments)
	{
		type->accept(*this);
		_node->type_arguments.push_back(std::dynamic_pointer_cast<x::type_node>(pop()));
	}
	for (auto &arg : node.arguments)
	{
		if (arg)
		{
			arg->accept(*this);
			_node->arguments.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(member_expression &node)
{
	auto _node = std::make_shared<member_expression>(node.line(), node.column());
	_node->member = node.member;
	if (node.object)
	{
		node.object->accept(*this);
		_node->object = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(index_expression &node)
{
	auto _node = std::make_shared<index_expression>(node.line(), node.column());
	if (node.object)
	{
		node.object->accept(*this);
		_node->object = std::dynamic_pointer_cast<x::expression>(pop());
	}
	if (node.index)
	{
		node.index->accept(*this);
		_node->index = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(array_expression &node)
{
	auto _node = std::make_shared<array_expression>(node.line(), node.column());
	for (const auto &element : node.elements)
	{
		element->accept(*this);
		_node->elements.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
	}
	push(_node);
}

void x::copy_visitor::visit(tuple_expression &node)
{
	auto result = std::make_shared<tuple_expression>(node.line(), node.column());
	for (const auto &element : node.elements)
	{
		element->accept(*this);
		result->elements.push_back(std::dynamic_pointer_cast<expression>(pop()));
	}
	push(result);
}

void x::copy_visitor::visit(object_expression &node)
{
	auto _node = std::make_shared<object_expression>(node.line(), node.column());
	for (auto &member : node.members)
	{
		if (member.second)
		{
			member.second->accept(*this);

			_node->members.push_back({member.first, std::dynamic_pointer_cast<x::expression>(pop())});
		}
	}
	push(_node);
}

void x::copy_visitor::visit(identifier_expression &node)
{
	auto _node = std::make_shared<identifier_expression>(node.line(), node.column());
	_node->name = node.name;
	push(_node);
}

void x::copy_visitor::visit(cast_expression &node)
{
	auto _node = std::make_shared<cast_expression>(node.line(), node.column());
	_node->mode = node.mode;
	if (node.target_type)
	{
		node.target_type->accept(*this);
		_node->target_type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	if (node.operand)
	{
		node.operand->accept(*this);
		_node->operand = std::dynamic_pointer_cast<x::expression>(pop());
	}
	push(_node);
}

void x::copy_visitor::visit(new_expression &node)
{
	auto _node = std::make_shared<new_expression>(node.line(), node.column());
	if (node.type)
	{
		node.type->accept(*this);
		_node->type = std::dynamic_pointer_cast<x::type_node>(pop());
	}
	for (auto &arg : node.arguments)
	{
		if (arg)
		{
			arg->accept(*this);
			_node->arguments.push_back(std::dynamic_pointer_cast<x::expression>(pop()));
		}
	}
	push(_node);
}

void x::copy_visitor::visit(this_expression &node)
{
	push(std::make_shared<this_expression>(node.line(), node.column()));
}

void x::copy_visitor::visit(base_expression &node)
{
	push(std::make_shared<base_expression>(node.line(), node.column()));
}

void x::copy_visitor::visit(null_expression &node)
{
	push(std::make_shared<null_expression>(node.line(), node.column()));
}

void x::copy_visitor::visit(true_expression &node)
{
	push(std::make_shared<true_expression>(node.line(), node.column()));
}

void x::copy_visitor::visit(false_expression &node)
{
	push(std::make_shared<false_expression>(node.line(), node.column()));
}

void x::copy_visitor::visit(integer_literal &node)
{
	auto _node = std::make_shared<integer_literal>(node.line(), node.column());
	_node->value = node.value;
	push(_node);
}

void x::copy_visitor::visit(unsigned_literal &node)
{
	auto _node = std::make_shared<unsigned_literal>(node.line(), node.column());
	_node->value = node.value;
	push(_node);
}

void x::copy_visitor::visit(floating_literal &node)
{
	auto _node = std::make_shared<floating_literal>(node.line(), node.column());
	_node->value = node.value;
	push(_node);
}

void x::copy_visitor::visit(string_literal &node)
{
	auto _node = std::make_shared<string_literal>(node.line(), node.column());
	_node->value = node.value;
	push(_node);
}

void x::copy_visitor::visit(interpolation_expression &node)
{
	auto result = std::make_shared<interpolation_expression>(node.line(), node.column());
	for (const auto &part : node.parts)
	{
		part->accept(*this);
		result->parts.push_back(std::static_pointer_cast<expression>(pop()));
	}
	push(result);
}

void x::copy_visitor::visit(match_expression &node)
{
	const auto copy_expression = [&](const std::shared_ptr<expression> &source) -> std::shared_ptr<expression> {
		if (!source)
			return {};
		source->accept(*this);
		return std::static_pointer_cast<expression>(pop());
	};
	const auto copy_pattern = [&](auto &self, const match_pattern &pattern) -> match_pattern {
		match_pattern copy{pattern.binding, copy_expression(pattern.value), copy_expression(pattern.range_end),
			pattern.range_inclusive};
		for (const auto &element : pattern.elements)
			copy.elements.push_back(self(self, element));
		return copy;
	};
	auto result = std::make_shared<match_expression>(node.line(), node.column());
	result->subject = copy_expression(node.subject);
	for (const auto &arm : node.arms)
		result->arms.push_back({copy_pattern(copy_pattern, arm.pattern), copy_expression(arm.guard), copy_expression(arm.result)});
	push(result);
}

void x::copy_visitor::push(const std::shared_ptr<x::ast_node> &node)
{
	_stack.push_back(node);
}

std::shared_ptr<x::ast_node> x::copy_visitor::pop()
{
	auto node = _stack.back();
	_stack.pop_back();
	return node;
}
