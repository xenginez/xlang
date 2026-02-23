#include "desugar.h"
#include "logger.h"

namespace x
{
	void desugar::process(const std::shared_ptr<x::ast_node> &ast, const std::shared_ptr<x::symbol_table> &symbol_table)
	{
		_table = symbol_table;
		_temp_counter = 0;
		_deferred_statements.clear();

		ast->accept(*this);
	}

	// ========== 访问者方法 ==========

	void desugar::visit(foreach_statement &node)
	{
		// foreach 循环降级为 while 循环 + 迭代器
		auto desugared = desugar_foreach(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(defer_statement &node)
	{
		// defer 语句降级为作用域结束时调用的函数
		auto desugared = desugar_defer(node);
		if (desugared)
		{
			_deferred_statements.push_back(desugared);
		}
	}

	void desugar::visit(closure_expression &node)
	{
		// 闭包降级为结构体 + trait 实现
		auto desugared = desugar_closure(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(await_statement &node)
	{
		// async/await 降级为状态机实现
		auto desugared = desugar_async(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(yield_statement &node)
	{
		// yield 降级为状态机实现
		auto desugared = desugar_yield(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(tuple_statement &node)
	{
		// 元组解构降级为多个赋值语句
		auto desugared = desugar_tuple_destructure(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(return_statement &node)
	{
		// 多返回值降级为元组返回
		if (node.expressions.size() > 1)
		{
			auto desugared = desugar_multi_return(node);
			if (desugared)
			{
				desugared->accept(*this);
			}
		}
		else
		{
			base_t::visit(node);
		}
	}

	void desugar::visit(object_expression &node)
	{
		// 初始化列表降级为逐个成员赋值
		auto desugared = desugar_object_initializer(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
	}

	void desugar::visit(member_expression &node)
	{
		// 方法调用降级为函数指针调用
		auto desugared = desugar_method_call(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
		else
		{
			base_t::visit(node);
		}
	}

	void desugar::visit(ternary_expression &node)
	{
		// 检查是否是 obj? 模式（可空检查）
		auto desugared = desugar_null_check(node);
		if (desugared)
		{
			desugared->accept(*this);
		}
		else
		{
			base_t::visit(node);
		}
	}

	// ========== 语法糖展开实现 ==========

	// 1. foreach 循环降级为 while 循环 + 迭代器
	// for item : collection =>
	// {
	//     var __iter = collection.iterator();
	//     var __index = 0;
	//     while (__iter.has_next()) {
	//         var item = __iter.next();
	//         <body>
	//         __index++;
	//     }
	// }
	std::shared_ptr<x::ast_node> desugar::desugar_foreach(x::foreach_statement &node)
	{
		auto block = std::make_shared<x::block_statement>(node.line(), node.column());

		// 生成临时变量名
		std::string iter_name = generate_temp_name() + "_iter";
		std::string index_name = node.index.empty() ? (generate_temp_name() + "_index") : node.index;

		// 创建迭代器初始化：var __iter = collection.iterator()
		auto iter_call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto member_expr = std::make_shared<x::member_expression>(node.line(), node.column());
		member_expr->object = node.collection;
		member_expr->member = "iterator";
		iter_call->callee = member_expr;

		auto iter_decl = std::make_shared<x::local_statement>(node.line(), node.column());
		iter_decl->name = iter_name;
		iter_decl->initializer = iter_call;
		block->statements.push_back(iter_decl);

		// 创建索引初始化：var __index = 0
		auto index_decl = std::make_shared<x::local_statement>(node.line(), node.column());
		index_decl->name = index_name;
		auto zero_lit = std::make_shared<x::integer_literal>(node.line(), node.column());
		zero_lit->value = 0;
		index_decl->initializer = zero_lit;
		block->statements.push_back(index_decl);

		// 创建 while 循环：while (__iter.has_next())
		auto while_stmt = std::make_shared<x::while_statement>(node.line(), node.column());
		auto has_next_call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto has_next_member = std::make_shared<x::member_expression>(node.line(), node.column());
		auto iter_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
		iter_id->name = iter_name;
		has_next_member->object = iter_id;
		has_next_member->member = "has_next";
		has_next_call->callee = has_next_member;
		while_stmt->condition = has_next_call;

		// 创建循环体
		auto loop_body = std::make_shared<x::block_statement>(node.line(), node.column());

		// var item = __iter.next()
		auto item_decl = std::make_shared<x::local_statement>(node.line(), node.column());
		item_decl->name = node.iterator;
		auto next_call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto next_member = std::make_shared<x::member_expression>(node.line(), node.column());
		auto iter_id2 = std::make_shared<x::identifier_expression>(node.line(), node.column());
		iter_id2->name = iter_name;
		next_member->object = iter_id2;
		next_member->member = "next";
		next_call->callee = next_member;
		item_decl->initializer = next_call;
		loop_body->statements.push_back(item_decl);

		// 添加原始循环体
		if (node.body)
		{
			loop_body->statements.push_back(node.body);
		}

		// __index++
		auto index_inc = std::make_shared<x::assignment_expression>(node.line(), node.column());
		auto index_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
		index_id->name = index_name;
		auto index_add = std::make_shared<x::binary_expression>(node.line(), node.column());
		index_add->left = index_id;
		index_add->op = x::operator_t::add_;
		auto one_lit = std::make_shared<x::integer_literal>(node.line(), node.column());
		one_lit->value = 1;
		index_add->right = one_lit;
		index_inc->target = index_id;
		index_inc->value = index_add;
		loop_body->statements.push_back(index_inc);

		while_stmt->body = loop_body;
		block->statements.push_back(while_stmt);

		return block;
	}

	// 2. defer 语句降级为作用域结束时调用的函数
	// defer expr => 在函数结尾或作用域结束前调用
	std::shared_ptr<x::ast_node> desugar::desugar_defer(x::defer_statement &node)
	{
		// 创建一个闭包来包装 defer 语句
		auto closure = std::make_shared<x::closure_expression>(node.line(), node.column());
		closure->body = node.body;
		closure->return_type = std::make_shared<x::base_type>(x::basetype_t::void_, node.line(), node.column());

		// 生成临时变量名存储闭包
		auto defer_var = std::make_shared<x::local_statement>(node.line(), node.column());
		defer_var->name = generate_temp_name() + "_defer";
		defer_var->initializer = closure;

		return defer_var;
	}

	// 3. 闭包降级为结构体 + trait 实现
	// { x + 1 } =>
	// struct __Closure_N {
	//     captured_vars...
	//     fn call(&self) -> ReturnType { x + 1 }
	// }
	std::shared_ptr<x::ast_node> desugar::desugar_closure(x::closure_expression &node)
	{
		// 创建闭包类
		auto closure_class = create_closure_class(node, node.capture_list);

		// 创建闭包类的实例
		auto new_expr = std::make_shared<x::new_expression>(node.line(), node.column());
		auto class_type = std::make_shared<x::identifier_type>(node.line(), node.column());
		class_type->name = closure_class->name;
		new_expr->type = class_type;

		return new_expr;
	}

	// 4. async/await 降级为状态机实现
	// await expr => 状态机转换
	std::shared_ptr<x::ast_node> desugar::desugar_async(x::await_statement &node)
	{
		// 创建状态机调用
		// 简化版本：返回 Future.await(expr)
		auto call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto member = std::make_shared<x::member_expression>(node.line(), node.column());
		member->object = node.expression;
		member->member = "await";
		call->callee = member;

		return call;
	}

	// 5. yield 降级为状态机实现
	// yield expr => 状态机状态保存
	std::shared_ptr<x::ast_node> desugar::desugar_yield(x::yield_statement &node)
	{
		// 创建 Generator.yield(expr) 调用
		auto call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto id = std::make_shared<x::identifier_expression>(node.line(), node.column());
		id->name = "Generator";
		auto member = std::make_shared<x::member_expression>(node.line(), node.column());
		member->object = id;
		member->member = "yield";
		call->callee = member;

		if (node.expression)
		{
			call->arguments.push_back(std::dynamic_pointer_cast<x::expression>(node.expression));
		}

		return call;
	}

	// 6. 元组解构降级为多个赋值语句
	// var (a, b, c) = tuple =>
	// var a = tuple.0;
	// var b = tuple.1;
	// var c = tuple.2;
	std::shared_ptr<x::ast_node> desugar::desugar_tuple_destructure(x::tuple_statement &node)
	{
		auto block = std::make_shared<x::block_statement>(node.line(), node.column());

		// 先创建临时变量存储元组
		std::string tuple_temp = generate_temp_name() + "_tuple";
		auto tuple_decl = std::make_shared<x::local_statement>(node.line(), node.column());
		tuple_decl->name = tuple_temp;
		tuple_decl->initializer = std::dynamic_pointer_cast<x::expression>(node.initializer);
		block->statements.push_back(tuple_decl);

		// 为每个元素创建赋值语句
		for (size_t i = 0; i < node.elements.size(); ++i)
		{
			if (node.elements[i] && node.elements[i]->ast_type() == x::astnode_t::identifier_expression)
			{
				auto id = std::dynamic_pointer_cast<x::identifier_expression>(node.elements[i]);
				auto decl = std::make_shared<x::local_statement>(node.line(), node.column());
				decl->name = id->name;

				// 访问元组成员：tuple.N
				auto member = std::make_shared<x::member_expression>(node.line(), node.column());
				auto tuple_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
				tuple_id->name = tuple_temp;
				member->object = tuple_id;
				member->member = std::to_string(i);
				decl->initializer = member;

				block->statements.push_back(decl);
			}
		}

		return block;
	}

	// 7. 多返回值降级为元组返回
	// return a, b, c => return Tuple(a, b, c)
	std::shared_ptr<x::ast_node> desugar::desugar_multi_return(x::return_statement &node)
	{
		// 创建元组构造
		auto tuple_call = std::make_shared<x::call_expression>(node.line(), node.column());
		auto tuple_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
		tuple_id->name = "Tuple";
		tuple_call->callee = tuple_id;

		for (auto &expr : node.expressions)
		{
			if (expr)
			{
				tuple_call->arguments.push_back(std::dynamic_pointer_cast<x::expression>(expr));
			}
		}

		auto new_return = std::make_shared<x::return_statement>(node.line(), node.column());
		new_return->expressions.clear();
		new_return->expressions.push_back(tuple_call);

		return new_return;
	}

	// 8. 初始化列表降级为逐个成员赋值
	// T{a: 1, b: 2} =>
	// var __temp = T();
	// __temp.a = 1;
	// __temp.b = 2;
	std::shared_ptr<x::ast_node> desugar::desugar_object_initializer(x::object_expression &node)
	{
		auto block = std::make_shared<x::block_statement>(node.line(), node.column());

		// 创建临时变量
		std::string temp_name = generate_temp_name() + "_obj";
		auto temp_decl = std::make_shared<x::local_statement>(node.line(), node.column());
		temp_decl->name = temp_name;

		// 默认构造
		auto default_ctor = std::make_shared<x::call_expression>(node.line(), node.column());
		// 这里需要从 object_expression 中获取类型信息
		temp_decl->initializer = default_ctor;
		block->statements.push_back(temp_decl);

		// 逐个成员赋值
		for (const auto &[member_name, value] : node.members)
		{
			auto assign = std::make_shared<x::assignment_expression>(node.line(), node.column());

			auto member_expr = std::make_shared<x::member_expression>(node.line(), node.column());
			auto temp_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
			temp_id->name = temp_name;
			member_expr->object = temp_id;
			member_expr->member = member_name;

			assign->target = member_expr;
			assign->value = value;

			block->statements.push_back(assign);
		}

		// 返回临时变量
		auto temp_id = std::make_shared<x::identifier_expression>(node.line(), node.column());
		temp_id->name = temp_name;
		block->statements.push_back(temp_id);

		return block;
	}

	// 9. 方法调用降级为函数指针调用
	// obj.method(args) => Type::method(&obj, args)
	std::shared_ptr<x::ast_node> desugar::desugar_method_call(x::member_expression &node)
	{
		// 这个转换通常在代码生成阶段处理
		// 这里仅做标记，实际转换可能需要更多上下文信息
		return nullptr;
	}

	// 10. 可空检查降级为 if 语句
	// obj? => if obj != null { obj } else { null }
	std::shared_ptr<x::ast_node> desugar::desugar_null_check(x::ternary_expression &node)
	{
		// 检测模式：condition ? true_expr : false_expr
		// 如果 condition 是标识符且 true_expr 也是同一个标识符，则可能是可空检查

		auto if_stmt = std::make_shared<x::if_statement>(node.line(), node.column());

		// 创建 condition != null
		auto not_null = std::make_shared<x::binary_expression>(node.line(), node.column());
		not_null->left = node.condition;
		not_null->op = x::operator_t::notequal_;
		auto null_expr = std::make_shared<x::null_expression>(node.line(), node.column());
		not_null->right = null_expr;

		if_stmt->condition = not_null;
		if_stmt->then_branch = node.true_expr;
		if_stmt->else_branch = node.false_expr;

		return if_stmt;
	}

	// ========== 辅助函数 ==========

	std::string desugar::generate_temp_name()
	{
		return "__tmp" + std::to_string(_temp_counter++);
	}

	std::shared_ptr<x::class_declaration> desugar::create_closure_class(
		x::closure_expression &node,
		const std::vector<std::string> &captures)
	{
		auto closure_class = std::make_shared<x::class_declaration>(node.line(), node.column());
		closure_class->name = generate_temp_name() + "_Closure";

		// 添加捕获的变量作为成员
		for (const auto &capture : captures)
		{
			auto field = std::make_shared<x::variable_declaration>(node.line(), node.column());
			field->name = capture;
			// 类型需要从符号表中获取
			auto symbol = _table->lookup_symbol(capture);
			if (symbol && symbol->type)
			{
				// 创建类型节点
				auto type_node = std::make_shared<x::identifier_type>(node.line(), node.column());
				type_node->name = symbol->type->name;
				field->type = type_node;
			}
			closure_class->members.push_back(field);
		}

		// 添加 call 方法
		auto call_method = std::make_shared<x::function_declaration>(node.line(), node.column());
		call_method->name = "call";
		call_method->return_type = node.return_type;
		call_method->parameters = node.parameters;
		call_method->body = node.body;
		closure_class->members.push_back(call_method);

		return closure_class;
	}

	std::shared_ptr<x::class_declaration> desugar::create_state_machine_class(
		const std::shared_ptr<x::type_node> &return_type,
		const std::shared_ptr<x::ast_node> &body,
		size_t line,
		size_t column)
	{
		auto state_machine = std::make_shared<x::class_declaration>(line, column);
		state_machine->name = generate_temp_name() + "_StateMachine";

		// 添加状态字段
		auto state_field = std::make_shared<x::variable_declaration>(line, column);
		state_field->name = "state";
		state_field->type = std::make_shared<x::base_type>(x::basetype_t::int32_, line, column);
		state_machine->members.push_back(state_field);

		// 添加 resume 方法
		auto resume_method = std::make_shared<x::function_declaration>(line, column);
		resume_method->name = "resume";
		resume_method->return_type = return_type;
		resume_method->body = body;
		state_machine->members.push_back(resume_method);

		return state_machine;
	}
}
