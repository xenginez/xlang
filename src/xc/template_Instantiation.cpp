#include "template_Instantiation.h"

#include <format>
#include <set>

#include "logger.h"

std::shared_ptr<x::template_declaration> x::template_instantiation::instantiate(
	const std::shared_ptr<x::template_declaration> &decl,
	const std::shared_ptr<x::template_type> &type,
	const std::shared_ptr<x::symbol_table> &table)
{
	_table = table;

	// 复制模板声明
	auto instantiated = std::dynamic_pointer_cast<x::template_declaration>(copy(decl));
	if (!instantiated)
	{
		return nullptr;
	}

	// 生成实例化后的名称，包含类型参数
	std::string specialized_name = decl->name + "<";
	for (size_t i = 0; i < type->type_arguments.size(); ++i)
	{
		if (i > 0)
			specialized_name += ", ";

		auto type_info = _table->lookup_type_cache(type->type_arguments[i]);
		if (type_info)
		{
			specialized_name += type_info->name;
		}
	}
	specialized_name += ">";
	instantiated->name = specialized_name;

	// 剔除未使用模板类型参数的成员函数
	std::set<std::string> template_param_names;
	for (const auto &template_param : decl->types)
	{
		if (auto id_type = std::dynamic_pointer_cast<x::identifier_type>(template_param))
		{
			template_param_names.insert(id_type->name);
		}
	}

	// 过滤成员，移除未使用模板类型的函数
	std::vector<std::shared_ptr<x::ast_node>> filtered_members;
	for (const auto &member : instantiated->members)
	{
		bool should_keep = true;

		// 检查是否为函数或操作符声明
		if (auto func_decl = std::dynamic_pointer_cast<x::function_declaration>(member))
		{
			should_keep = uses_template_types(func_decl, template_param_names);
		}
		else if (auto op_decl = std::dynamic_pointer_cast<x::operator_declaration>(member))
		{
			should_keep = uses_template_types(op_decl, template_param_names);
		}

		if (should_keep)
		{
			filtered_members.push_back(member);
		}
	}
	instantiated->members = filtered_members;

	// 构建实例化模板类的符号
	_table->enter_scope(specialized_name, _table->current_scope()->path());

	auto template_symbol = _table->create_template(instantiated);

	// 创建专门化类型信息
	auto specialization_type = std::make_shared<x::type_info>(specialized_name, x::type_kind_t::specialization_);
	specialization_type->type = instantiated;
	specialization_type->size = 0; // 将在后续计算

	x::type_info::specialization_info spec_info;
	spec_info.template_name = decl->name;
	spec_info.template_type = nullptr; // 可以指向原始模板类型

	for (const auto &arg_type : type->type_arguments)
	{
		auto arg_type_info = _table->lookup_type_cache(arg_type);
		if (arg_type_info)
		{
			spec_info.types.push_back(arg_type_info);
		}
	}

	specialization_type->info = spec_info;
	_table->insert_type(specialization_type);

	_table->exit_scope();

	return instantiated;
}

bool x::template_instantiation::uses_template_types(
	const std::shared_ptr<x::function_declaration> &func,
	const std::set<std::string> &template_params)
{
	// 检查返回类型
	if (func->return_type && type_uses_template(func->return_type, template_params))
	{
		return true;
	}

	// 检查参数类型
	for (const auto &param : func->parameters)
	{
		if (param->type && type_uses_template(param->type, template_params))
		{
			return true;
		}
	}

	return false;
}

bool x::template_instantiation::uses_template_types(
	const std::shared_ptr<x::operator_declaration> &op,
	const std::set<std::string> &template_params)
{
	// 检查返回类型
	if (op->return_type && type_uses_template(op->return_type, template_params))
	{
		return true;
	}

	// 检查参数类型
	for (const auto &param : op->parameters)
	{
		if (param->type && type_uses_template(param->type, template_params))
		{
			return true;
		}
	}

	return false;
}

bool x::template_instantiation::type_uses_template(
	const std::shared_ptr<x::type_node> &type,
	const std::set<std::string> &template_params)
{
	if (!type)
		return false;

	// 标识符类型：检查是否为模板参数
	if (auto id_type = std::dynamic_pointer_cast<x::identifier_type>(type))
	{
		return template_params.find(id_type->name) != template_params.end();
	}

	// 数组类型：检查元素类型
	if (auto array_type = std::dynamic_pointer_cast<x::array_type>(type))
	{
		return type_uses_template(array_type->element_type, template_params);
	}

	// 作用域类型：检查左右类型
	if (auto scope_type = std::dynamic_pointer_cast<x::scope_type>(type))
	{
		return type_uses_template(scope_type->left_type, template_params) ||
			   type_uses_template(scope_type->right_type, template_params);
	}

	// 元组类型：检查所有元素类型
	if (auto tuple_type = std::dynamic_pointer_cast<x::tuple_type>(type))
	{
		for (const auto &elem : tuple_type->element_types)
		{
			if (type_uses_template(elem, template_params))
				return true;
		}
		return false;
	}

	// 函数类型：检查返回类型和参数类型
	if (auto func_type = std::dynamic_pointer_cast<x::function_type>(type))
	{
		if (type_uses_template(func_type->return_type, template_params))
			return true;

		for (const auto &param : func_type->parameter_types)
		{
			if (type_uses_template(param, template_params))
				return true;
		}
		return false;
	}

	// 模板类型：递归检查
	if (auto template_type = std::dynamic_pointer_cast<x::template_type>(type))
	{
		if (type_uses_template(template_type->identifier, template_params))
			return true;

		for (const auto &arg : template_type->type_arguments)
		{
			if (type_uses_template(arg, template_params))
				return true;
		}
		return false;
	}

	// 限定类型：检查基础类型
	if (auto qualified_type = std::dynamic_pointer_cast<x::qualified_type>(type))
	{
		return type_uses_template(qualified_type->base_type, template_params);
	}

	return false;
}

void x::template_instantiation::visit(using_node &node)
{
	base_t::visit(node);

	// 在实例化过程中可能需要替换类型
	auto using_copy = std::dynamic_pointer_cast<x::using_node>(pop());
	if (using_copy && using_copy->alias)
	{
		// 替换类型中的模板参数
		// 此处实现具体的类型替换逻辑
	}
	push(using_copy);
}

void x::template_instantiation::visit(identifier_type &node)
{
	base_t::visit(node);

	// 在实例化过程中，可能需要将模板参数替换为具体类型
	// 此处可以实现类型替换逻辑
}
