#include "hir_generation.h"

#include <format>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

#include "ast_node.h"
#include "common/bytecode.h"
#include "hir_node.h"
#include "source_module.h"

namespace
{
	using namespace x;

	class hir_lowering
	{
	public:
		explicit hir_lowering(std::span<const source_module> sources)
			: _sources(sources), _module(std::make_shared<hir_module>(sources.front().program->path())),
			  _functions(sources.size()), _io_aliases(sources.size())
		{
			_module->set_path(sources.front().program->path());
			for (_source_index = 0; _source_index < sources.size(); ++_source_index)
			{
				for (const auto &node : sources[_source_index].program->nodes)
					declare(*node, "");
			}
			_source_index = 0;
			_module->entry = select_entry();

			for (const auto &definition : _definitions)
			{
				_source_index = definition.source_index;
				_function = definition.function;
				_namespace = definition.scope;
				_scopes.emplace_back();
				for (const auto &parameter : _function->parameters)
					_scopes.back().emplace(parameter->name, binding{parameter.get(), parameter->type});
				const auto &body = static_cast<const block_statement &>(*definition.source->body);
				_function->body = block(body);
				_scopes.pop_back();
			}
		}

		std::shared_ptr<hir_module> result() { return std::move(_module); }

	private:
		struct definition
		{
			const function_declaration *source;
			hir_function *function;
			std::size_t source_index;
			std::string scope;
		};

		struct binding
		{
			hir_node *node;
			std::shared_ptr<hir_type> type;
		};

		[[noreturn]] void fail(const ast_node &node, std::string_view message) const
		{
			throw std::runtime_error(std::format("{}({}:{}): {}",
				_sources[_source_index].program->path(), node.line(), node.column(), message));
		}

		template<typename T>
		static std::shared_ptr<T> at(const ast_node &source)
		{
			auto node = std::make_shared<T>();
			node->set_location(source.line(), source.column());
			return node;
		}

		std::shared_ptr<hir_type> type(const type_node &node, bool allow_void)
		{
			if (const auto *array = dynamic_cast<const x::array_type *>(&node))
			{
				if (array->has_fixed_length)
					fail(node, "array types use T[]; supply the length when allocating");
				return array_type_for(node, type(*array->element_type, false));
			}
			if (const auto *base = dynamic_cast<const base_type *>(&node))
			{
				switch (base->type_kind)
				{
				case basetype_t::int32_: return _module->type_int32;
				case basetype_t::bool_: return _module->type_bool;
				case basetype_t::string_: return _module->type_string;
				case basetype_t::void_:
					if (allow_void)
						return _module->type_void;
					fail(node, "void is only allowed as a function return type");
				default: break;
				}
			}
			if (const auto *name = dynamic_cast<const identifier_type *>(&node); name && name->name == "int")
				return _module->type_int32;
			fail(node, "supported types are int32, bool, string, their array types and void");
		}

		std::shared_ptr<hir_type> array_type_for(const ast_node &source, const std::shared_ptr<hir_type> &element)
		{
			if (!element->is_base() || element->is_void())
				fail(source, "arrays require scalar elements of type int32, bool or string");
			const auto name = element->name + "[]";
			if (auto existing = _module->find_type(name))
				return existing;
			auto result = std::make_shared<hir_type>(name, type_kind_t::array_);
			result->element_type = element;
			result->dimensions = 1;
			_module->add_type(result);
			return result;
		}

		void require_type(const ast_node &node, const std::shared_ptr<hir_type> &actual,
			const std::shared_ptr<hir_type> &expected) const
		{
			if (actual != expected)
				fail(node, std::format("expected {}, got {}", expected->name, actual->name));
		}

		void declare(const ast_node &node, const std::string &scope)
		{
			if (const auto *import = dynamic_cast<const import_node *>(&node))
			{
				if (import->source == "std.io")
					_io_aliases[_source_index].insert(import->alias);
				return;
			}

			if (const auto *ns = dynamic_cast<const namespace_declaration *>(&node))
			{
				if (!ns->attributes.empty())
					fail(node, "namespace attributes are not supported");
				for (const auto &member : ns->members)
					declare(*member, scope + ns->name + ".");
				return;
			}

			const auto *source = dynamic_cast<const function_declaration *>(&node);
			if (!source)
				fail(node, "only functions, namespaces and the std.io import are supported at module scope");
			if (!source->body || source->body->ast_type() != astnode_t::block_statement)
				fail(node, "function declarations must have a body");
			if (!source->attributes.empty())
				fail(node, "function attributes are not supported");

			const auto fullname = scope + source->name;
			if (_functions[_source_index].contains(fullname))
				fail(node, std::format("duplicate function '{}'", fullname));

			auto function = std::make_shared<hir_function>(source->name);
			function->source_path = _sources[_source_index].program->path();
			function->set_fullname(_source_index == 0 ? fullname : function->source_path + ":" + fullname);
			function->set_location(node.line(), node.column());
			function->access = source->access_modifier;
			function->return_type = type(*source->return_type, true);

			std::set<std::string> names;
			for (const auto &input : source->parameters)
			{
				if (!names.insert(input->name).second)
					fail(*input, std::format("duplicate parameter '{}'", input->name));
				auto parameter = at<hir_parameter>(*input);
				parameter->name = input->name;
				parameter->type = type(*input->type, false);
				parameter->index = static_cast<std::uint32_t>(function->parameters.size());
				function->parameters.push_back(std::move(parameter));
			}
			_definitions.push_back({source, function.get(), _source_index, scope});
			_functions[_source_index].emplace(fullname, function.get());
			_module->add_function(std::move(function));
		}

		hir_function *select_entry() const
		{
			const auto &root = _functions.front();
			const definition *entry = nullptr;
			const auto top = root.find("main");
			for (const auto &candidate : _definitions)
			{
				if (candidate.source_index != 0 || candidate.function->name() != "main")
					continue;
				if (top != root.end() && candidate.function != top->second)
					continue;
				if (entry)
					fail(*candidate.source, "multiple namespace functions named main; add a top-level main");
				entry = &candidate;
			}
			if (!entry)
				throw std::runtime_error(std::format("{}: missing entry function 'main'", _module->path()));

			auto *function = entry->function;
			if (!function->parameters.empty() ||
				(function->return_type != _module->type_int32 && function->return_type != _module->type_void))
				fail(*entry->source, "entry function must take no arguments and return int32 or void");
			return function;
		}

		const binding *lookup(const std::string &name) const
		{
			for (auto scope = _scopes.rbegin(); scope != _scopes.rend(); ++scope)
			{
				if (const auto entry = scope->find(name); entry != scope->end())
					return &entry->second;
			}
			return nullptr;
		}

		hir_function *find_function(const ast_node &node, const std::string &name) const
		{
			const auto &local = _functions[_source_index];
			auto scope = _namespace;
			for (;;)
			{
				if (const auto target = local.find(scope + name); target != local.end())
					return target->second;
				if (scope.empty())
					break;
				scope.pop_back();
				const auto parent = scope.rfind('.');
				scope.resize(parent == std::string::npos ? 0 : parent + 1);
			}

			const auto dot = name.find('.');
			if (dot == std::string::npos)
				return nullptr;
			const auto &dependencies = _sources[_source_index].dependencies;
			const auto dependency = dependencies.find(name.substr(0, dot));
			if (dependency == dependencies.end())
				return nullptr;
			const auto &imported = _functions[dependency->second];
			const auto target = imported.find(name.substr(dot + 1));
			if (target == imported.end())
				return nullptr;
			if (target->second->access != access_modifier_t::public_)
				fail(node, std::format("function '{}' is private to its source module", name));
			return target->second;
		}

		std::string qualified_name(const ast_node &node)
		{
			if (const auto *name = dynamic_cast<const identifier_expression *>(&node))
			{
				if (lookup(name->name))
					fail(node, std::format("'{}' is a value and cannot be called", name->name));
				return name->name;
			}
			if (const auto *member = dynamic_cast<const member_expression *>(&node))
				return qualified_name(*member->object) + "." + member->member;
			fail(node, "expected a function name");
		}

		std::shared_ptr<hir_block_stmt> block(const block_statement &source)
		{
			auto node = at<hir_block_stmt>(source);
			for (const auto &child : source.statements)
				node->statements.push_back(statement(*child));
			return node;
		}

		std::shared_ptr<hir_statement> scoped_statement(const ast_node &source)
		{
			_scopes.emplace_back();
			auto result = statement(source);
			_scopes.pop_back();
			return result;
		}

		std::shared_ptr<hir_expression> condition(const ast_node &source)
		{
			auto result = expression(source);
			require_type(source, result->result_type, _module->type_bool);
			return result;
		}

		std::shared_ptr<hir_statement> statement(const ast_node &source)
		{
			switch (source.ast_type())
			{
			case astnode_t::block_statement:
			{
				_scopes.emplace_back();
				auto result = block(static_cast<const block_statement &>(source));
				_scopes.pop_back();
				return result;
			}
			case astnode_t::local_statement:
			{
				const auto &input = static_cast<const local_statement &>(source);
				if (!input.initializer)
					fail(source, "local variables require an initializer");
				if (_scopes.back().contains(input.name))
					fail(source, std::format("duplicate local variable '{}'", input.name));
				auto node = at<hir_local_stmt>(source);
				node->name = input.name;
				if (input.type)
					node->type = type(*input.type, false);
				node->init_value = expression(*input.initializer, node->type);
				if (!node->type)
					node->type = node->init_value->result_type;
				if (node->type->is_void())
					fail(source, "cannot initialize a variable with a void expression");
				require_type(source, node->init_value->result_type, node->type);
				_scopes.back().emplace(node->name, binding{node.get(), node->type});
				return node;
			}
			case astnode_t::if_statement:
			{
				const auto &input = static_cast<const if_statement &>(source);
				auto node = at<hir_if_stmt>(source);
				node->condition = condition(*input.condition);
				node->then_branch = scoped_statement(*input.then_branch);
				if (input.else_branch)
					node->else_branch = scoped_statement(*input.else_branch);
				return node;
			}
			case astnode_t::while_statement:
			{
				const auto &input = static_cast<const while_statement &>(source);
				auto node = at<hir_while_stmt>(source);
				node->condition = condition(*input.condition);
				++_loop_depth;
				node->body = scoped_statement(*input.body);
				--_loop_depth;
				return node;
			}
			case astnode_t::do_while_statement:
			{
				const auto &input = static_cast<const do_while_statement &>(source);
				auto node = at<hir_do_while_stmt>(source);
				++_loop_depth;
				node->body = scoped_statement(*input.body);
				--_loop_depth;
				node->condition = condition(*input.condition);
				return node;
			}
			case astnode_t::for_statement:
			{
				const auto &input = static_cast<const for_statement &>(source);
				auto node = at<hir_for_stmt>(source);
				_scopes.emplace_back();
				if (input.init)
					node->init = statement(*input.init);
				if (input.condition)
					node->condition = condition(*input.condition);
				if (input.increment)
					node->increment = expression(*input.increment);
				++_loop_depth;
				node->body = scoped_statement(*input.body);
				--_loop_depth;
				_scopes.pop_back();
				return node;
			}
			case astnode_t::break_statement:
				if (_loop_depth == 0)
					fail(source, "'break' requires a loop");
				return at<hir_break_stmt>(source);
			case astnode_t::foreach_statement:
				return lower_foreach(static_cast<const foreach_statement &>(source));
			case astnode_t::continue_statement:
				if (_loop_depth == 0)
					fail(source, "'continue' requires a loop");
				return at<hir_continue_stmt>(source);
			case astnode_t::return_statement:
			{
				const auto &input = static_cast<const return_statement &>(source);
				auto node = at<hir_return_stmt>(source);
				if (input.expressions.size() > 1)
					fail(source, "multiple return values are not supported");
				if (!input.expressions.empty())
					node->value = expression(*input.expressions.front(), _function->return_type);
				if (node->value && node->value->result_type->is_void())
					fail(source, "cannot return a void expression");
				require_type(source, node->value ? node->value->result_type : _module->type_void, _function->return_type);
				return node;
			}
			default:
				if (dynamic_cast<const x::expression *>(&source))
				{
					auto node = at<hir_expr_stmt>(source);
					node->expression = expression(source);
					return node;
				}
				fail(source, "unsupported statement");
			}
		}

		std::shared_ptr<hir_foreach_stmt> lower_foreach(const foreach_statement &input)
		{
			auto node = at<hir_foreach_stmt>(input);
			node->iterable = expression(*input.collection);
			if (node->iterable->result_type->kind != type_kind_t::array_)
				fail(*input.collection, "foreach requires an array");
			if (!input.index.empty() && input.index == input.iterator)
				fail(input, "foreach value and index require different names");

			_scopes.emplace_back();
			node->value_variable = at<hir_local_stmt>(input);
			node->value_variable->name = input.iterator;
			node->value_variable->type = node->iterable->result_type->element_type;
			_scopes.back().emplace(input.iterator, binding{node->value_variable.get(), node->value_variable->type});
			if (!input.index.empty())
			{
				node->index_variable = at<hir_local_stmt>(input);
				node->index_variable->name = input.index;
				node->index_variable->type = _module->type_int32;
				_scopes.back().emplace(input.index, binding{node->index_variable.get(), _module->type_int32});
			}
			++_loop_depth;
			node->body = scoped_statement(*input.body);
			--_loop_depth;
			_scopes.pop_back();
			return node;
		}

		std::shared_ptr<hir_literal_expr> integer(const ast_node &node, std::int64_t value)
		{
			if (value < std::numeric_limits<std::int32_t>::min()
				|| value > std::numeric_limits<std::int32_t>::max())
				fail(node, "integer literal is out of range for int32");
			auto result = at<hir_literal_expr>(node);
			result->value = value;
			result->result_type = _module->type_int32;
			return result;
		}

		std::shared_ptr<hir_expression> lower_call(const call_expression &input)
		{
			auto name = qualified_name(*input.callee);
			auto node = at<hir_call_expr>(input);
			node->resolved_function = find_function(input, name);
			std::size_t parameter_count;
			if (node->resolved_function)
			{
				parameter_count = node->resolved_function->parameters.size();
				node->result_type = node->resolved_function->return_type;
			}
			else if (name == array_length_name)
			{
				if (input.arguments.size() != 1)
					fail(input, "len expects exactly one array argument");
				auto argument = expression(*input.arguments.front());
				if (argument->result_type->kind != type_kind_t::array_)
					fail(*input.arguments.front(), "len expects an array");
				auto callee = at<hir_identifier_expr>(*input.callee);
				callee->fullname = array_length_name;
				node->callee = std::move(callee);
				node->result_type = _module->type_int32;
				node->arguments.push_back(std::move(argument));
				return node;
			}
			else if (const auto dot = name.find('.'); dot != std::string::npos
				&& name.substr(dot + 1) == "println" && _io_aliases[_source_index].contains(name.substr(0, dot)))
			{
				auto callee = at<hir_identifier_expr>(*input.callee);
				callee->fullname = println_name;
				node->callee = std::move(callee);
				node->result_type = _module->type_void;
				parameter_count = 1;
			}
			else
			{
				fail(input, std::format("unknown function '{}'", name));
			}

			if (input.arguments.size() != parameter_count)
				fail(input, std::format("'{}' expects {} argument(s), got {}", name, parameter_count, input.arguments.size()));
			for (std::size_t i = 0; i < parameter_count; ++i)
			{
				const auto &expected = node->resolved_function
					? node->resolved_function->parameters[i]->type : _module->type_string;
				auto argument = expression(*input.arguments[i], expected);
				require_type(*input.arguments[i], argument->result_type, expected);
				node->arguments.push_back(std::move(argument));
			}
			return node;
		}

		std::shared_ptr<hir_expression> array_literal(const array_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			auto node = at<hir_array_expr>(input);
			if (expected && expected->kind == type_kind_t::array_)
				node->element_type = expected->element_type;

			for (const auto &element : input.elements)
			{
				auto lowered = expression(*element, node->element_type);
				if (!node->element_type)
					node->element_type = lowered->result_type;
				require_type(*element, lowered->result_type, node->element_type);
				node->elements.push_back(std::move(lowered));
			}
			if (!node->element_type)
				fail(input, "an empty array literal requires an array type");
			node->result_type = array_type_for(input, node->element_type);
			return node;
		}

		std::shared_ptr<hir_expression> expression(const ast_node &source, const std::shared_ptr<hir_type> &expected = {})
		{
			switch (source.ast_type())
			{
			case astnode_t::integer_literal:
				return integer(source, static_cast<const integer_literal &>(source).value);
			case astnode_t::true_expression:
			case astnode_t::false_expression:
			{
				auto node = at<hir_literal_expr>(source);
				node->value = source.ast_type() == astnode_t::true_expression;
				node->literal_type = basetype_t::bool_;
				node->result_type = _module->type_bool;
				return node;
			}
			case astnode_t::string_literal:
			{
				auto node = at<hir_literal_expr>(source);
				node->value = static_cast<const string_literal &>(source).value;
				node->literal_type = basetype_t::string_;
				node->result_type = _module->type_string;
				return node;
			}
			case astnode_t::identifier_expression:
			{
				const auto &input = static_cast<const identifier_expression &>(source);
				const auto *variable = lookup(input.name);
				if (!variable)
					fail(source, std::format("unknown variable '{}'", input.name));
				auto node = at<hir_identifier_expr>(source);
				node->name = input.name;
				node->resolved = variable->node;
				node->result_type = variable->type;
				node->is_lvalue = true;
				return node;
			}
			case astnode_t::array_expression:
				return array_literal(static_cast<const array_expression &>(source), expected);
			case astnode_t::index_expression:
			{
				const auto &input = static_cast<const index_expression &>(source);
				auto node = at<hir_index_expr>(input);
				node->object = expression(*input.object);
				if (node->object->result_type->kind != type_kind_t::array_)
					fail(*input.object, "indexing requires an array");
				node->index = expression(*input.index);
				require_type(*input.index, node->index->result_type, _module->type_int32);
				node->result_type = node->object->result_type->element_type;
				node->is_lvalue = true;
				return node;
			}
			case astnode_t::new_expression:
			{
				const auto &input = static_cast<const new_expression &>(source);
				auto node = at<hir_new_expr>(input);
				node->target_type = type(*input.type, false);
				if (node->target_type->kind != type_kind_t::array_ || input.arguments.size() != 1)
					fail(input, "allocate an array with new T[](length)");
				node->is_array = true;
				node->array_size = expression(*input.arguments.front());
				require_type(*input.arguments.front(), node->array_size->result_type, _module->type_int32);
				node->result_type = node->target_type;
				return node;
			}
			case astnode_t::binary_expression:
				return lower_binary(static_cast<const binary_expression &>(source));
			case astnode_t::unary_expression:
				return lower_unary(static_cast<const unary_expression &>(source));
			case astnode_t::assignment_expression:
			{
				const auto &input = static_cast<const assignment_expression &>(source);
				auto node = at<hir_assign_expr>(source);
				node->target = expression(*input.target);
				node->value = expression(*input.value, node->target->result_type);
				node->op = input.op;
				if (!node->target->is_lvalue)
					fail(source, "assignment target must be a variable, parameter or array element");
				node->result_type = node->target->result_type;
				require_type(source, node->value->result_type, node->result_type);
				switch (input.op)
				{
				case operator_t::assign_: break;
				case operator_t::addassign_: case operator_t::subassign_: case operator_t::mulassign_:
				case operator_t::divassign_: case operator_t::modassign_:
					require_type(source, node->result_type, _module->type_int32);
					break;
				default:
					fail(source, "unsupported assignment operator");
				}
				return node;
			}
			case astnode_t::ternary_expression:
			{
				const auto &input = static_cast<const ternary_expression &>(source);
				auto node = at<hir_ternary_expr>(source);
				node->condition = condition(*input.condition);
				node->then_expr = expression(*input.true_expr, expected);
				node->else_expr = expression(*input.false_expr, expected);
				node->result_type = node->then_expr->result_type;
				if (node->result_type->is_void())
					fail(source, "conditional expressions must produce a value");
				require_type(source, node->else_expr->result_type, node->result_type);
				return node;
			}
			case astnode_t::call_expression:
				return lower_call(static_cast<const call_expression &>(source));
			default:
				fail(source, "unsupported expression");
			}
		}

		std::shared_ptr<hir_expression> lower_unary(const unary_expression &input)
		{
			if (input.op == operator_t::sub_ && input.operand->ast_type() == astnode_t::integer_literal)
				return integer(input, -static_cast<const integer_literal &>(*input.operand).value);
			auto node = at<hir_unary_expr>(input);
			node->operand = expression(*input.operand);
			node->op = input.op;
			node->is_prefix = input.is_prefix;
			switch (input.op)
			{
			case operator_t::not_: node->result_type = _module->type_bool; break;
			case operator_t::inc_: case operator_t::dec_:
				if (!node->operand->is_lvalue)
					fail(input, "increment or decrement requires a variable, parameter or array element");
				[[fallthrough]];
			case operator_t::add_: case operator_t::sub_:
				node->result_type = _module->type_int32;
				break;
			default:
				fail(input, "unsupported unary operator");
			}
			require_type(input, node->operand->result_type, node->result_type);
			return node;
		}

		std::shared_ptr<hir_expression> lower_binary(const binary_expression &input)
		{
			auto node = at<hir_binary_expr>(input);
			node->left = expression(*input.left);
			node->right = expression(*input.right);
			node->op = input.op;
			auto type = node->left->result_type;
			require_type(input, node->right->result_type, type);
			switch (node->op)
			{
			case operator_t::add_: case operator_t::sub_: case operator_t::mul_:
			case operator_t::div_: case operator_t::mod_:
				require_type(input, type, _module->type_int32);
				node->result_type = type;
				break;
			case operator_t::less_: case operator_t::lessequal_: case operator_t::gre_: case operator_t::greequal_:
				require_type(input, type, _module->type_int32);
				node->result_type = _module->type_bool;
				break;
			case operator_t::and_: case operator_t::or_:
				require_type(input, type, _module->type_bool);
				[[fallthrough]];
			case operator_t::equal_: case operator_t::notequal_:
				if (type->is_void())
					fail(input, "void expressions cannot be compared");
				node->result_type = _module->type_bool;
				break;
			default:
				fail(input, "unsupported binary operator");
			}
			return node;
		}

		std::span<const source_module> _sources;
		std::shared_ptr<hir_module> _module;
		std::vector<definition> _definitions;
		std::vector<std::map<std::string, hir_function *>> _functions;
		std::vector<std::set<std::string>> _io_aliases;
		std::vector<std::map<std::string, binding>> _scopes;
		hir_function *_function = nullptr;
		std::size_t _source_index = 0;
		std::string _namespace;
		std::size_t _loop_depth = 0;
	};
}

std::shared_ptr<x::hir_module> x::generate_hir(std::span<const source_module> sources)
{
	if (sources.empty())
		throw std::logic_error("expected at least one source module");
	return hir_lowering(sources).result();
}
