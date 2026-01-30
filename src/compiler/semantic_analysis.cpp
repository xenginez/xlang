#include "semantic_analysis.h"
#include "logger.h"

namespace x
{
	void semantic_analysis::analyze(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table)
	{
		_table = symbol_table;
		_variables.clear();
		_function_stack.clear();
		_exception_stack.clear();

		ast->accept(*this);

		// 在分析结束后检查未使用的变量
		check_unused_variables();
	}

	void semantic_analysis::visit(program_node &node)
	{
		base_t::visit(node);
	}

	void semantic_analysis::visit(variable_declaration &node)
	{
		base_t::visit(node);

		// 记录变量信息
		variable_info info;
		info.name = node.name;
		info.line = node.line();
		info.column = node.column();
		info.is_initialized = (node.initializer != nullptr);

		// 检查是否是常量
		auto symbol = _table->lookup_symbol(node.name, false);
		if (symbol && symbol->type)
		{
			info.is_const = is_const_qualified(symbol->type);
		}

		_variables[node.name] = info;

		// 如果有初始化表达式，访问它
		if (node.initializer)
		{
			node.initializer->accept(*this);
		}
	}

	void semantic_analysis::visit(function_declaration &node)
	{
		// 获取函数返回类型
		auto symbol = _table->lookup_symbol(node.name, false);
		std::shared_ptr<x::type_info> return_type = nullptr;
		if (symbol && symbol->type)
		{
			return_type = symbol->type;
		}

		enter_function_scope(node.name, return_type);

		// 访问参数和函数体
		base_t::visit(node);

		// 检查所有路径是否都有返回值
		if (node.body && return_type && return_type->name != "void")
		{
			check_function_return_paths(node.body, return_type, node.name);
		}

		exit_function_scope();
	}

	void semantic_analysis::visit(operator_declaration &node)
	{
		// 获取运算符返回类型
		auto symbol = _table->lookup_symbol(node.name, false);
		std::shared_ptr<x::type_info> return_type = nullptr;
		if (symbol && symbol->type)
		{
			return_type = symbol->type;
		}

		enter_function_scope("operator " + node.name, return_type);

		base_t::visit(node);

		// 检查所有路径是否都有返回值
		if (node.body && return_type && return_type->name != "void")
		{
			check_function_return_paths(node.body, return_type, "operator " + node.name);
		}

		exit_function_scope();
	}

	void semantic_analysis::visit(class_declaration &node)
	{
		base_t::visit(node);
	}

	void semantic_analysis::visit(template_declaration &node)
	{
		base_t::visit(node);

		// 检查模板实例化语义
		check_template_instantiation(std::make_shared<x::template_declaration>(node));
	}

	void semantic_analysis::visit(local_statement &node)
	{
		base_t::visit(node);

		// 记录局部变量信息
		variable_info info;
		info.name = node.name;
		info.line = node.line();
		info.column = node.column();
		info.is_initialized = (node.initializer != nullptr);

		// 检查是否是常量
		auto symbol = _table->lookup_symbol(node.name, false);
		if (symbol && symbol->type)
		{
			info.is_const = is_const_qualified(symbol->type);
		}

		_variables[node.name] = info;

		// 如果有初始化表达式，访问它
		if (node.initializer)
		{
			node.initializer->accept(*this);
		}
	}

	void semantic_analysis::visit(assignment_expression &node)
	{
		base_t::visit(node);

		// 检查常量赋值
		check_const_assignment(node.target, node.line(), node.column());

		// 标记变量为已初始化
		if (node.target && node.target->ast_type() == x::ast_node_t::identifier_expression)
		{
			auto id_expr = std::dynamic_pointer_cast<x::identifier_expression>(node.target);
			if (id_expr)
			{
				mark_variable_initialized(id_expr->name);
			}
		}
	}

	void semantic_analysis::visit(binary_expression &node)
	{
		base_t::visit(node);

		// 检查除零
		if (node.op == x::operator_t::div || node.op == x::operator_t::mod)
		{
			check_division_by_zero(node.right, node.line(), node.column());
		}

		// 检查整数溢出
		check_integer_overflow(node.op, node.left, node.right, node.line(), node.column());
	}

	void semantic_analysis::visit(unary_expression &node)
	{
		base_t::visit(node);
	}

	void semantic_analysis::visit(identifier_expression &node)
	{
		base_t::visit(node);

		// 检查变量是否已初始化
		check_variable_initialized(node.name, node.line(), node.column());

		// 标记变量为已使用
		mark_variable_used(node.name);
	}

	void semantic_analysis::visit(return_statement &node)
	{
		base_t::visit(node);

		// 标记当前函数有返回语句
		if (!_function_stack.empty())
		{
			_function_stack.back().has_return = true;
		}

		// 检查返回值类型匹配
		if (!_function_stack.empty())
		{
			auto &context = _function_stack.back();
			if (context.return_type)
			{
				if (context.return_type->name == "void" && !node.expressions.empty())
				{
					logger::log_warning("semantic_analysis",
										"void 函数不应该返回值",
										{"", node.line(), node.column()});
				}
				else if (context.return_type->name != "void" && node.expressions.empty())
				{
					logger::log_warning("semantic_analysis",
										"函数 '" + context.name + "' 应该返回 " + context.return_type->name + " 类型的值",
										{"", node.line(), node.column()});
				}
			}
		}
	}

	void semantic_analysis::visit(try_statement &node)
	{
		enter_try_block();

		// 访问 try 块
		if (node.body)
		{
			node.body->accept(*this);
		}

		// 访问 catch 块
		for (auto &catch_clause : node.catch_clauses)
		{
			if (catch_clause)
			{
				catch_clause->accept(*this);
			}
		}

		// 访问 finally 块
		if (node.finally_clause)
		{
			node.finally_clause->accept(*this);
		}

		exit_try_block();
	}

	void semantic_analysis::visit(catch_statement &node)
	{
		base_t::visit(node);

		// 添加捕获的异常类型
		if (node.exception_type)
		{
			auto type_info = _table->lookup_type_cache(node.exception_type);
			if (type_info)
			{
				add_catch_clause(type_info);
			}
		}
	}

	void semantic_analysis::visit(throw_statement &node)
	{
		base_t::visit(node);

		// 检查异常处理
		check_exception_handling(node.expression);
	}

	void semantic_analysis::visit(block_statement &node)
	{
		base_t::visit(node);
	}

	// ========== 异常处理检查 ==========

	void semantic_analysis::check_exception_handling(const std::shared_ptr<x::ast_node> &node)
	{
		if (!is_in_try_block())
		{
			logger::log_warning("semantic_analysis",
								"抛出的异常未被 try-catch 块包围",
								{"", node->line(), node->column()});
		}
	}

	bool semantic_analysis::is_in_try_block() const
	{
		for (const auto &context : _exception_stack)
		{
			if (context.in_try_block)
			{
				return true;
			}
		}
		return false;
	}

	bool semantic_analysis::is_exception_handled(const std::shared_ptr<x::type_info> &exception_type) const
	{
		if (_exception_stack.empty())
		{
			return false;
		}

		for (const auto &caught : _exception_stack.back().caught_exceptions)
		{
			if (_table->is_same_type(caught, exception_type) ||
				_table->can_implicit_convert(exception_type, caught))
			{
				return true;
			}
		}
		return false;
	}

	// ========== 变量使用检查 ==========

	void semantic_analysis::mark_variable_used(const std::string &name)
	{
		auto it = _variables.find(name);
		if (it != _variables.end())
		{
			it->second.is_used = true;
		}
	}

	void semantic_analysis::mark_variable_initialized(const std::string &name)
	{
		auto it = _variables.find(name);
		if (it != _variables.end())
		{
			it->second.is_initialized = true;
		}
	}

	void semantic_analysis::check_variable_initialized(const std::string &name, size_t line, size_t column)
	{
		auto it = _variables.find(name);
		if (it != _variables.end() && !it->second.is_initialized)
		{
			logger::log_warning("semantic_analysis",
								"变量 '" + name + "' 可能在初始化之前使用",
								{"", line, column});
		}
	}

	void semantic_analysis::check_unused_variables()
	{
		for (const auto &[name, info] : _variables)
		{
			if (!info.is_used)
			{
				logger::log_warning("semantic_analysis",
									"变量 '" + name + "' 已声明但未使用",
									{"", info.line, info.column});
			}
		}
	}

	// ========== 常量检查 ==========

	void semantic_analysis::check_const_assignment(const std::shared_ptr<x::ast_node> &target, size_t line, size_t column)
	{
		if (!target)
		{
			return;
		}

		if (target->ast_type() == x::ast_node_t::identifier_expression)
		{
			auto id_expr = std::dynamic_pointer_cast<x::identifier_expression>(target);
			if (id_expr)
			{
				auto it = _variables.find(id_expr->name);
				if (it != _variables.end() && it->second.is_const && it->second.is_initialized)
				{
					logger::log_error("semantic_analysis",
									  "不能对常量 '" + id_expr->name + "' 赋值",
									  {"", line, column});
				}
			}
		}
		else if (target->ast_type() == x::ast_node_t::member_expression)
		{
			// 检查成员表达式的常量性
			auto symbol = _table->lookup_symbol_cache(target);
			if (symbol && symbol->type && is_const_qualified(symbol->type))
			{
				logger::log_error("semantic_analysis",
								  "不能对常量成员赋值",
								  {"", line, column});
			}
		}
	}

	bool semantic_analysis::is_const_qualified(const std::shared_ptr<x::type_info> &type) const
	{
		if (!type)
		{
			return false;
		}

		if (auto qualified = std::get_if<type_info::qualified_info>(&type->info))
		{
			return qualified->qualifier == x::qualified_t::const_;
		}

		return false;
	}

	// ========== 整数运算检查 ==========

	void semantic_analysis::check_division_by_zero(const std::shared_ptr<x::ast_node> &divisor, size_t line, size_t column)
	{
		if (!divisor)
		{
			return;
		}

		// 检查是否是字面量 0
		if (divisor->ast_type() == x::ast_node_t::integer_literal)
		{
			auto int_lit = std::dynamic_pointer_cast<x::integer_literal>(divisor);
			if (int_lit && int_lit->value == 0)
			{
				logger::log_error("semantic_analysis",
								  "除零错误",
								  {"", line, column});
			}
		}
		else if (divisor->ast_type() == x::ast_node_t::unsigned_literal)
		{
			auto uint_lit = std::dynamic_pointer_cast<x::unsigned_literal>(divisor);
			if (uint_lit && uint_lit->value == 0)
			{
				logger::log_error("semantic_analysis",
								  "除零错误",
								  {"", line, column});
			}
		}
		else
		{
			// 对于非字面量，给出警告
			logger::log_warning("semantic_analysis",
								"请确保除数不为零",
								{"", line, column});
		}
	}

	void semantic_analysis::check_integer_overflow(x::operator_t op, const std::shared_ptr<x::ast_node> &left, const std::shared_ptr<x::ast_node> &right, size_t line, size_t column)
	{
		if (!left || !right)
		{
			return;
		}

		// 只对算术运算符进行检查
		if (op != x::operator_t::add && op != x::operator_t::sub &&
			op != x::operator_t::mul && op != x::operator_t::div)
		{
			return;
		}

		// 检查整数字面量溢出
		bool is_left_int = (left->ast_type() == x::ast_node_t::integer_literal);
		bool is_right_int = (right->ast_type() == x::ast_node_t::integer_literal);

		if (is_left_int && is_right_int)
		{
			auto left_lit = std::dynamic_pointer_cast<x::integer_literal>(left);
			auto right_lit = std::dynamic_pointer_cast<x::integer_literal>(right);

			if (left_lit && right_lit)
			{
				// 简单的溢出检查
				int64_t result = 0;
				switch (op)
				{
				case x::operator_t::add:
					if ((right_lit->value > 0 && left_lit->value > INT64_MAX - right_lit->value) ||
						(right_lit->value < 0 && left_lit->value < INT64_MIN - right_lit->value))
					{
						logger::log_warning("semantic_analysis",
											"整数加法可能溢出",
											{"", line, column});
					}
					break;
				case x::operator_t::sub:
					if ((right_lit->value > 0 && left_lit->value < INT64_MIN + right_lit->value) ||
						(right_lit->value < 0 && left_lit->value > INT64_MAX + right_lit->value))
					{
						logger::log_warning("semantic_analysis",
											"整数减法可能溢出",
											{"", line, column});
					}
					break;
				case x::operator_t::mul:
					if (left_lit->value != 0 && right_lit->value != 0)
					{
						if ((left_lit->value > 0 && right_lit->value > 0 && left_lit->value > INT64_MAX / right_lit->value) ||
							(left_lit->value < 0 && right_lit->value < 0 && left_lit->value < INT64_MAX / right_lit->value))
						{
							logger::log_warning("semantic_analysis",
												"整数乘法可能溢出",
												{"", line, column});
						}
					}
					break;
				default:
					break;
				}
			}
		}
	}

	// ========== 返回值检查 ==========

	void semantic_analysis::check_function_return_paths(const std::shared_ptr<x::ast_node> &body, const std::shared_ptr<x::type_info> &return_type, const std::string &function_name)
	{
		if (!body || !return_type || return_type->name == "void")
		{
			return;
		}

		if (!all_paths_return(body))
		{
			logger::log_warning("semantic_analysis",
								"函数 '" + function_name + "' 不是所有代码路径都有返回值",
								{"", body->line(), body->column()});
		}
	}

	bool semantic_analysis::all_paths_return(const std::shared_ptr<x::ast_node> &node)
	{
		if (!node)
		{
			return false;
		}

		switch (node->ast_type())
		{
		case x::ast_node_t::return_statement:
			return true;

		case x::ast_node_t::block_statement:
		{
			auto block = std::dynamic_pointer_cast<x::block_statement>(node);
			if (block)
			{
				for (const auto &stmt : block->statements)
				{
					if (all_paths_return(stmt))
					{
						return true;
					}
				}
			}
			return false;
		}

		case x::ast_node_t::if_statement:
		{
			auto if_stmt = std::dynamic_pointer_cast<x::if_statement>(node);
			if (if_stmt && if_stmt->else_branch)
			{
				return all_paths_return(if_stmt->then_branch) && all_paths_return(if_stmt->else_branch);
			}
			return false;
		}

		case x::ast_node_t::switch_statement:
		{
			auto switch_stmt = std::dynamic_pointer_cast<x::switch_statement>(node);
			if (switch_stmt)
			{
				bool has_default = false;
				bool all_cases_return = true;

				for (const auto &case_node : switch_stmt->cases)
				{
					auto case_stmt = std::dynamic_pointer_cast<x::case_statement>(case_node);
					if (case_stmt)
					{
						if (!case_stmt->value)
						{
							has_default = true;
						}
						if (!all_paths_return(case_stmt->body))
						{
							all_cases_return = false;
						}
					}
				}

				return has_default && all_cases_return;
			}
			return false;
		}

		default:
			return false;
		}
	}

	bool semantic_analysis::has_return_statement(const std::shared_ptr<x::ast_node> &node)
	{
		if (!node)
		{
			return false;
		}

		if (node->ast_type() == x::ast_node_t::return_statement)
		{
			return true;
		}

		if (node->ast_type() == x::ast_node_t::block_statement)
		{
			auto block = std::dynamic_pointer_cast<x::block_statement>(node);
			if (block)
			{
				for (const auto &stmt : block->statements)
				{
					if (has_return_statement(stmt))
					{
						return true;
					}
				}
			}
		}

		return false;
	}

	// ========== 模板实例化检查 ==========

	void semantic_analysis::check_template_instantiation(const std::shared_ptr<x::template_declaration> &node)
	{
		if (!node)
		{
			return;
		}

		// 检查模板参数约束
		for (const auto &member : node->members)
		{
			if (member)
			{
				member->accept(*this);
			}
		}
	}

	void semantic_analysis::check_template_constraints(const std::shared_ptr<x::type_info> &type, const std::shared_ptr<x::template_declaration> &template_decl)
	{
		if (!type || !template_decl)
		{
			return;
		}

		// 这里可以添加具体的模板约束检查逻辑
		// 例如：检查类型是否满足特定接口，是否有特定成员等
	}

	// ========== 辅助函数 ==========

	void semantic_analysis::enter_function_scope(const std::string &name, const std::shared_ptr<x::type_info> &return_type)
	{
		function_context context;
		context.name = name;
		context.return_type = return_type;
		context.has_return = false;
		_function_stack.push_back(context);

		// 清空变量跟踪（新的作用域）
		_variables.clear();
	}

	void semantic_analysis::exit_function_scope()
	{
		if (!_function_stack.empty())
		{
			check_unused_variables();
			_function_stack.pop_back();
		}
	}

	void semantic_analysis::enter_try_block()
	{
		exception_context context;
		context.in_try_block = true;
		_exception_stack.push_back(context);
	}

	void semantic_analysis::exit_try_block()
	{
		if (!_exception_stack.empty())
		{
			_exception_stack.pop_back();
		}
	}

	void semantic_analysis::add_catch_clause(const std::shared_ptr<x::type_info> &exception_type)
	{
		if (!_exception_stack.empty() && exception_type)
		{
			_exception_stack.back().caught_exceptions.push_back(exception_type);
		}
	}
}
