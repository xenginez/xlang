#include "type_checker.h"

#include <format>

#include "logger.h"

void x::type_checker::check(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table)
{
	_table = symbol_table;
	ast->accept(*this);
}

void x::type_checker::visit(class_declaration &node)
{
	base_t::visit(node);

	// 计算类的大小（成员变量的总和）
	size_t class_size = 0;
	size_t alignment = 0;

	auto class_sym = _table->lookup_symbol(node.name, false);
	if (!class_sym || !class_sym->type)
	{
		error(std::format("Type checking failed: class '{}' not found in symbol table", node.name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 如果有基类，从基类大小开始
	if (node.base_class)
	{
		auto base_type = _table->lookup_type_cache(node.base_class);
		if (base_type)
		{
			class_size = base_type->size;
			alignment = base_type->size;
		}
	}

	// 计算成员变量大小
	for (const auto &member : node.members)
	{
		if (auto var_decl = std::dynamic_pointer_cast<x::variable_declaration>(member))
		{
			if (var_decl->type)
			{
				auto member_type = _table->lookup_type_cache(var_decl->type);
				if (member_type)
				{
					class_size += member_type->size;
					alignment = std::max(alignment, member_type->size);
				}
			}
		}
	}

	// 对齐
	if (alignment > 0)
	{
		class_size = ((class_size + alignment - 1) / alignment) * alignment;
	}

	class_sym->type->size = class_size;
}

void x::type_checker::visit(variable_declaration &node)
{
	base_t::visit(node);

	if (!node.type)
	{
		error("Type checking failed: variable declaration has no type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto var_type = _table->lookup_type_cache(node.type);
	if (!var_type)
	{
		error(std::format("Type checking failed: unable to resolve type for variable '{}'", node.name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查初始化器类型兼容性
	if (node.initializer)
	{
		auto init_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.initializer));
		if (!init_type)
		{
			error(std::format("Type checking failed: unable to resolve initializer type for variable '{}'", node.name),
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}

		if (!_table->is_same_type(var_type, init_type) &&
			!_table->can_implicit_convert(init_type, var_type))
		{
			error(std::format("Type checking failed: cannot initialize variable '{}' of type '{}' with value of type '{}'",
							  node.name, var_type->name, init_type->name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(function_declaration &node)
{
	base_t::visit(node);

	// 检查返回类型
	if (node.return_type)
	{
		auto return_type = _table->lookup_type_cache(node.return_type);
		if (!return_type)
		{
			error(std::format("Type checking failed: unable to resolve return type for function '{}'", node.name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}

	// 检查参数类型
	for (const auto &param : node.parameters)
	{
		if (!param->type)
		{
			error(std::format("Type checking failed: parameter '{}' in function '{}' has no type",
							  param->name, node.name),
				  _table->current_scope()->path(), node.line(), node.column());
			continue;
		}

		auto param_type = _table->lookup_type_cache(param->type);
		if (!param_type)
		{
			error(std::format("Type checking failed: unable to resolve type for parameter '{}' in function '{}'",
							  param->name, node.name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(operator_declaration &node)
{
	base_t::visit(node);

	// 检查返回类型
	if (node.return_type)
	{
		auto return_type = _table->lookup_type_cache(node.return_type);
		if (!return_type)
		{
			error(std::format("Type checking failed: unable to resolve return type for operator '{}'", node.name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}

	// 检查参数类型
	for (const auto &param : node.parameters)
	{
		if (!param->type)
		{
			error(std::format("Type checking failed: parameter '{}' in operator '{}' has no type",
							  param->name, node.name),
				  _table->current_scope()->path(), node.line(), node.column());
			continue;
		}

		auto param_type = _table->lookup_type_cache(param->type);
		if (!param_type)
		{
			error(std::format("Type checking failed: unable to resolve type for parameter '{}' in operator '{}'",
							  param->name, node.name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(local_statement &node)
{
	base_t::visit(node);

	if (!node.type)
	{
		error("Type checking failed: local variable has no type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto var_type = _table->lookup_type_cache(node.type);
	if (!var_type)
	{
		error(std::format("Type checking failed: unable to resolve type for local variable '{}'", node.name),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查初始化器类型兼容性
	if (node.initializer)
	{
		auto init_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.initializer));
		if (!init_type)
		{
			error(std::format("Type checking failed: unable to resolve initializer type for local variable '{}'", node.name),
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}

		if (!_table->is_same_type(var_type, init_type) &&
			!_table->can_implicit_convert(init_type, var_type))
		{
			error(std::format("Type checking failed: cannot initialize local variable '{}' of type '{}' with value of type '{}'",
							  node.name, var_type->name, init_type->name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(return_statement &node)
{
	base_t::visit(node);

	// 查找当前所在的函数
	auto current_scope = _table->current_scope();
	std::shared_ptr<x::type_info> expected_return_type;

	// 从符号表查找函数返回类型
	// 这里需要向上查找直到找到函数作用域
	// 简化处理：假设已经在 symbol_table 中缓存了返回类型信息
}

void x::type_checker::visit(binary_expression &node)
{
	base_t::visit(node);

	auto left_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.left));
	auto right_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.right));

	if (!left_type || !right_type)
	{
		error("Type checking failed: unable to resolve operand types in binary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 算术运算符：需要数值类型
	if (node.op == x::operator_t::add_ || node.op == x::operator_t::sub_ ||
		node.op == x::operator_t::mul_ || node.op == x::operator_t::div_ ||
		node.op == x::operator_t::mod_)
	{
		if (!is_numeric_type(left_type) || !is_numeric_type(right_type))
		{
			error("Type checking failed: arithmetic operators require numeric operands",
				  _table->current_scope()->path(), node.line(), node.column());
			return;
		}

		// 检查类型兼容性
		if (!_table->is_same_type(left_type, right_type) &&
			!_table->can_implicit_convert(left_type, right_type) &&
			!_table->can_implicit_convert(right_type, left_type))
		{
			error(std::format("Type checking failed: incompatible types '{}' and '{}' in arithmetic expression",
							  left_type->name, right_type->name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
	// 比较运算符
	else if (node.op == x::operator_t::gre_ || node.op == x::operator_t::less_ ||
			 node.op == x::operator_t::greequal_ || node.op == x::operator_t::lessequal_)
	{
		if (!is_comparable_type(left_type) || !is_comparable_type(right_type))
		{
			error("Type checking failed: comparison operators require comparable operands",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
	// 逻辑运算符
	else if (node.op == x::operator_t::and_ || node.op == x::operator_t::or_)
	{
		if (!is_boolean_compatible(left_type) || !is_boolean_compatible(right_type))
		{
			error("Type checking failed: logical operators require boolean-compatible operands",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
	// 位运算符
	else if (node.op == x::operator_t::bitand_ || node.op == x::operator_t::bitor_ ||
			 node.op == x::operator_t::bitxor_ || node.op == x::operator_t::sleft_ ||
			 node.op == x::operator_t::sright_)
	{
		if (!is_integer_type(left_type) || !is_integer_type(right_type))
		{
			error("Type checking failed: bitwise operators require integer operands",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(unary_expression &node)
{
	base_t::visit(node);

	auto operand_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.operand));
	if (!operand_type)
	{
		error("Type checking failed: unable to resolve operand type in unary expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// +, -, ~
	if (node.op == x::operator_t::add_ || node.op == x::operator_t::sub_ ||
		node.op == x::operator_t::bitnot_)
	{
		if (!is_numeric_type(operand_type))
		{
			error("Type checking failed: unary arithmetic operator requires numeric operand",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
	// !
	else if (node.op == x::operator_t::not_)
	{
		if (!is_boolean_compatible(operand_type))
		{
			error("Type checking failed: logical not operator requires boolean-compatible operand",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
	// ++, --
	else if (node.op == x::operator_t::inc_ || node.op == x::operator_t::dec_)
	{
		if (!is_numeric_type(operand_type))
		{
			error("Type checking failed: increment/decrement operators require numeric operand",
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(assignment_expression &node)
{
	base_t::visit(node);

	auto left_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.target));
	auto right_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.value));

	if (!left_type || !right_type)
	{
		error("Type checking failed: unable to resolve operand types in assignment expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查赋值兼容性
	if (!_table->is_same_type(left_type, right_type) &&
		!_table->can_implicit_convert(right_type, left_type))
	{
		error(std::format("Type checking failed: cannot assign value of type '{}' to variable of type '{}'",
						  right_type->name, left_type->name),
			  _table->current_scope()->path(), node.line(), node.column());
	}
}

void x::type_checker::visit(call_expression &node)
{
	base_t::visit(node);

	auto callee_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.callee));
	if (!callee_type)
	{
		error("Type checking failed: unable to resolve callee type in call expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	if (callee_type->kind != x::type_kind_t::function_)
	{
		error("Type checking failed: callee is not a function",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto func_type_node = std::static_pointer_cast<x::function_type>(callee_type->type);

	// 检查参数数量
	if (node.arguments.size() != func_type_node->parameter_types.size())
	{
		error(std::format("Type checking failed: function expects {} arguments but got {}",
						  func_type_node->parameter_types.size(), node.arguments.size()),
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查每个参数的类型
	for (size_t i = 0; i < node.arguments.size(); ++i)
	{
		auto arg_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.arguments[i]));
		auto param_type = _table->lookup_type_cache(func_type_node->parameter_types[i]);

		if (!arg_type || !param_type)
		{
			error(std::format("Type checking failed: unable to resolve type for argument {}", i),
				  _table->current_scope()->path(), node.line(), node.column());
			continue;
		}

		if (!_table->is_same_type(arg_type, param_type) &&
			!_table->can_implicit_convert(arg_type, param_type))
		{
			error(std::format("Type checking failed: argument {} has type '{}' but parameter expects type '{}'",
							  i, arg_type->name, param_type->name),
				  _table->current_scope()->path(), node.line(), node.column());
		}
	}
}

void x::type_checker::visit(cast_expression &node)
{
	base_t::visit(node);

	auto source_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.operand));
	auto target_type = _table->lookup_type_cache(node.target_type);

	if (!source_type || !target_type)
	{
		error("Type checking failed: unable to resolve types in cast expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查类型转换合法性
	if (!is_cast_valid(source_type, target_type))
	{
		error(std::format("Type checking failed: cannot cast from type '{}' to type '{}'",
						  source_type->name, target_type->name),
			  _table->current_scope()->path(), node.line(), node.column());
	}
}

void x::type_checker::visit(index_expression &node)
{
	base_t::visit(node);

	auto object_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.object));
	auto index_type = _table->lookup_type_cache(std::static_pointer_cast<x::type_node>(node.index));

	if (!object_type || !index_type)
	{
		error("Type checking failed: unable to resolve types in index expression",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查是否为数组类型
	if (object_type->kind != x::type_kind_t::array_)
	{
		error("Type checking failed: cannot index non-array type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 检查索引类型
	if (!is_integer_type(index_type))
	{
		error("Type checking failed: array index must be an integer type",
			  _table->current_scope()->path(), node.line(), node.column());
	}

	// 计算数组大小（如果是固定大小数组）
	auto array_info = std::get<x::type_info::array_info>(object_type->info);
	if (array_info.dimensions > 0)
	{
		// 固定大小数组的大小计算
		object_type->size = array_info.element_type->size * array_info.dimensions;
	}
}

void x::type_checker::visit(array_type &node)
{
	base_t::visit(node);

	if (!node.element_type)
	{
		error("Type checking failed: array type has no element type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	auto element_type = _table->lookup_type_cache(node.element_type);
	if (!element_type)
	{
		error("Type checking failed: unable to resolve array element type",
			  _table->current_scope()->path(), node.line(), node.column());
		return;
	}

	// 计算数组大小
	if (node.dimensions > 0)
	{
		// 固定大小数组：元素大小 × 维度数
		// 实际计算在具体使用时完成
	}
}

bool x::type_checker::is_numeric_type(const std::shared_ptr<x::type_info> &type) const
{
	if (!type || type->kind != x::type_kind_t::base_)
		return false;

	return type->name == "int8" || type->name == "int16" || type->name == "int32" || type->name == "int64" ||
		   type->name == "uint8" || type->name == "uint16" || type->name == "uint32" || type->name == "uint64" ||
		   type->name == "float16" || type->name == "float32" || type->name == "float64" ||
		   type->name == "byte";
}

bool x::type_checker::is_integer_type(const std::shared_ptr<x::type_info> &type) const
{
	if (!type || type->kind != x::type_kind_t::base_)
		return false;

	return type->name == "int8" || type->name == "int16" || type->name == "int32" || type->name == "int64" ||
		   type->name == "uint8" || type->name == "uint16" || type->name == "uint32" || type->name == "uint64" ||
		   type->name == "byte";
}

bool x::type_checker::is_floating_type(const std::shared_ptr<x::type_info> &type) const
{
	if (!type || type->kind != x::type_kind_t::base_)
		return false;

	return type->name == "float16" || type->name == "float32" || type->name == "float64";
}

bool x::type_checker::is_boolean_compatible(const std::shared_ptr<x::type_info> &type) const
{
	if (!type)
		return false;

	// bool 类型，或者可以隐式转换为 bool 的类型（如整数、指针等）
	return type->name == "bool" || is_numeric_type(type);
}

bool x::type_checker::is_comparable_type(const std::shared_ptr<x::type_info> &type) const
{
	if (!type)
		return false;

	// 数值类型、字符串、枚举等可以比较
	return is_numeric_type(type) || type->name == "string" || type->kind == x::type_kind_t::enum_;
}

bool x::type_checker::is_cast_valid(const std::shared_ptr<x::type_info> &from, const std::shared_ptr<x::type_info> &to) const
{
	if (!from || !to)
		return false;

	// 相同类型总是可以转换
	if (_table->is_same_type(from, to))
		return true;

	// 数值类型之间可以相互转换
	if (is_numeric_type(from) && is_numeric_type(to))
		return true;

	// 指针类型之间可以转换（如果需要的话）
	// 类继承关系的转换
	if (from->kind == x::type_kind_t::class_ && to->kind == x::type_kind_t::class_)
	{
		// 检查继承关系
		// 这里需要实现基类/派生类的检查
		return true; // 简化处理
	}

	// 其他转换规则
	return false;
}

void x::type_checker::error(const std::string &message, std::string_view path, size_t line, size_t column)
{
	x::logger::log_error("type_checker", message, path, line, column);
}
