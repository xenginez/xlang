#include "type_resolution.h"

#include <format>

#include "logger.h"

void x::type_resolution::resolve(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table)
{
	_table = symbol_table;

	ast->accept(*this);
}

void x::type_resolution::visit(x::using_node &node)
{
	base_t::visit(node);

	auto alias_type = _table->lookup_type_cache(node.alias);
	if (!alias_type)
	{
		error("Type resolution failed: unable to resolve type for using alias '{}'",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto fullname = _table->current_scope()->fullname(node.name);
	auto type_info = std::make_shared<x::type_info>(fullname, x::type_kind_t::using_);
	type_info->type = node.shared_from_this();
	type_info->size = alias_type->size;
	type_info->info = x::type_info::using_info{alias_type};
	_table->insert_type(type_info);
}

void x::type_resolution::visit(x::class_declaration &node)
{
	base_t::visit(node);

	size_t size = 0;
	for (auto &member : node.members)
	{
		if (member->ast_type() == x::ast_node_t::variable_declaration)
		{
			auto var_decl = std::static_pointer_cast<x::variable_declaration>(member);
			auto var_type = _table->lookup_type_cache(var_decl->type);
			if (var_type == nullptr)
				size += sizeof(void *);
			else if (var_type->size > sizeof(void *))
				size += sizeof(void *);
			else
				size += var_type->size;
		}
	}

	auto sym = _table->lookup_symbol_cache(node.shared_from_this());
	if (sym)
	{
		sym->type->size = std::max<size_t>(0, size);
	}
	else
	{
		error("Type resolution failed: unable to find symbol for class '{}'",
			  _table->current_scope()->path(), node.line(), node.column());
	}
}

void x::type_resolution::visit(x::template_declaration &node)
{
	/// TODO: 暂不处理模板
}

void x::type_resolution::visit(x::base_type &node)
{
	base_t::visit(node);

	std::shared_ptr<x::type_info> type_info;
	switch (node.type_kind)
	{
	case x::basetype_t::void_:
		type_info = _table->lookup_type("void");
		break;
	case x::basetype_t::bool_:
		type_info = _table->lookup_type("bool");
		break;
	case x::basetype_t::byte_:
		type_info = _table->lookup_type("byte");
		break;
	case x::basetype_t::int8_:
		type_info = _table->lookup_type("int8");
		break;
	case x::basetype_t::int16_:
		type_info = _table->lookup_type("int16");
		break;
	case x::basetype_t::int32_:
		type_info = _table->lookup_type("int32");
		break;
	case x::basetype_t::int64_:
		type_info = _table->lookup_type("int64");
		break;
	case x::basetype_t::uint8_:
		type_info = _table->lookup_type("uint8");
		break;
	case x::basetype_t::uint16_:
		type_info = _table->lookup_type("uint16");
		break;
	case x::basetype_t::uint32_:
		type_info = _table->lookup_type("uint32");
		break;
	case x::basetype_t::uint64_:
		type_info = _table->lookup_type("uint64");
		break;
	case x::basetype_t::float16_:
		type_info = _table->lookup_type("float16");
		break;
	case x::basetype_t::float32_:
		type_info = _table->lookup_type("float32");
		break;
	case x::basetype_t::float64_:
		type_info = _table->lookup_type("float64");
		break;
	case x::basetype_t::string_:
		type_info = _table->lookup_type("string");
		break;
	case x::basetype_t::object_:
		type_info = _table->lookup_type("object");
		break;
	}
	if (!type_info)
	{
		error("Type resolution failed: unable to resolve base type '{}'",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), type_info);
}

void x::type_resolution::visit(x::array_type &node)
{
	base_t::visit(node);

	auto element_type_info = _table->lookup_type_cache(node.element_type);
	if (!element_type_info)
	{
		error("Type resolution failed: unable to resolve element type for array",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::string name;
	if (node.dimensions == 0)
		name = std::format("{}[]", element_type_info->name);
	else
		name = std::format("{}[{}]", element_type_info->name, node.dimensions);

	std::shared_ptr<x::type_info> array_type = _table->lookup_type(name);
	if (!array_type)
	{
		array_type = std::make_shared<x::type_info>(name, x::type_kind_t::array_);
		array_type->type = node.shared_from_this();
		array_type->size = element_type_info->size * node.dimensions;
		array_type->info = x::type_info::array_info{node.dimensions, element_type_info};
		_table->insert_type(array_type);
	}
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), array_type);
}

void x::type_resolution::visit(x::scope_type &node)
{
	node.left_type->accept(*this);

	auto left_type_info = _table->lookup_type_cache(node.left_type);
	if (!left_type_info)
	{
		error("Type resolution failed: unable to resolve left type in scope type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto left_sym = _table->lookup_symbol(left_type_info->name);
	if (!left_sym)
	{
		error("Type resolution failed: unable to find symbol for left type '{}' in scope type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}
	_table->enter_scope(left_sym->fullname);

	node.right_type->accept(*this);

	auto right_type_info = _table->lookup_type_cache(node.right_type);
	if (!right_type_info)
	{
		_table->exit_scope();
		error("Type resolution failed: unable to resolve right type in scope type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->exit_scope();

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), right_type_info);
}

void x::type_resolution::visit(x::tuple_type &node)
{
	base_t::visit(node);

	std::vector<std::shared_ptr<x::type_info>> element_types;
	size_t total_size = 0;
	for (auto &elem_type_node : node.element_types)
	{
		auto elem_type_info = _table->lookup_type_cache(elem_type_node);
		if (!elem_type_info)
		{
			error("Type resolution failed: unable to resolve element type in tuple type",
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}
		element_types.push_back(elem_type_info);
		total_size += sizeof(void *);
	}

	std::string name = "{";
	for (size_t i = 0; i < element_types.size(); ++i)
	{
		name += element_types[i]->name;
		if (i != element_types.size() - 1)
		{
			name += ", ";
		}
	}
	name += "}";

	std::shared_ptr<x::type_info> tuple_type = _table->lookup_type(name);
	if (!tuple_type)
	{
		tuple_type = std::make_shared<x::type_info>(name, x::type_kind_t::tuple_);
		tuple_type->type = node.shared_from_this();
		tuple_type->size = total_size;
		tuple_type->info = x::type_info::tuple_info{element_types};
		_table->insert_type(tuple_type);
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), tuple_type);
}

void x::type_resolution::visit(x::function_type &node)
{
	base_t::visit(node);

	std::string name = "func(";
	std::shared_ptr<x::type_info> return_type_info;
	std::vector<std::shared_ptr<x::type_info>> parameter_types;
	for (size_t i = 0; i < node.parameter_types.size(); ++i)
	{
		auto param_type_info = _table->lookup_type_cache(node.parameter_types[i]);
		if (!param_type_info)
		{
			error("Type resolution failed: unable to resolve parameter type in function type",
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}
		name += param_type_info->name;
		if (i != node.parameter_types.size() - 1)
		{
			name += ", ";
		}
		parameter_types.push_back(param_type_info);
	}
	name += ") -> ";

	if (node.return_type == nullptr)
	{
		name += "void";
		_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), _table->lookup_type("void"));
	}
	else
	{
		return_type_info = _table->lookup_type_cache(node.return_type);
		if (!return_type_info)
		{
			error("Type resolution failed: unable to resolve return type in function type",
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}

		name += return_type_info->name;
	}

	std::shared_ptr<x::type_info> function_type = _table->lookup_type(name);
	if (!function_type)
	{
		function_type = std::make_shared<x::type_info>(name, x::type_kind_t::function_);
		function_type->type = node.shared_from_this();
		function_type->size = sizeof(void *);
		_table->insert_type(function_type);
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), function_type);
}

void x::type_resolution::visit(x::template_type &node)
{
	/// TODO: 暂不处理模板
}

void x::type_resolution::visit(x::qualified_type &node)
{
	base_t::visit(node);

	auto base_type_info = _table->lookup_type_cache(node.base_type);
	if (!base_type_info)
	{
		error("Type resolution failed: unable to resolve base type in qualified type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::string name;

	if (node.qualifier & x::qualified_t::const_)
		name += "const ";
	if (node.qualifier & x::qualified_t::final_)
		name += "final ";
	if (node.qualifier & x::qualified_t::async_)
		name += "async ";
	if (node.qualifier & x::qualified_t::static_)
		name += "static ";
	if (node.qualifier & x::qualified_t::virtual_)
		name += "virtual ";
	if (node.qualifier & x::qualified_t::override_)
		name += "override ";
	if (node.qualifier & x::qualified_t::thread_local_)
		name += "thread_local ";

	name += base_type_info->name;

	std::shared_ptr<x::type_info> qualified_type = _table->lookup_type(name);
	if (!qualified_type)
	{
		qualified_type = std::make_shared<x::type_info>(name, x::type_kind_t::qualified_);
		qualified_type->type = node.shared_from_this();
		qualified_type->size = base_type_info->size;
		qualified_type->info = x::type_info::qualified_info{node.qualifier, base_type_info};
		_table->insert_type(qualified_type);
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), qualified_type);
}

void x::type_resolution::visit(x::identifier_type &node)
{
	base_t::visit(node);

	auto sym = _table->lookup_symbol(node.name);
	if (!sym)
	{
		error("Type resolution failed: unable to find symbol for identifier type '{}'",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), sym->type);
}

void x::type_resolution::visit(binary_expression &node)
{
	base_t::visit(node);

	auto left_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.left));
	auto right_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.right));

	if (!left_type || !right_type)
	{
		error("Type resolution failed: unable to resolve operand types in binary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::shared_ptr<x::type_info> result_type;

	// +, -, *, /, %
	if (node.op == x::operator_t::add_ || node.op == x::operator_t::sub_ ||
		node.op == x::operator_t::mul_ || node.op == x::operator_t::div_ ||
		node.op == x::operator_t::mod_)
	{
		if (_table->is_same_type(left_type, right_type))
		{
			result_type = left_type;
		}
		else if (_table->can_implicit_convert(left_type, right_type))
		{
			result_type = right_type;
		}
		else if (_table->can_implicit_convert(right_type, left_type))
		{
			result_type = left_type;
		}
		else
		{
			error("Type resolution failed: incompatible types in binary arithmetic expression",
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}
	}
	// ==, !=, <, >, <=, >=, <=>
	else if (node.op == x::operator_t::equal_ || node.op == x::operator_t::notequal_ ||
			 node.op == x::operator_t::less_ || node.op == x::operator_t::gre_ ||
			 node.op == x::operator_t::lessequal_ || node.op == x::operator_t::greequal_ ||
			 node.op == x::operator_t::cmp_)
	{
		result_type = _table->lookup_type("bool");
	}
	// &&, ||
	else if (node.op == x::operator_t::and_ || node.op == x::operator_t::or_)
	{
		result_type = _table->lookup_type("bool");
	}
	// &, |, ^, <<, >>
	else if (node.op == x::operator_t::bitand_ || node.op == x::operator_t::bitor_ ||
			 node.op == x::operator_t::bitxor_ || node.op == x::operator_t::sleft_ ||
			 node.op == x::operator_t::sright_)
	{
		result_type = left_type;
	}
	else
	{
		error("Type resolution failed: unsupported binary operator",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (result_type)
	{
		_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), result_type);
	}
}

void x::type_resolution::visit(unary_expression &node)
{
	base_t::visit(node);

	auto operand_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.operand));
	if (!operand_type)
	{
		error("Type resolution failed: unable to resolve operand type in unary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::shared_ptr<x::type_info> result_type;

	// +, -, ~, !
	if (node.op == x::operator_t::add_ || node.op == x::operator_t::sub_ ||
		node.op == x::operator_t::bitnot_)
	{
		result_type = operand_type;
	}
	else if (node.op == x::operator_t::not_)
	{
		result_type = _table->lookup_type("bool");
	}
	// ++, --
	else if (node.op == x::operator_t::inc_ || node.op == x::operator_t::dec_)
	{
		result_type = operand_type;
	}
	else
	{
		error("Type resolution failed: unsupported unary operator",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (result_type)
	{
		_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), result_type);
	}
}

void x::type_resolution::visit(assignment_expression &node)
{
	base_t::visit(node);

	auto target_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.target));
	auto value_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.value));

	if (!target_type || !value_type)
	{
		error("Type resolution failed: unable to resolve types in assignment expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (!_table->is_same_type(target_type, value_type) &&
		!_table->can_implicit_convert(value_type, target_type))
	{
		error("Type resolution failed: incompatible types in assignment",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), target_type);
}

void x::type_resolution::visit(ternary_expression &node)
{
	base_t::visit(node);

	auto condition_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.condition));
	auto true_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.true_expr));
	auto false_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.false_expr));

	if (!condition_type || !true_type || !false_type)
	{
		error("Type resolution failed: unable to resolve types in ternary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto bool_type = _table->lookup_type("bool");
	if (!_table->is_same_type(condition_type, bool_type) &&
		!_table->can_implicit_convert(condition_type, bool_type))
	{
		error("Type resolution failed: condition must be boolean in ternary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::shared_ptr<x::type_info> result_type;

	if (_table->is_same_type(true_type, false_type))
	{
		result_type = true_type;
	}
	else if (_table->can_implicit_convert(true_type, false_type))
	{
		result_type = false_type;
	}
	else if (_table->can_implicit_convert(false_type, true_type))
	{
		result_type = true_type;
	}
	else
	{
		error("Type resolution failed: incompatible types in ternary expression branches",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (result_type)
	{
		_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), result_type);
	}
}

void x::type_resolution::visit(call_expression &node)
{
	base_t::visit(node);

	auto callee_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.callee));
	if (!callee_type)
	{
		error("Type resolution failed: unable to resolve callee type in call expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (callee_type->kind != x::type_kind_t::function_)
	{
		error("Type resolution failed: callee is not a function",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto func_type_node = std::static_pointer_cast<x::function_type>(callee_type->type);
	std::shared_ptr<x::type_info> return_type;

	if (func_type_node->return_type == nullptr)
	{
		return_type = _table->lookup_type("void");
	}
	else
	{
		return_type = _table->lookup_type_cache(func_type_node->return_type);
	}

	if (!return_type)
	{
		error("Type resolution failed: unable to resolve return type in call expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), return_type);
}

void x::type_resolution::visit(member_expression &node)
{
	base_t::visit(node);

	auto object_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.object));
	if (!object_type)
	{
		error("Type resolution failed: unable to resolve object type in member expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto object_sym = _table->lookup_symbol(object_type->name);
	if (!object_sym)
	{
		error("Type resolution failed: object type does not have members",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->enter_scope(object_sym->fullname);
	auto member_sym = _table->lookup_symbol(node.member, false);
	_table->exit_scope();

	if (!member_sym)
	{
		error(std::format("Type resolution failed: member '{}' not found in type '{}'",
						  node.member, object_type->name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (!member_sym->type)
	{
		error("Type resolution failed: member has no type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), member_sym->type);
}

void x::type_resolution::visit(index_expression &node)
{
	base_t::visit(node);

	auto object_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.object));
	auto index_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.index));

	if (!object_type || !index_type)
	{
		error("Type resolution failed: unable to resolve types in index expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (object_type->kind != x::type_kind_t::array_)
	{
		error("Type resolution failed: cannot index non-array type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto array_info = std::get<x::type_info::array_info>(object_type->info);
	if (!array_info.element_type)
	{
		error("Type resolution failed: array has no element type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), array_info.element_type);
}

void x::type_resolution::visit(array_expression &node)
{
	base_t::visit(node);

	auto element_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.element));
	if (!element_type)
	{
		error("Type resolution failed: unable to resolve element type in array expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	std::string array_type_name = std::format("{}[]", element_type->name);
	std::shared_ptr<x::type_info> array_type = _table->lookup_type(array_type_name);

	if (!array_type)
	{
		array_type = std::make_shared<x::type_info>(array_type_name, x::type_kind_t::array_);
		array_type->size = sizeof(void *);
		array_type->info = x::type_info::array_info{0, element_type};
		_table->insert_type(array_type);
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), array_type);
}

void x::type_resolution::visit(object_expression &node)
{
}

void x::type_resolution::visit(identifier_expression &node)
{
	base_t::visit(node);

	auto sym = _table->lookup_symbol(node.name);
	if (!sym)
	{
		error(std::format("Type resolution failed: identifier '{}' not found", node.name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (!sym->type)
	{
		error(std::format("Type resolution failed: identifier '{}' has no type", node.name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), sym->type);
}

void x::type_resolution::visit(cast_expression &node)
{
	base_t::visit(node);

	auto target_type = _table->lookup_type_cache(node.target_type);
	if (!target_type)
	{
		error("Type resolution failed: unable to resolve target type in cast expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto operand_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.operand));
	if (!operand_type)
	{
		error("Type resolution failed: unable to resolve operand type in cast expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), target_type);
}

void x::type_resolution::visit(new_expression &node)
{
	base_t::visit(node);

	auto new_type = _table->lookup_type_cache(node.type);
	if (!new_type)
	{
		error("Type resolution failed: unable to resolve type in new expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), new_type);
}

void x::type_resolution::visit(this_expression &node)
{
	base_t::visit(node);

	auto current = _table->current_scope();
	while (current)
	{
		auto parent_sym = _table->lookup_symbol(current->name(), false);
		if (parent_sym && parent_sym->kind == x::symbol_kind_t::class_)
		{
			if (parent_sym->type)
			{
				_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), parent_sym->type);
				return;
			}
		}
		current = current->parent();
	}

	error("Type resolution failed: 'this' used outside of class context",
		  _table->current_scope()->path(), node.line(), node.column());
}

void x::type_resolution::visit(base_expression &node)
{
	base_t::visit(node);

	auto current = _table->current_scope();
	while (current)
	{
		auto parent_sym = _table->lookup_symbol(current->name(), false);
		if (parent_sym && parent_sym->kind == x::symbol_kind_t::class_)
		{
			auto base_type = std::get<x::type_info::class_info>(parent_sym->type->info).base_type;
			if (!base_type)
			{
				error("Type resolution failed: class has no base class",
					  _table->current_scope()->path(), node.line(), node.column());
				return;
			}
			_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), base_type);
			return;
		}
		current = current->parent();
	}

	error("Type resolution failed: 'base' used outside of class context",
		  _table->current_scope()->path(), node.line(), node.column());
}

void x::type_resolution::visit(true_expression &node)
{
	base_t::visit(node);

	auto bool_type = _table->lookup_type("bool");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), bool_type);
}

void x::type_resolution::visit(false_expression &node)
{
	base_t::visit(node);

	auto bool_type = _table->lookup_type("bool");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), bool_type);
}

void x::type_resolution::visit(integer_literal &node)
{
	base_t::visit(node);

	auto int64_type = _table->lookup_type("int64");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), int64_type);
}

void x::type_resolution::visit(unsigned_literal &node)
{
	base_t::visit(node);

	auto uint64_type = _table->lookup_type("uint64");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), uint64_type);
}

void x::type_resolution::visit(floating_literal &node)
{
	base_t::visit(node);

	auto float64_type = _table->lookup_type("float64");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), float64_type);
}

void x::type_resolution::visit(string_literal &node)
{
	base_t::visit(node);

	auto string_type = _table->lookup_type("string");
	_table->insert_type_cache(std::static_pointer_cast<x::type_node>(node.shared_from_this()), string_type);
}

void x::type_resolution::error(const std::string &message, std::string_view path, size_t line, size_t column)
{
	x::logger::log_error("", message, {std::string(path), line, column});
}
