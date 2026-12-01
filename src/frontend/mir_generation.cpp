#include "mir_generation.h"

#include <algorithm>
#include <format>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <unordered_map>

#include "common/bytecode.h"
#include "hir_node.h"
#include "mir_node.h"

namespace
{
	using namespace x;
	using operand = std::shared_ptr<mir_operand>;
	using global_slots = std::unordered_map<const hir_node *, operand>;

	class function_lowering
	{
	public:
		function_lowering(const hir_function &source, mir_function &target,
			const std::unordered_map<const hir_function *, mir_function *> &functions, const global_slots &globals)
			: _builder(&target), _target(target), _functions(functions), _globals(globals)
		{
			for (const auto &parameter : source.parameters)
				_variables.emplace(parameter.get(), target.parameters[parameter->index]);

			_builder.set_insert_point(target.create_basic_block("entry"));
			statement(*source.body);
			if (!_builder.current_block())
				return;
			if (!target.return_type->is_void())
				throw std::runtime_error(std::format("{}({}:{}): function '{}' may finish without returning {}",
					source.source_path, source.line(), source.column(), source.name(), target.return_type->name));
			_builder.create_ret();
		}

	private:
		void jump_if_reachable(mir_basic_block *target)
		{
			if (_builder.current_block())
				_builder.create_jmp(target);
		}

		void leave_scopes(std::size_t remaining_scopes)
		{
			for (auto scope = _scope_handlers.size(); scope > remaining_scopes; --scope)
			{
				for (auto *cleanup : _scope_handlers[scope - 1] | std::views::reverse)
				{
					_builder.create_exception_control(mirnode_t::inst_leave_handler);
					if (cleanup)
						_builder.create_exception_control(mirnode_t::inst_call_cleanup, cleanup);
				}
			}
		}

		template<typename Body>
		void register_cleanup(Body body)
		{
			auto *origin = _builder.current_block();
			auto *cleanup = _target.create_basic_block("cleanup");
			_builder.set_insert_point(cleanup);
			body();
			if (_builder.current_block())
				_builder.create_exception_control(mirnode_t::inst_ret_cleanup);
			_builder.set_insert_point(origin);
			_builder.create_exception_control(mirnode_t::inst_enter_cleanup, cleanup);
			_scope_handlers.back().push_back(cleanup);
		}

		operand local_slot(const hir_local_stmt &local, const std::shared_ptr<mir_type> &type)
		{
			if (const auto global = _globals.find(&local); global != _globals.end())
				return global->second;
			const auto [entry, inserted] = _variables.try_emplace(&local);
			if (inserted)
				entry->second = _target.create_local(local.name, type);
			return entry->second;
		}

		void statement(const hir_statement &node)
		{
			const auto previous = _builder.exchange_location(node.line(), node.column());
			lower_statement(node);
			_builder.exchange_location(previous.first, previous.second);
		}

		void lower_statement(const hir_statement &node)
		{
			switch (node.kind())
			{
			case hirnode_t::stmt_block:
				_scope_handlers.emplace_back();
				for (const auto &child : static_cast<const hir_block_stmt &>(node).statements)
				{
					if (!_builder.current_block())
						break;
					statement(*child);
				}
				if (_builder.current_block())
					leave_scopes(_scope_handlers.size() - 1);
				_scope_handlers.pop_back();
				return;
			case hirnode_t::stmt_defer:
				register_cleanup([&] { statement(*static_cast<const hir_defer_stmt &>(node).body); });
				return;
			case hirnode_t::stmt_try:
				lower_try(static_cast<const hir_try_stmt &>(node));
				return;
			case hirnode_t::stmt_throw:
			{
				const auto &input = static_cast<const hir_throw_stmt &>(node);
				_builder.create_throw(input.exception ? expression(*input.exception) : _caught_exceptions.back());
				break;
			}
			case hirnode_t::stmt_local:
			{
				const auto &local = static_cast<const hir_local_stmt &>(node);
				auto value = expression(*local.init_value);
				_builder.create_store(local_slot(local, _target.parent()->find_type(local.type->fullname)), value);
				return;
			}
			case hirnode_t::stmt_if:
				lower_if(static_cast<const hir_if_stmt &>(node));
				return;
			case hirnode_t::stmt_while:
				lower_while(static_cast<const hir_while_stmt &>(node));
				return;
			case hirnode_t::stmt_do_while:
				lower_do_while(static_cast<const hir_do_while_stmt &>(node));
				return;
			case hirnode_t::stmt_for:
				lower_for(static_cast<const hir_for_stmt &>(node));
				return;
			case hirnode_t::stmt_foreach:
				lower_foreach(static_cast<const hir_foreach_stmt &>(node));
				return;
			case hirnode_t::stmt_switch:
				lower_switch(static_cast<const hir_switch_stmt &>(node));
				return;
			case hirnode_t::stmt_break:
			{
				const auto target = find_control_target(static_cast<const hir_break_stmt &>(node).label, false);
				leave_scopes(target.scope_count);
				jump_if_reachable(target.exit);
				break;
			}
			case hirnode_t::stmt_continue:
			{
				const auto target = find_control_target(static_cast<const hir_continue_stmt &>(node).label, true);
				leave_scopes(target.scope_count);
				jump_if_reachable(target.continue_target);
				break;
			}
			case hirnode_t::stmt_return:
			{
				const auto &value = static_cast<const hir_return_stmt &>(node).value;
				auto result = value ? expression(*value) : operand{};
				leave_scopes(0);
				if (result)
					_builder.create_ret(result);
				else
					_builder.create_ret();
				break;
			}
			case hirnode_t::stmt_tuple:
			{
				const auto &assignment = static_cast<const hir_tuple_stmt &>(node);
				auto tuple = expression(*assignment.value);
				for (std::size_t i = 0; i < assignment.targets.size(); ++i)
				{
					const auto target = location(*assignment.targets[i]);
					store(target, _builder.create_tuple_element(tuple, i));
				}
				return;
			}
			case hirnode_t::stmt_expr:
				expression(*static_cast<const hir_expr_stmt &>(node).expression);
				return;
			case hirnode_t::stmt_yield:
				lower_yield(static_cast<const hir_yield_stmt &>(node));
				return;
			default:
				throw std::logic_error("unsupported HIR statement in MIR generation");
			}
			_builder.set_insert_point(nullptr);
		}

		void lower_try(const hir_try_stmt &node)
		{
			if (node.finally_block)
			{
				_scope_handlers.emplace_back();
				register_cleanup([&] { statement(*node.finally_block->body); });
			}
			if (node.catch_blocks.empty())
				statement(*node.try_block);
			else
				lower_catch(node);
			if (node.finally_block)
			{
				if (_builder.current_block())
					leave_scopes(_scope_handlers.size() - 1);
				_scope_handlers.pop_back();
			}
		}

		void lower_catch(const hir_try_stmt &node)
		{
			auto *handler = _target.create_basic_block("catch");
			auto *exit = _target.create_basic_block("try.end");
			_builder.create_exception_control(mirnode_t::inst_enter_catch, handler);
			_scope_handlers.push_back({nullptr});
			statement(*node.try_block);
			if (_builder.current_block())
			{
				leave_scopes(_scope_handlers.size() - 1);
				_builder.create_jmp(exit);
			}
			_scope_handlers.pop_back();
			_builder.set_insert_point(handler);
			auto exception = _builder.create_caught_exception();
			_caught_exceptions.push_back(exception);
			for (const auto &clause : node.catch_blocks)
			{
				mir_basic_block *next = nullptr;
				if (clause->exception_type)
				{
					auto type = _target.parent()->find_type(clause->exception_type->fullname);
					auto matches = _builder.create_exception_matches(exception, type);
					auto *match = _target.create_basic_block("catch.match");
					next = _target.create_basic_block("catch.next");
					_builder.create_jz(matches, match, next);
					_builder.set_insert_point(match);
					if (!clause->exception_name.empty())
					{
						auto slot = _target.create_local(clause->exception_name, type);
						_builder.create_store(slot, exception);
						_variables.emplace(clause.get(), std::move(slot));
					}
				}
				statement(*clause->body);
				jump_if_reachable(exit);
				_builder.set_insert_point(next);
			}
			_caught_exceptions.pop_back();
			if (_builder.current_block())
				_builder.create_throw(exception);
			finish_branch(exit);
		}

		void lower_if(const hir_if_stmt &node)
		{
			auto value = expression(*node.condition);
			auto *then_block = _target.create_basic_block("if.then");
			auto *else_block = _target.create_basic_block(node.else_branch ? "if.else" : "if.end");
			_builder.create_jz(value, then_block, else_block);

			_builder.set_insert_point(then_block);
			statement(*node.then_branch);
			auto *then_end = _builder.current_block();
			if (!node.else_branch)
			{
				jump_if_reachable(else_block);
				_builder.set_insert_point(else_block);
				return;
			}

			_builder.set_insert_point(else_block);
			statement(*node.else_branch);
			auto *else_end = _builder.current_block();
			if (!then_end && !else_end)
				return;

			auto *join = _target.create_basic_block("if.end");
			jump_if_reachable(join);
			_builder.set_insert_point(then_end);
			jump_if_reachable(join);
			_builder.set_insert_point(join);
		}

		void lower_while(const hir_while_stmt &node)
		{
			auto *condition_block = _target.create_basic_block("while.condition");
			auto *body = _target.create_basic_block("while.body");
			auto *exit = _target.create_basic_block("while.end");
			_builder.create_jmp(condition_block);

			_builder.set_insert_point(condition_block);
			auto value = expression(*node.condition);
			_builder.create_jz(value, body, exit);

			_builder.set_insert_point(body);
			_control_targets.push_back({condition_block, exit, _scope_handlers.size(), node.label});
			statement(*node.body);
			_control_targets.pop_back();
			jump_if_reachable(condition_block);
			_builder.set_insert_point(exit);
		}

		void lower_for(const hir_for_stmt &node)
		{
			if (node.init)
				statement(*node.init);
			counted_loop(
				node.label,
				[&] { return node.condition ? expression(*node.condition) : operand{}; },
				[&] { statement(*node.body); },
				[&](mir_basic_block *) { if (node.increment) expression(*node.increment); });
		}

		void lower_do_while(const hir_do_while_stmt &node)
		{
			auto *body = _target.create_basic_block("do.body");
			auto *test = _target.create_basic_block("do.test");
			auto *exit = _target.create_basic_block("do.end");
			_builder.create_jmp(body);

			_builder.set_insert_point(body);
			_control_targets.push_back({test, exit, _scope_handlers.size(), node.label});
			statement(*node.body);
			_control_targets.pop_back();
			jump_if_reachable(test);

			if (test->predecessors().empty())
				_target.remove_basic_block(test);
			else
			{
				_builder.set_insert_point(test);
				_builder.create_jz(expression(*node.condition), body, exit);
			}
			finish_branch(exit);
		}

		void lower_foreach(const hir_foreach_stmt &node)
		{
			if (node.range_end)
			{
				lower_range_loop(node);
				return;
			}
			if (node.iterable->result_type->kind == type_kind_t::generator_)
			{
				lower_generator_loop(node);
				return;
			}
			auto array = expression(*node.iterable);
			const auto int_type = _target.parent()->type_int32;
			auto counter = _target.create_local("", int_type);
			_builder.create_store(counter, _builder.create_const_int(0, int_type));
			auto length = _builder.create_arrlen(array)->result;

			auto item = local_slot(*node.value_variable, array->type()->element_type);
			operand index;
			if (node.index_variable)
			{
				index = local_slot(*node.index_variable, int_type);
			}

			counted_loop(
				node.label,
				[&] { return _builder.create_lt(_builder.create_load(counter)->result, length)->result; },
				[&]
				{
					auto current = _builder.create_load(counter)->result;
					auto value = _builder.create_ldelem(array, current)->result;
					_builder.create_store(item, value);
					if (index)
						_builder.create_store(index, current);
					statement(*node.body);
				},
				[&](mir_basic_block *)
				{
					auto current = _builder.create_load(counter)->result;
					auto next = _builder.create_add(current, _builder.create_const_int(1, int_type))->result;
					_builder.create_store(counter, next);
				});
		}

		void lower_generator_loop(const hir_foreach_stmt &node)
		{
			const auto generator = expression(*node.iterable);
			const auto item = local_slot(*node.value_variable, generator->type()->return_type);
			const auto int_type = _target.parent()->type_int32;
			operand index;
			operand counter;
			if (node.index_variable)
			{
				index = local_slot(*node.index_variable, int_type);
				counter = _target.create_local("", int_type);
				_builder.create_store(counter, _builder.create_const_int(0, int_type));
			}
			_scope_handlers.emplace_back();
			register_cleanup([&] { _builder.create_generator_operation(mirnode_t::inst_close_generator, generator); });
			counted_loop(
				node.label,
				[&] { return _builder.create_generator_operation(mirnode_t::inst_next_generator, generator); },
				[&] {
					_builder.create_store(item, _builder.create_generator_operation(mirnode_t::inst_generator_current, generator));
					if (index)
						_builder.create_store(index, _builder.create_load(counter)->result);
					statement(*node.body);
				},
				[&](mir_basic_block *) {
					if (counter)
					{
						const auto current = _builder.create_load(counter)->result;
						_builder.create_store(counter, _builder.create_add(current, _builder.create_const_int(1, int_type))->result);
					}
				});
			if (_builder.current_block())
				leave_scopes(_scope_handlers.size() - 1);
			_scope_handlers.pop_back();
		}

		void lower_yield(const hir_yield_stmt &node)
		{
			if (!node.value)
			{
				_builder.create_yield();
				return;
			}
			auto value = expression(*node.value);
			auto *origin = _builder.current_block();
			auto *close = _target.create_basic_block("generator.close");
			_builder.set_insert_point(close);
			leave_scopes(0);
			_builder.create_ret();
			_builder.set_insert_point(origin);
			_builder.create_yield(std::move(value), close);
		}

		void lower_range_loop(const hir_foreach_stmt &node)
		{
			const auto first = expression(*node.iterable);
			const auto last = expression(*node.range_end);
			const auto type = first->type();
			const auto counter = _target.create_local("", type);
			const auto item = local_slot(*node.value_variable, type);
			_builder.create_store(counter, first);

			const auto int_type = _target.parent()->type_int32;
			operand index;
			operand index_counter;
			if (node.index_variable)
			{
				index = local_slot(*node.index_variable, int_type);
				index_counter = _target.create_local("", int_type);
				_builder.create_store(index_counter, _builder.create_const_int(0, int_type));
			}
			counted_loop(
				node.label,
				[&] {
					const auto current = _builder.create_load(counter)->result;
					return (node.range_inclusive ? _builder.create_le(current, last) :
						_builder.create_lt(current, last))->result;
				},
				[&] {
					_builder.create_store(item, _builder.create_load(counter)->result);
					if (index)
						_builder.create_store(index, _builder.create_load(index_counter)->result);
					statement(*node.body);
				},
				[&](mir_basic_block *exit) {
					const auto current = _builder.create_load(counter)->result;
					if (node.range_inclusive)
					{
						auto *advance = _target.create_basic_block("range.advance");
						_builder.create_jz(_builder.create_eq(current, last)->result, exit, advance);
						_builder.set_insert_point(advance);
					}
					_builder.create_store(counter, _builder.create_add(current, _builder.create_const_int(1, type))->result);
					if (index_counter)
					{
						const auto previous = _builder.create_load(index_counter)->result;
						_builder.create_store(index_counter, _builder.create_add(previous, _builder.create_const_int(1, int_type))->result);
					}
				});
		}

		template<typename Condition, typename Body, typename Advance>
		void counted_loop(std::string_view label, Condition condition, Body execute_body, Advance advance)
		{
			auto *test = _target.create_basic_block("loop.test");
			auto *body = _target.create_basic_block("loop.body");
			auto *increment = _target.create_basic_block("loop.increment");
			auto *exit = _target.create_basic_block("loop.end");
			_builder.create_jmp(test);

			_builder.set_insert_point(test);
			if (auto value = condition())
				_builder.create_jz(value, body, exit);
			else
				_builder.create_jmp(body);

			_builder.set_insert_point(body);
			_control_targets.push_back({increment, exit, _scope_handlers.size(), label});
			execute_body();
			_control_targets.pop_back();
			jump_if_reachable(increment);

			_builder.set_insert_point(nullptr);
			if (increment->predecessors().empty())
				_target.remove_basic_block(increment);
			else
			{
				_builder.set_insert_point(increment);
				advance(exit);
				_builder.create_jmp(test);
			}

			finish_branch(exit);
		}

		void lower_switch(const hir_switch_stmt &node)
		{
			auto selector = expression(*node.condition);
			auto *exit = _target.create_basic_block("switch.end");
			_control_targets.push_back({nullptr, exit, _scope_handlers.size()});

			for (const auto &branch : node.cases)
			{
				auto *body = _target.create_basic_block("switch.case");
				for (const auto &label : branch->values)
				{
					auto value = expression(*label);
					auto matches = _builder.create_eq(selector, value)->result;
					auto *next = _target.create_basic_block("switch.next");
					_builder.create_jz(matches, body, next);
					_builder.set_insert_point(next);
				}

				auto *next = _builder.current_block();
				_builder.set_insert_point(body);
				statement(*branch->body);
				jump_if_reachable(exit);
				_builder.set_insert_point(next);
			}

			if (node.default_case)
				statement(*node.default_case);
			jump_if_reachable(exit);
			_control_targets.pop_back();
			finish_branch(exit);
		}

		void finish_branch(mir_basic_block *exit)
		{
			if (exit->predecessors().empty())
			{
				_builder.set_insert_point(nullptr);
				_target.remove_basic_block(exit);
			}
			else
				_builder.set_insert_point(exit);
		}

		template<typename Then, typename Else>
		operand conditional(operand condition, std::shared_ptr<mir_type> type, Then then_value, Else else_value)
		{
			auto *then_block = _target.create_basic_block("value.then");
			auto *else_block = _target.create_basic_block("value.else");
			auto *join = _target.create_basic_block("value.end");
			auto slot = _target.create_local("", std::move(type));
			_builder.create_jz(condition, then_block, else_block);

			_builder.set_insert_point(then_block);
			_builder.create_store(slot, then_value());
			_builder.create_jmp(join);

			_builder.set_insert_point(else_block);
			_builder.create_store(slot, else_value());
			_builder.create_jmp(join);

			_builder.set_insert_point(join);
			return _builder.create_load(slot)->result;
		}

		operand binary(operator_t op, const operand &left, const operand &right)
		{
			switch (op)
			{
			case operator_t::add_: case operator_t::addassign_: return _builder.create_add(left, right)->result;
			case operator_t::sub_: case operator_t::subassign_: return _builder.create_sub(left, right)->result;
			case operator_t::mul_: case operator_t::mulassign_: return _builder.create_mul(left, right)->result;
			case operator_t::div_: case operator_t::divassign_: return _builder.create_div(left, right)->result;
			case operator_t::mod_: case operator_t::modassign_: return _builder.create_mod(left, right)->result;
			case operator_t::bitand_: case operator_t::andassign_: return _builder.create_and(left, right)->result;
			case operator_t::bitor_: case operator_t::orassign_: return _builder.create_or(left, right)->result;
			case operator_t::bitxor_: case operator_t::xorassign_: return _builder.create_xor(left, right)->result;
			case operator_t::sleft_: case operator_t::sleftassign_: return _builder.create_shl(left, right)->result;
			case operator_t::sright_: case operator_t::srightassign_: return _builder.create_shr(left, right)->result;
			case operator_t::equal_: return _builder.create_eq(left, right)->result;
			case operator_t::notequal_: return _builder.create_ne(left, right)->result;
			case operator_t::less_: return _builder.create_lt(left, right)->result;
			case operator_t::lessequal_: return _builder.create_le(left, right)->result;
			case operator_t::gre_: return _builder.create_gt(left, right)->result;
			case operator_t::greequal_: return _builder.create_ge(left, right)->result;
			default: throw std::logic_error("unsupported HIR binary operator in MIR generation");
			}
		}

		struct address
		{
			operand base;
			operand index;
			std::optional<std::uint32_t> field;
			std::string_view dynamic_field;
			std::vector<std::uint32_t> struct_fields;
		};

		address location(const hir_expression &value)
		{
			if (value.kind() == hirnode_t::expr_index)
			{
				const auto &element = static_cast<const hir_index_expr &>(value);
				return {expression(*element.object), expression(*element.index)};
			}
			if (value.kind() == hirnode_t::expr_member)
			{
				const auto &member = static_cast<const hir_member_expr &>(value);
				if (member.object->result_type->kind == type_kind_t::struct_)
				{
					auto target = location(*member.object);
					target.struct_fields.push_back(member.field_index);
					return target;
				}
				if (member.is_dynamic)
					return {expression(*member.object), {}, {}, member.member_name};
				return {expression(*member.object), {}, member.field_index};
			}
			const auto *declaration = static_cast<const hir_identifier_expr &>(value).resolved;
			if (const auto local = _variables.find(declaration); local != _variables.end())
				return {local->second, {}};
			return {_globals.at(declaration), {}};
		}

		operand load_base(const address &target)
		{
			if (target.index)
				return _builder.create_ldelem(target.base, target.index)->result;
			if (!target.dynamic_field.empty())
				return _builder.create_dynamic_field_load(target.base, target.dynamic_field);
			if (target.field)
				return _builder.create_ldfield(target.base, *target.field)->result;
			return _builder.create_load(target.base)->result;
		}

		operand load(const address &target)
		{
			auto value = load_base(target);
			for (auto field : target.struct_fields)
				value = _builder.create_tuple_element(value, field);
			return value;
		}

		operand replace_field(const operand &record, std::span<const std::uint32_t> path, const operand &value)
		{
			const auto type = record->type();
			std::vector<operand> elements;
			elements.reserve(type->element_types.size());
			for (std::size_t i = 0; i < type->element_types.size(); ++i)
			{
				if (i != path.front())
					elements.push_back(_builder.create_tuple_element(record, i));
				else if (path.size() == 1)
					elements.push_back(value);
				else
					elements.push_back(replace_field(_builder.create_tuple_element(record, i), path.subspan(1), value));
			}
			return _builder.create_tuple(type, std::move(elements));
		}

		void store(const address &target, const operand &input)
		{
			auto value = target.struct_fields.empty() ? input :
				replace_field(load_base(target), target.struct_fields, input);
			if (target.index)
				_builder.create_stelem(target.base, target.index, value);
			else if (!target.dynamic_field.empty())
				_builder.create_dynamic_field_store(target.base, target.dynamic_field, value);
			else if (target.field)
				_builder.create_stfield(target.base, *target.field, value);
			else
				_builder.create_store(target.base, value);
		}

		void require_match(const operand &condition, mir_basic_block *failure)
		{
			auto *success = _target.create_basic_block("match.test");
			_builder.create_jz(condition, success, failure);
			_builder.set_insert_point(success);
		}

		void lower_pattern(const hir_match_pattern &pattern, const operand &subject, mir_basic_block *failure)
		{
			if (pattern.binding)
				_builder.create_store(local_slot(*pattern.binding, subject->type()), subject);
			if (pattern.value)
			{
				const auto first = expression(*pattern.value);
				if (pattern.range_end)
				{
					require_match(_builder.create_ge(subject, first)->result, failure);
					const auto last = expression(*pattern.range_end);
					const auto upper = pattern.range_inclusive ? _builder.create_le(subject, last) : _builder.create_lt(subject, last);
					require_match(upper->result, failure);
				}
				else
					require_match(_builder.create_eq(subject, first)->result, failure);
			}
			for (std::size_t index = 0; index < pattern.elements.size(); ++index)
			{
				const auto &element = pattern.elements[index];
				if (element.binding || element.value || !element.elements.empty())
					lower_pattern(element, _builder.create_tuple_element(subject, index), failure);
			}
		}

		operand lower_match(const hir_match_expr &node)
		{
			auto subject = expression(*node.subject);
			auto *join = _target.create_basic_block("match.end");
			auto result = _target.create_local("", _target.parent()->find_type(node.result_type->fullname));
			for (std::size_t index = 0; index < node.arms.size(); ++index)
			{
				const auto &arm = node.arms[index];
				auto *next = index + 1 < node.arms.size() ? _target.create_basic_block("match.next") : nullptr;
				lower_pattern(arm.pattern, subject, next);
				if (arm.guard)
					require_match(expression(*arm.guard), next);
				_builder.create_store(result, expression(*arm.result));
				_builder.create_jmp(join);
				_builder.set_insert_point(next);
			}
			_builder.set_insert_point(join);
			return _builder.create_load(result)->result;
		}

		operand expression(const hir_expression &node)
		{
			switch (node.kind())
			{
			case hirnode_t::expr_literal:
			{
				const auto &literal = static_cast<const hir_literal_expr &>(node);
				const auto type = _target.parent()->find_type(node.result_type->fullname);
				if (const auto *number = std::get_if<std::int64_t>(&literal.value))
					return _builder.create_const_int(*number, type);
				if (const auto *number = std::get_if<std::uint64_t>(&literal.value))
					return _builder.create_const_uint(*number, type);
				if (const auto *number = std::get_if<double>(&literal.value))
					return _builder.create_const_float(*number, type);
				switch (literal.literal_type)
				{
				case basetype_t::bool_:
					return _builder.create_const_bool(std::get<bool>(literal.value));
				case basetype_t::string_:
					return _builder.create_const_string(std::get<std::string>(literal.value));
				default: throw std::logic_error("unsupported HIR literal in MIR generation");
				}
			}
			case hirnode_t::expr_identifier:
			case hirnode_t::expr_index:
				return load(location(node));
			case hirnode_t::expr_member:
			{
				const auto &member = static_cast<const hir_member_expr &>(node);
				if (member.object->result_type->kind == type_kind_t::struct_)
					return _builder.create_tuple_element(expression(*member.object), member.field_index);
				return load(location(node));
			}
			case hirnode_t::expr_this:
			case hirnode_t::expr_base:
				return _builder.create_load(_target.parameters.front())->result;
			case hirnode_t::expr_null:
			{
				auto null = std::make_shared<mir_const_operand>();
				null->set_type(_target.parent()->find_type(node.result_type->fullname));
				return null;
			}
			case hirnode_t::expr_array:
			{
				const auto &literal = static_cast<const hir_array_expr &>(node);
				const auto int_type = _target.parent()->type_int32;
				const auto type = _target.parent()->find_type(node.result_type->fullname);
				auto array = _builder.create_newarr(type, _builder.create_const_int(literal.elements.size(), int_type))->result;
				for (std::size_t i = 0; i < literal.elements.size(); ++i)
				{
					auto value = expression(*literal.elements[i]);
					_builder.create_stelem(array, _builder.create_const_int(i, int_type), value);
				}
				return array;
			}
			case hirnode_t::expr_new:
			{
				const auto &allocation = static_cast<const hir_new_expr &>(node);
				const auto type = _target.parent()->find_type(allocation.target_type->fullname);
				if (allocation.is_array)
					return _builder.create_newarr(type, expression(*allocation.array_size))->result;
				std::vector<operand> arguments(1);
				for (const auto &argument : allocation.arguments)
					arguments.push_back(expression(*argument));
				auto object = _builder.create_newobj(type, {})->result;
				arguments[0] = object;
				_builder.create_call(_functions.at(allocation.constructor), arguments);
				return object;
			}
			case hirnode_t::expr_tuple:
			{
				const auto &tuple = static_cast<const hir_tuple_expr &>(node);
				std::vector<operand> elements;
				for (const auto &element : tuple.elements)
					elements.push_back(expression(*element));
				auto type = _target.parent()->find_type(node.result_type->fullname);
				return _builder.create_tuple(type, std::move(elements));
			}
			case hirnode_t::expr_closure:
			{
				const auto &closure = static_cast<const hir_closure_expr &>(node);
				std::vector<operand> captures;
				for (const auto &capture : closure.captures)
					captures.push_back(expression(*capture));
				auto signature = _target.parent()->find_type(node.result_type->fullname);
				return _builder.create_closure(_functions.at(closure.target), signature, captures);
			}
			case hirnode_t::expr_cast:
			{
				const auto &cast = static_cast<const hir_cast_expr &>(node);
				auto type = _target.parent()->find_type(cast.target_type->fullname);
				auto value = expression(*cast.operand);
				if (cast.mode == cast_mode::stringify_)
					return _builder.create_stringify(value);
				if ((cast.operand->result_type->is_base() && cast.operand->result_type->base_type == basetype_t::object_) ||
					type == _target.parent()->type_object)
					return _builder.create_cast(value, type, cast.mode, true)->result;
				if (type->is_integer() || type->is_floating())
					return _builder.create_conv(value, type)->result;
				return _builder.create_cast(value, type, cast.mode)->result;
			}
			case hirnode_t::expr_typeof:
				return _builder.create_typeof(expression(*static_cast<const hir_typeof_expr &>(node).target_expr));
			case hirnode_t::expr_binary:
			{
				const auto &input = static_cast<const hir_binary_expr &>(node);
				auto left = expression(*input.left);
				if (input.op == operator_t::and_)
					return conditional(left, _target.parent()->type_bool,
						[&] { return expression(*input.right); }, [&] { return _builder.create_const_bool(false); });
				if (input.op == operator_t::or_)
					return conditional(left, _target.parent()->type_bool,
						[&] { return _builder.create_const_bool(true); }, [&] { return expression(*input.right); });
				auto right = expression(*input.right);
				return binary(input.op, left, right);
			}
			case hirnode_t::expr_unary:
			{
				const auto &input = static_cast<const hir_unary_expr &>(node);
				if (input.op == operator_t::inc_ || input.op == operator_t::dec_)
				{
					const auto target = location(*input.operand);
					auto old = load(target);
					operand one = old->type()->is_floating()
						? _builder.create_const_float(1.0, old->type()) : _builder.create_const_int(1, old->type());
					auto result = binary(input.op == operator_t::inc_ ? operator_t::add_ : operator_t::sub_, old, one);
					store(target, result);
					return input.is_prefix ? result : old;
				}
				auto value = expression(*input.operand);
				switch (input.op)
				{
				case operator_t::await_: return _builder.create_await(value);
				case operator_t::add_: return value;
				case operator_t::sub_: return _builder.create_neg(value)->result;
				case operator_t::bitnot_: return _builder.create_not(value)->result;
				case operator_t::not_: return _builder.create_eq(value, _builder.create_const_bool(false))->result;
				default: throw std::logic_error("unsupported HIR unary operator in MIR generation");
				}
			}
			case hirnode_t::expr_assign:
			{
				const auto &input = static_cast<const hir_assign_expr &>(node);
				const auto target = location(*input.target);
				operand result;
				if (input.op == operator_t::assign_)
					result = expression(*input.value);
				else
				{
					auto old = load(target);
					result = binary(input.op, old, expression(*input.value));
				}
				store(target, result);
				return result;
			}
			case hirnode_t::expr_ternary:
			{
				const auto &input = static_cast<const hir_ternary_expr &>(node);
				auto value = expression(*input.condition);
				return conditional(value, _target.parent()->find_type(node.result_type->fullname),
					[&] { return expression(*input.then_expr); }, [&] { return expression(*input.else_expr); });
			}
			case hirnode_t::expr_match:
				return lower_match(static_cast<const hir_match_expr &>(node));
			case hirnode_t::expr_call:
			{
				const auto &call = static_cast<const hir_call_expr &>(node);
				auto callee = call.indirect ? expression(*call.callee) : operand{};
				auto receiver = call.receiver ? expression(*call.receiver) : operand{};
				std::vector<operand> arguments;
				for (const auto &arg : call.arguments)
					arguments.push_back(expression(*arg));
				if (call.indirect)
					return _builder.create_indirect_call(callee, arguments);
				if (receiver && !call.direct_dispatch && !call.resolved_function->is_async)
					return _builder.create_callvirt(receiver, _functions.at(call.resolved_function), arguments)->result;
				if (receiver)
					arguments.insert(arguments.begin(), receiver);
				if (call.resolved_function && call.resolved_function->is_async)
				{
					const auto &target = *call.resolved_function;
					const bool dispatch = receiver && !call.direct_dispatch &&
						(target.is_virtual || target.receiver->type->kind == type_kind_t::interface_);
					return _builder.create_coroutine(dispatch ? mirnode_t::inst_spawn_method : mirnode_t::inst_spawn_task, _functions.at(&target),
						_target.parent()->find_type(call.result_type->fullname), arguments);
				}
				if (call.resolved_function)
					return _builder.create_call(_functions.at(call.resolved_function), arguments)->result;
				const auto &native = static_cast<const hir_identifier_expr &>(*call.callee);
				if (native.fullname == array_length_name)
					return _builder.create_arrlen(arguments.front())->result;
				return _builder.create_callnative(native.fullname, arguments,
					_target.parent()->find_type(node.result_type->fullname))->result;
			}
			default:
				throw std::logic_error("unsupported HIR expression in MIR generation");
			}
		}

		struct control_target
		{
			mir_basic_block *continue_target;
			mir_basic_block *exit;
			std::size_t scope_count;
			std::string_view label;
		};

		control_target find_control_target(std::string_view label, bool continuing) const
		{
			for (auto target = _control_targets.rbegin(); target != _control_targets.rend(); ++target)
				if ((!continuing || target->continue_target) && (label.empty() || label == target->label))
					return *target;
			throw std::logic_error("missing loop or switch target in MIR generation");
		}

		mir_builder _builder;
		mir_function &_target;
		const std::unordered_map<const hir_function *, mir_function *> &_functions;
		const global_slots &_globals;
		std::unordered_map<const hir_node *, operand> _variables;
		std::vector<control_target> _control_targets;
		std::vector<std::vector<mir_basic_block *>> _scope_handlers;
		std::vector<operand> _caught_exceptions;
	};
}

std::shared_ptr<x::mir_module> x::generate_mir(const hir_module &hir)
{
	auto result = std::make_shared<mir_module>(hir.name());
	for (const auto &enumeration : hir.enums)
	{
		auto type = std::make_shared<mir_type>(enumeration->type->fullname, type_kind_t::enum_);
		type->display_name = enumeration->fullname();
		type->imported_enum_module = enumeration->imported_module;
		type->enum_exported = enumeration->is_exported;
		type->enum_symbol = !enumeration->imported_symbol.empty() ? enumeration->imported_symbol
			: enumeration->is_exported ? enumeration->fullname() : type->name;
		type->enum_members = enumeration->values;
		for (const auto &member : enumeration->values)
			type->enum_values.push_back(member.second);
		std::sort(type->enum_values.begin(), type->enum_values.end());
		type->enum_values.erase(std::unique(type->enum_values.begin(), type->enum_values.end()), type->enum_values.end());
		result->add_type(std::move(type));
	}
	for (const auto &object : hir.classes)
	{
		auto type = std::make_shared<mir_type>(object->type->fullname, type_kind_t::class_);
		type->display_name = object->type->name;
		type->is_abstract = object->is_abstract;
		type->is_final = object->is_final;
		type->imported_object_module = object->imported_module;
		type->object_exported = object->is_exported;
		type->object_symbol = !object->imported_symbol.empty() ? object->imported_symbol
			: object->is_exported ? object->fullname() : object->type->fullname;
		result->add_type(std::move(type));
	}
	for (const auto &contract : hir.interfaces)
	{
		auto type = std::make_shared<mir_type>(contract->type->fullname, type_kind_t::interface_);
		type->display_name = contract->type->name;
		type->imported_object_module = contract->imported_module;
		type->object_exported = contract->is_exported;
		type->object_symbol = !contract->imported_symbol.empty() ? contract->imported_symbol
			: contract->is_exported ? contract->fullname() : contract->type->fullname;
		result->add_type(std::move(type));
	}
	for (const auto &record : hir.structs)
	{
		auto type = std::make_shared<mir_type>(record->type->fullname, type_kind_t::struct_);
		type->display_name = record->type->name;
		type->imported_struct_module = record->imported_module;
		type->struct_exported = record->is_exported;
		type->struct_symbol = !record->imported_symbol.empty() ? record->imported_symbol
			: record->is_exported ? record->fullname() : record->type->fullname;
		result->add_type(std::move(type));
	}
	for (const auto &[name, type] : hir.types)
		if (type->kind == type_kind_t::array_ || type->kind == type_kind_t::tuple_ ||
			type->kind == type_kind_t::function_ || type->kind == type_kind_t::task_ || type->kind == type_kind_t::generator_)
			result->add_type(std::make_shared<mir_type>(name, type->kind));
	for (const auto &[name, type] : hir.types)
		if (type->kind == type_kind_t::array_)
		{
			auto array = result->find_type(name);
			array->element_type = result->find_type(type->element_type->fullname);
			array->dimensions = type->dimensions;
		}
		else if (type->kind == type_kind_t::tuple_)
		{
			auto tuple = result->find_type(name);
			for (const auto &element : type->element_types)
				tuple->element_types.push_back(result->find_type(element->fullname));
		}
		else if (type->kind == type_kind_t::function_)
		{
			auto signature = result->find_type(name);
			signature->return_type = result->find_type(type->return_type->fullname);
			for (const auto &parameter : type->param_types)
				signature->param_types.push_back(result->find_type(parameter->fullname));
		}
		else if (type->kind == type_kind_t::task_ || type->kind == type_kind_t::generator_)
			result->find_type(name)->return_type = result->find_type(type->return_type->fullname);
	for (const auto &object : hir.classes)
	{
		auto type = result->find_type(object->type->fullname);
		if (object->base_class)
			type->base_class = result->find_type(object->base_class->fullname);
		for (const auto &field : object->fields)
			type->fields.push_back({field->name, result->find_type(field->type->fullname),
				!(field->qualified & qualified_t::const_), field->access});
	}
	for (const auto &record : hir.structs)
	{
		auto type = result->find_type(record->type->fullname);
		for (const auto &field : record->fields)
		{
			auto element = result->find_type(field->type->fullname);
			type->fields.push_back({field->name, element, !(field->qualified & qualified_t::const_), access_modifier_t::public_});
			type->element_types.push_back(std::move(element));
		}
	}
	std::unordered_map<const hir_function *, mir_function *> functions;
	for (const auto &source : hir.functions)
	{
		auto target = std::make_shared<mir_function>(source->name());
		target->set_fullname(source->fullname());
		target->set_location(source->line(), source->column());
		target->source_path = source->source_path;
		target->debug_name = source->debug_name;
		target->return_type = result->find_type(source->return_type->fullname);
		target->access = source->access;
		target->is_abstract = source->is_abstract;
		target->is_external = source->is_external;
		target->is_imported_member = source->is_imported_member;
		target->is_constructor = source->is_constructor;
		target->qualifiers = source->qualified;
		target->is_async = source->is_async;
		target->foreign_static = source->foreign_static;
		target->foreign_threaded = source->foreign_threaded;
		target->foreign_fixed_arguments = source->foreign_fixed_arguments;
		target->foreign_library = source->foreign_library;
		target->foreign_symbol = source->foreign_symbol;
		target->imported_module = source->imported_module;
		target->imported_symbol = source->imported_symbol;
		if (source->receiver)
		{
			auto receiver = std::make_shared<mir_param_operand>(0);
			receiver->name = source->receiver->name;
			receiver->set_type(result->find_type(source->receiver->type->fullname));
			target->parameters.push_back(std::move(receiver));
		}
		for (const auto &param : source->parameters)
		{
			auto argument = std::make_shared<mir_param_operand>(param->index);
			argument->name = param->name;
			argument->set_type(result->find_type(param->type->fullname));
			target->parameters.push_back(std::move(argument));
		}
		functions.emplace(source.get(), target.get());
		result->add_function(std::move(target));
	}

	for (const auto &object : hir.classes)
	{
		auto type = result->find_type(object->type->fullname);
		for (const auto *constructor : object->constructors)
			type->class_methods.push_back(functions.at(constructor));
		for (const auto &method : object->methods)
			if (method->parent == object.get())
				type->class_methods.push_back(functions.at(method.get()));
		for (const auto *method : object->virtual_methods)
			type->virtual_methods.push_back(functions.at(method));
		for (const auto &binding : object->interface_bindings)
		{
			auto &dispatch = type->interface_bindings.emplace_back();
			dispatch.type = result->find_type(binding.type->fullname);
			for (const auto *method : binding.methods)
				dispatch.methods.push_back(functions.at(method));
		}
	}
	for (const auto &contract : hir.interfaces)
	{
		auto type = result->find_type(contract->type->fullname);
		for (const auto &base : contract->base_interfaces)
			type->interface_bases.push_back(result->find_type(base->fullname));
		for (const auto &signature : contract->declared_methods)
			type->interface_methods.push_back(functions.at(signature.get()));
	}

	global_slots globals;
	for (const auto &source : hir.globals)
	{
		auto slot = std::make_shared<mir_global_operand>();
		slot->name = source->name;
		slot->imported_module = source->imported_module;
		slot->imported_symbol = source->imported_symbol;
		slot->index = static_cast<std::uint32_t>(result->globals.size());
		slot->is_mutable = !(source->qualified & qualified_t::const_);
		slot->is_thread = source->qualified & qualified_t::thread_local_;
		slot->set_type(result->find_type(source->type->fullname));
		globals.emplace(source.get(), slot);
		result->globals.push_back(std::move(slot));
	}
	for (const auto &source : hir.functions)
	{
		auto &target = *functions.at(source.get());
		if (source->generator_body)
		{
			mir_builder builder(&target);
			builder.set_insert_point(target.create_basic_block("entry"));
			const std::vector<operand> arguments(target.parameters.begin(), target.parameters.end());
			auto generator = builder.create_coroutine(mirnode_t::inst_new_generator, functions.at(source->generator_body),
				target.return_type, arguments);
			builder.create_ret(std::move(generator));
		}
		else if (!source->is_abstract && !source->is_external && !source->is_imported_member && source->imported_module.empty())
			function_lowering(*source, target, functions, globals);
	}
	if (hir.entry)
		result->entry = functions.at(hir.entry);
	if (hir.initializer)
		result->initializer = functions.at(hir.initializer);
	for (const auto &[name, function] : hir.function_exports)
		result->function_exports.emplace_back(name, functions.at(function));
	for (const auto &[name, global] : hir.global_exports)
		result->global_exports.emplace_back(name, static_cast<const mir_global_operand &>(*globals.at(global)).index);
	for (const auto &[name, target] : hir.type_alias_exports)
		result->type_alias_exports.emplace_back(name, result->find_type(target->fullname));
	result->module_imports = hir.module_imports;
	return result;
}
