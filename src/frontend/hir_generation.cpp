#include "hir_generation.h"

#include <algorithm>
#include <array>
#include <bit>
#include <deque>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

#include "ast_node.h"
#include "common/bytecode.h"
#include "common/module_file.h"
#include "common/numeric.h"
#include "common/standard_library.h"
#include "hir_node.h"
#include "source_module.h"
#include "source_diagnostic.h"

namespace
{
	using namespace x;

	using overload_set = std::vector<hir_function *>;

	class diagnostic_error : public source_diagnostic
	{
	public:
		using source_diagnostic::source_diagnostic;
	};

	class hir_lowering
	{
	public:
		hir_lowering(std::span<const source_module> sources, bool library, std::string_view entry,
			const std::filesystem::path &module_directory, const function_reference_handler &references, const symbol_reference_handler &symbols)
			: _sources(sources), _references(references), _symbols(symbols), _module(std::make_shared<hir_module>(sources.front().program->path())),
			  _functions(sources.size()), _module_functions(sources.size()), _named_types(sources.size()),
			  _module_named_types(sources.size()), _function_templates(sources.size()),
			  _type_templates(sources.size()), _globals(sources.size()),
			  _module_globals(sources.size()), _global_definitions(sources.size()), _standard_aliases(sources.size()), _async_aliases(sources.size())
		{
			_module->set_path(sources.front().program->path());
			_module_import_root = module_directory;
			for (const auto &source : sources)
				for (const auto &[alias, library] : source.binary_libraries)
					for (const auto &contract : library.exports->objects)
					{
						const auto [entry, added] = _object_contracts.emplace(contract.type.get(), &contract);
						if (!added && !entry->second->same_layout(contract))
							throw std::runtime_error("incompatible module interface declarations for '" + contract.name + "'");
					}
			for (_source_index = 0; _source_index < sources.size(); ++_source_index)
			{
				for (const auto &node : sources[_source_index].program->nodes)
					declare_types(*node, "");
			}
			for (const auto &source_types : _named_types)
				for (const auto &[name, declared] : source_types)
					if (declared.alias)
						resolve_alias(declared);
			complete_struct_layouts();
			for (_source_index = 0; _source_index < sources.size(); ++_source_index)
			{
				for (const auto &node : sources[_source_index].program->nodes)
					declare(*node, "");
			}
			complete_type_layouts();
			_layouts_ready = true;
			check_template_bounds();
			_source_index = 0;
			if (library)
				_module->initializer = build_entry(nullptr);
			else
			{
				_module->entry = select_entry(entry);
				if (std::any_of(_global_definitions.begin(), _global_definitions.end(),
					[](const auto &definitions) { return !definitions.empty(); }))
				{
					_module->initializer = build_entry(nullptr);
					_module->entry = build_entry(_module->entry);
				}
			}

			for (std::size_t i = 0; i < _definitions.size(); ++i)
			{
				const auto definition = _definitions[i];
				_source_index = definition.source_index;
				_function = definition.function;
				_namespace = definition.scope;
				_type_bindings = definition.types;
				_scopes.emplace_back();
				std::shared_ptr<hir_block_stmt> initializers;
				if (_function->is_constructor)
					initializers = initialize_fields(*definition.class_source);
				for (const auto &parameter : _function->parameters)
					_scopes.back().emplace(parameter->name, binding{parameter.get(), parameter->type});
				const auto &body = static_cast<const block_statement &>(*definition.source->body);
				_function->body = initializers ? constructor_body(body, *initializers) : block(body);
				_scopes.pop_back();
			}
			if (library)
				collect_exports();
		}

		std::shared_ptr<hir_module> result() { return std::move(_module); }

	private:
		using type_bindings = std::map<std::string, std::shared_ptr<hir_type>>;

		struct definition
		{
			const function_declaration *source;
			hir_function *function;
			std::size_t source_index;
			std::string scope;
			const class_declaration *class_source = nullptr;
			type_bindings types;
		};

		struct function_template
		{
			const template_declaration *source;
			std::size_t source_index;
			std::string scope;
			const template_declaration &declaration() const { return *source; }
			std::vector<std::string> parameters;
			mutable std::map<std::vector<const hir_type *>, hir_function *> instances;
		};

		struct type_template
		{
			std::shared_ptr<declaration> source;
			const template_declaration *syntax;
			std::size_t source_index;
			std::string scope;
			const template_declaration &declaration() const { return *syntax; }
			std::vector<std::string> parameters;
			mutable std::map<std::vector<const hir_type *>, std::shared_ptr<hir_type>> instances;
		};

		struct type_specialization
		{
			const type_template *definition;
			std::vector<std::shared_ptr<hir_type>> arguments;
		};

		struct template_bounds
		{
			const ast_node *site;
			std::size_t site_source;
			const template_declaration *syntax;
			std::size_t definition_source;
			std::string scope;
			type_bindings arguments;
		};

		class type_environment
		{
		public:
			type_environment(hir_lowering &owner, std::size_t index, const std::string &scope, type_bindings bindings)
				: _owner(owner), _source(std::exchange(owner._source_index, index)),
				  _scope(std::exchange(owner._namespace, scope)), _bindings(std::exchange(owner._type_bindings, std::move(bindings)))
			{
			}

			~type_environment()
			{
				_owner._source_index = _source;
				_owner._namespace = std::move(_scope);
				_owner._type_bindings = std::move(_bindings);
			}

		private:
			hir_lowering &_owner;
			std::size_t _source;
			std::string _scope;
			type_bindings _bindings;
		};

		struct class_definition
		{
			const class_declaration *source;
			hir_class_decl *declaration;
			std::size_t source_index;
			std::string scope;
			type_bindings types;
			std::shared_ptr<function_declaration> default_constructor;
			std::size_t depth = 0;
			bool visiting = false;
			bool complete = false;
			const module_object_contract *imported = nullptr;
		};

		struct struct_definition
		{
			const struct_declaration *source;
			hir_struct_decl *declaration;
			std::size_t source_index;
			std::string scope;
		};

		struct interface_definition
		{
			const interface_declaration *source;
			hir_interface_decl *declaration;
			std::size_t source_index;
			std::string scope;
			type_bindings types;
			std::size_t depth = 0;
			bool visiting = false;
			bool complete = false;
			const module_object_contract *imported = nullptr;
		};

		struct binding
		{
			hir_node *node;
			std::shared_ptr<hir_type> type;
			bool is_mutable = true;
		};

		struct named_type
		{
			access_modifier_t access;
			mutable std::shared_ptr<hir_type> type;
			const using_node *alias = nullptr;
			std::size_t source_index = 0;
			std::string scope;
			mutable bool resolving = false;
			source_symbol symbol{};
		};

		struct global_definition
		{
			const variable_declaration *source;
			std::shared_ptr<hir_local_stmt> slot;
			std::string scope;
		};

		void locate_variable(const hir_node &node, std::size_t line, std::size_t column, std::string_view name, source_symbol_kind kind)
		{
			if (_symbols && line)
				_variable_sources.insert_or_assign(&node, located_variable{node.weak_from_this(),
					{_sources[_source_index].program->path(), line, column, name, kind}});
		}

		const source_symbol *variable_symbol(const hir_node *node) const
		{
			const auto found = _variable_sources.find(node);
			return found != _variable_sources.end() && !found->second.node.expired() ? &found->second.symbol : nullptr;
		}

		void record_symbol(const ast_node &source, const source_symbol &symbol, const hir_type &type) const
		{
			const auto where = _sources[_source_index].program->path();
			const auto nominal = _type_sources.find(&type);
			const auto definition = nominal == _type_sources.end() ? nullptr : &nominal->second;
			if (const auto *member = dynamic_cast<const member_expression *>(&source))
				_symbols(where, member->name_line, member->name_column, symbol, type.name, definition);
			else if (const auto *scope = dynamic_cast<const scope_type *>(&source))
				record_symbol(*scope->right_type, symbol, type);
			else if (dynamic_cast<const identifier_expression *>(&source) || dynamic_cast<const identifier_type *>(&source))
				_symbols(where, source.line(), source.column(), symbol, type.name, definition);
		}

		void record_variable_declaration(const hir_node &node, const hir_type &type) const
		{
			if (!_symbols)
				return;
			if (const auto *symbol = variable_symbol(&node))
			{
				const auto nominal = _type_sources.find(&type);
				_symbols(symbol->path, symbol->line, symbol->column, *symbol, type.name,
					nominal == _type_sources.end() ? nullptr : &nominal->second);
			}
		}

		[[noreturn]] void fail(const ast_node &node, std::string_view message) const
		{
			throw diagnostic_error(_sources[_source_index].program->path(), node.line(), node.column(), message);
		}

		template<typename T>
		static std::shared_ptr<T> at(const ast_node &source)
		{
			auto node = std::make_shared<T>();
			node->set_location(source.line(), source.column());
			return node;
		}

		static std::string type_name(const type_node &node)
		{
			if (const auto *name = dynamic_cast<const identifier_type *>(&node))
				return name->name;
			if (const auto *scope = dynamic_cast<const scope_type *>(&node))
			{
				const auto left = type_name(*scope->left_type);
				const auto right = type_name(*scope->right_type);
				if (!left.empty() && !right.empty())
					return left + "." + right;
			}
			return {};
		}

		static const template_type *template_application(const type_node &node, std::string &name)
		{
			if (const auto *applied = dynamic_cast<const template_type *>(&node))
			{
				name = type_name(*applied->identifier);
				return applied;
			}
			if (const auto *scope = dynamic_cast<const scope_type *>(&node))
				if (const auto *applied = dynamic_cast<const template_type *>(scope->right_type.get()))
				{
					const auto prefix = type_name(*scope->left_type);
					const auto member = type_name(*applied->identifier);
					if (!prefix.empty() && !member.empty())
					{
						name = prefix + "." + member;
						return applied;
					}
				}
			return nullptr;
		}

		std::shared_ptr<hir_type> type(const type_node &node, bool allow_void)
		{
			std::string template_name;
			if (const auto *applied = template_application(node, template_name))
			{
				if (template_name == "task")
				{
					if (applied->type_arguments.size() != 1)
						fail(node, "task expects one result type");
					return task_type_for(type(*applied->type_arguments.front(), true));
				}
				if (template_name == "generator")
				{
					if (applied->type_arguments.size() != 1)
						fail(node, "generator expects one element type");
					return generator_type_for(type(*applied->type_arguments.front(), false));
				}
				return specialize_type(node, template_name, applied->type_arguments);
			}
			if (const auto *function = dynamic_cast<const function_type *>(&node))
			{
				std::vector<std::shared_ptr<hir_type>> parameters;
				for (const auto &param : function->parameter_types)
					parameters.push_back(type(*param, false));
				return function_type_for(type(*function->return_type, true), parameters);
			}
			if (const auto *tuple = dynamic_cast<const tuple_type *>(&node))
			{
				std::vector<std::shared_ptr<hir_type>> elements;
				for (const auto &element : tuple->element_types)
					elements.push_back(type(*element, false));
				return tuple_type_for(node, elements);
			}
			if (const auto *array = dynamic_cast<const x::array_type *>(&node))
			{
				if (array->has_fixed_length)
					fail(node, "array types use T[]; supply the length when allocating");
				return array_type_for(node, type(*array->element_type, false));
			}
			if (const auto *base = dynamic_cast<const base_type *>(&node))
			{
				if (const auto *integer = integer_format_of(base->type_kind))
					return _module->find_type(integer->name);
				if (const auto *floating = floating_format_of(base->type_kind))
					return _module->find_type(floating->name);
				switch (base->type_kind)
				{
				case basetype_t::bool_: return _module->type_bool;
				case basetype_t::string_: return _module->type_string;
				case basetype_t::object_: return _module->type_object;
				case basetype_t::cptr_: return _module->find_type("cptr");
				case basetype_t::void_:
					if (allow_void)
						return _module->type_void;
					fail(node, "void is only allowed as a function return type");
				default: break;
				}
			}
			if (const auto name = type_name(node); !name.empty())
			{
				if (name == "int")
					return _module->type_int32;
				if (const auto bound = _type_bindings.find(name); bound != _type_bindings.end())
					return bound->second;
				if (const auto resolved = find_named_type(node, name, &node))
				{
					if (resolved->is_void() && !allow_void)
						fail(node, "void is only allowed as a function return type");
					return resolved;
				}
				fail(node, std::format("unknown type '{}'", name));
			}
			fail(node, "unsupported type");
		}

		std::shared_ptr<hir_type> task_type_for(const std::shared_ptr<hir_type> &result)
		{
			const auto identity = std::format("task<{}>", result->fullname);
			if (auto existing = _module->find_type(identity))
				return existing;
			auto task = std::make_shared<hir_type>(std::format("task<{}>", result->name), type_kind_t::task_);
			task->fullname = identity;
			task->return_type = result;
			_module->add_type(task);
			return task;
		}

		std::shared_ptr<hir_type> generator_type_for(const std::shared_ptr<hir_type> &element)
		{
			const auto identity = std::format("generator<{}>", element->fullname);
			if (auto existing = _module->find_type(identity))
				return existing;
			auto result = std::make_shared<hir_type>(std::format("generator<{}>", element->name), type_kind_t::generator_);
			result->fullname = identity;
			result->return_type = element;
			_module->add_type(result);
			return result;
		}

		std::shared_ptr<hir_type> function_type_for(const std::shared_ptr<hir_type> &result,
			const std::vector<std::shared_ptr<hir_type>> &parameters)
		{
			std::vector<const hir_type *> key{result.get()};
			for (const auto &parameter : parameters)
				key.push_back(parameter.get());
			const auto [entry, inserted] = _function_types.try_emplace(std::move(key));
			if (inserted)
			{
				auto signature = std::make_shared<hir_type>("func", type_kind_t::function_);
				signature->fullname = std::format("<function type {}>", _function_types.size());
				signature->return_type = result;
				signature->param_types = parameters;
				_module->add_type(signature);
				entry->second = std::move(signature);
			}
			return entry->second;
		}

		std::shared_ptr<hir_type> tuple_type_for(const ast_node &source,
			const std::vector<std::shared_ptr<hir_type>> &elements)
		{
			if (elements.size() < 2)
				fail(source, "a tuple requires at least two elements");
			std::vector<const hir_type *> key;
			std::size_t depth = 1;
			for (const auto &element : elements)
			{
				key.push_back(element.get());
				if (const auto depth_entry = _aggregate_depths.find(element.get()); depth_entry != _aggregate_depths.end())
					depth = std::max(depth, depth_entry->second + 1);
			}
			if (depth > max_inheritance_depth)
				fail(source, "array and tuple nesting limit exceeded");
			const auto [entry, inserted] = _tuple_types.try_emplace(std::move(key));
			if (inserted)
			{
				auto result = std::make_shared<hir_type>("tuple", type_kind_t::tuple_);
				result->fullname = std::format("<tuple {}>", _tuple_types.size());
				result->element_types = elements;
				_aggregate_depths.emplace(result.get(), depth);
				_module->add_type(result);
				entry->second = std::move(result);
			}
			return entry->second;
		}

		std::shared_ptr<hir_type> array_type_for(const ast_node &source, const std::shared_ptr<hir_type> &element)
		{
			if (element->is_void())
				fail(source, "an array element cannot be void");
			const auto name = element->name + "[]";
			const auto fullname = element->fullname + "[]";
			if (auto existing = _module->find_type(fullname))
				return existing;
			auto result = std::make_shared<hir_type>(name, type_kind_t::array_);
			result->fullname = fullname;
			result->element_type = element;
			result->dimensions = element->kind == type_kind_t::array_ ? element->dimensions + 1 : 1;
			const auto child = _aggregate_depths.find(element.get());
			const auto depth = child != _aggregate_depths.end() ? child->second + 1 : 1;
			if (depth > max_inheritance_depth)
				fail(source, "array and tuple nesting limit exceeded");
			_aggregate_depths.emplace(result.get(), depth);
			_module->add_type(result);
			return result;
		}

		void require_type(const ast_node &node, const std::shared_ptr<hir_type> &actual,
			const std::shared_ptr<hir_type> &expected) const
		{
			if (!assignable(actual, expected))
			{
				if (actual->name == expected->name)
					fail(node, std::format("incompatible declarations of type '{}'", actual->name));
				fail(node, std::format("expected {}, got {}", expected->name, actual->name));
			}
		}

		static bool assignable(const std::shared_ptr<hir_type> &actual, const std::shared_ptr<hir_type> &expected)
		{
			if (dynamic_object(expected))
				return !actual->is_void();
			for (auto type = actual; type; type = type->base_class)
				if (type == expected || std::find(type->interfaces.begin(), type->interfaces.end(), expected) != type->interfaces.end())
					return true;
			return false;
		}

		static bool dynamic_object(const std::shared_ptr<hir_type> &type)
		{
			return type && type->is_base() && type->base_type == basetype_t::object_;
		}

		static bool object_reference(const std::shared_ptr<hir_type> &type)
		{
			return type && (type->kind == type_kind_t::class_ || type->kind == type_kind_t::interface_);
		}

		std::int32_t checked_enum_value(const ast_node &node, std::int64_t value) const
		{
			if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max())
				fail(node, "enum value is out of range for int32");
			return static_cast<std::int32_t>(value);
		}

		std::int32_t enum_constant(const ast_node &source, const hir_enum_decl &enumeration) const
		{
			if (const auto *literal = dynamic_cast<const integer_literal *>(&source))
				return checked_enum_value(source, literal->value);
			if (const auto *name = dynamic_cast<const identifier_expression *>(&source))
			{
				const auto item = enumeration.values.find(name->name);
				if (item == enumeration.values.end())
					fail(source, std::format("unknown previous enum member '{}'", name->name));
				return item->second;
			}
			if (const auto *unary = dynamic_cast<const unary_expression *>(&source))
			{
				if (unary->op == operator_t::sub_)
				{
					if (const auto *literal = dynamic_cast<const integer_literal *>(unary->operand.get()))
						return checked_enum_value(source, -literal->value);
					return checked_enum_value(source, -std::int64_t{enum_constant(*unary->operand, enumeration)});
				}
				if (unary->op == operator_t::add_)
					return enum_constant(*unary->operand, enumeration);
				if (unary->op == operator_t::bitnot_)
					return ~enum_constant(*unary->operand, enumeration);
			}
			if (const auto *binary = dynamic_cast<const binary_expression *>(&source))
			{
				const std::int64_t left = enum_constant(*binary->left, enumeration);
				const std::int64_t right = enum_constant(*binary->right, enumeration);
				switch (binary->op)
				{
				case operator_t::add_: return checked_enum_value(source, left + right);
				case operator_t::sub_: return checked_enum_value(source, left - right);
				case operator_t::mul_: return checked_enum_value(source, left * right);
				case operator_t::div_: case operator_t::mod_:
					if (right == 0)
						fail(source, "division by zero in enum value");
					return checked_enum_value(source, binary->op == operator_t::div_ ? left / right : left % right);
				case operator_t::bitand_: return static_cast<std::int32_t>(left & right);
				case operator_t::bitor_: return static_cast<std::int32_t>(left | right);
				case operator_t::bitxor_: return static_cast<std::int32_t>(left ^ right);
				case operator_t::sleft_: case operator_t::sright_:
					if (right < 0 || right >= 32)
						fail(source, "enum shift count must be between 0 and 31");
					if (binary->op == operator_t::sleft_)
						return checked_enum_value(source, left * (std::int64_t{1} << right));
					return static_cast<std::int32_t>(left >> right);
				default: break;
				}
			}
			fail(source, "enum value requires an integer constant expression");
		}

		void declare_types(const ast_node &node, const std::string &scope)
		{
			if (const auto *import = dynamic_cast<const import_node *>(&node))
			{
				if (_sources[_source_index].binary_libraries.contains(import->alias))
				{
					const auto &library = *_sources[_source_index].binary_libraries.at(import->alias).exports;
					const auto prefix = import->alias.empty() ? std::string{} : import->alias + ".";
					auto &types = _module_named_types[_source_index];
					for (const auto &symbol : library.enums)
						if (symbol.type->enumeration->is_public)
							types.emplace(prefix + symbol.type->enumeration->name, symbol.type);
					for (const auto &[index, record] : library.structs)
						if (record->structure->is_public)
							types.emplace(prefix + record->nominal->symbol, record);
					for (const auto &contract : library.objects)
						if (!contract.imported && (contract.flags & public_object_contract))
							types.emplace(prefix + contract.type->nominal->symbol, contract.type);
					for (const auto &alias : library.type_aliases)
						if (!types.emplace(prefix + alias.name, alias.target).second)
							fail(node, "duplicate library type name '" + alias.name + "'");
				}
				return;
			}
			if (const auto *ns = dynamic_cast<const namespace_declaration *>(&node))
			{
				for (const auto &member : ns->members)
					declare_types(*member, scope + ns->name + ".");
				return;
			}
			if (const auto *generic = dynamic_cast<const template_declaration *>(&node))
			{
				if (generic->function)
					register_function_template(*generic, scope);
				else
					register_type_template(*generic, scope);
				return;
			}
			if (const auto *alias = dynamic_cast<const using_node *>(&node))
			{
				if (!alias->attributes.empty())
					fail(node, "type alias attributes are not supported");
				register_type(node, alias->name, scope + alias->name,
					{alias->access_modifier, {}, alias, _source_index, scope});
				return;
			}
			if (const auto *contract = dynamic_cast<const interface_declaration *>(&node))
			{
				const auto name = scope + contract->name;
				auto type = declare_interface_type(*contract, scope, name, std::format("{}:{}", _source_index, name));
				register_type(node, contract->name, name, {contract->access_modifier, std::move(type)});
				return;
			}
			if (const auto *object = dynamic_cast<const class_declaration *>(&node))
			{
				const auto name = scope + object->name;
				auto type = declare_class_type(*object, scope, name, std::format("{}:{}", _source_index, name));
				register_type(node, object->name, name, {object->access_modifier, std::move(type)});
				return;
			}
			if (const auto *record = dynamic_cast<const struct_declaration *>(&node))
			{
				if (!record->attributes.empty() || record->name == "int")
					fail(node, "invalid struct name or attributes");
				if (record->variables.empty())
					fail(node, "struct requires at least one field");
				const auto name = scope + record->name;
				auto declaration = std::make_shared<hir_struct_decl>(record->name);
				declaration->set_location(node.line(), node.column());
				declaration->set_fullname(name);
				declaration->access = record->access_modifier;
				declaration->type = std::make_shared<hir_type>(name, type_kind_t::struct_);
				declaration->type->fullname = std::format("{}:{}", _source_index, name);
				register_type(node, record->name, name, {record->access_modifier, declaration->type});
				_struct_types.emplace(declaration->type.get(), declaration.get());
				_struct_definitions.push_back({record, declaration.get(), _source_index, scope});
				_module->add_type(declaration->type);
				_module->structs.push_back(std::move(declaration));
				return;
			}
			const auto *source = dynamic_cast<const enum_declaration *>(&node);
			if (!source)
				return;
			if (!source->attributes.empty())
				fail(node, "enum attributes are not supported");
			if (source->name == "int")
				fail(node, "enum names cannot use the built-in type alias 'int'");
			const auto name = scope + source->name;
			if (source->values.empty())
				fail(node, "enum requires at least one member");
			auto enumeration = std::make_shared<hir_enum_decl>(source->name);
			enumeration->set_location(node.line(), node.column());
			enumeration->set_fullname(name);
			enumeration->access = source->access_modifier;
			enumeration->type = std::make_shared<hir_type>(name, type_kind_t::enum_);
			enumeration->type->fullname = std::format("{}:{}", _source_index, name);
			register_type(node, source->name, name, {enumeration->access, enumeration->type});
			std::int64_t next = 0;
			for (const auto &member : source->values)
			{
				if (enumeration->values.contains(member->name))
					fail(*member, std::format("duplicate enum member '{}'", member->name));
				const auto value = member->value ? enum_constant(*member->value, *enumeration)
					: checked_enum_value(*member, next);
				enumeration->values.emplace(member->name, value);
				next = std::int64_t{value} + 1;
			}
			_enum_types.emplace(enumeration->type.get(), enumeration.get());
			_module->add_type(enumeration->type);
			_module->enums.push_back(std::move(enumeration));
		}

		std::shared_ptr<hir_type> declare_interface_type(const interface_declaration &source, const std::string &scope,
			const std::string &name, const std::string &identity)
		{
			if (!source.attributes.empty())
				fail(source, "interface attributes are not supported");
			auto declaration = std::make_shared<hir_interface_decl>(source.name);
			declaration->set_fullname(name);
			declaration->set_location(source.line(), source.column());
			declaration->access = source.access_modifier;
			auto type = std::make_shared<hir_type>(name, type_kind_t::interface_);
			type->fullname = identity;
			declaration->type = type;
			_interface_types.emplace(type.get(), declaration.get());
			_interface_indices.emplace(declaration.get(), _interface_definitions.size());
			_interface_definitions.push_back({&source, declaration.get(), _source_index, scope, _type_bindings});
			_module->add_type(type);
			_module->interfaces.push_back(std::move(declaration));
			return type;
		}

		std::shared_ptr<hir_type> declare_class_type(const class_declaration &source, const std::string &scope,
			const std::string &name, const std::string &identity)
		{
			if (!source.attributes.empty())
				fail(source, "class attributes are not supported");
			auto declaration = std::make_shared<hir_class_decl>(source.name);
			declaration->set_fullname(name);
			declaration->set_location(source.line(), source.column());
			declaration->access = source.access_modifier;
			declaration->is_final = source.is_final;
			declaration->is_abstract = source.is_abstract;
			auto type = std::make_shared<hir_type>(name, type_kind_t::class_);
			type->fullname = identity;
			declaration->type = type;
			_class_types.emplace(type.get(), declaration.get());
			_class_indices.emplace(declaration.get(), _class_definitions.size());
			_class_definitions.push_back({&source, declaration.get(), _source_index, scope, _type_bindings, {}});
			_module->add_type(type);
			_module->classes.push_back(std::move(declaration));
			return type;
		}

		void register_type(const ast_node &source, const std::string &name, const std::string &fullname,
			named_type declared)
		{
			if (_symbols)
			{
				const auto &node = static_cast<const declaration &>(source);
				declared.symbol = {_sources[_source_index].program->path(), node.name_line, node.name_column, name, source_symbol_kind::type};
				if (declared.type && node.name_line)
					_type_sources.emplace(declared.type.get(), declared.symbol);
			}
			if (name == "int" || !_named_types[_source_index].emplace(fullname, std::move(declared)).second)
				fail(source, std::format("duplicate type '{}'", fullname));
		}

		std::vector<std::string> template_parameters(const template_declaration &source)
		{
			if (!source.attributes.empty())
				fail(source, "template attributes are not supported");
			std::vector<std::string> parameters;
			std::set<std::string> names;
			for (const auto &parameter : source.parameters)
			{
				const auto *name = dynamic_cast<const identifier_type *>(parameter.name.get());
				if (!name || name->name == "int")
					fail(*parameter.name, "expected a template parameter name");
				if (!names.insert(name->name).second)
					fail(*parameter.name, std::format("duplicate template parameter '{}'", name->name));
				parameters.push_back(name->name);
			}
			return parameters;
		}

		void register_function_template(const template_declaration &source, const std::string &scope)
		{
			if (!source.function->body)
				fail(source, "a function template requires a body");
			if (!_function_templates[_source_index].emplace(scope + source.name,
				function_template{&source, _source_index, scope, template_parameters(source), {}}).second)
				fail(source, std::format("duplicate function template '{}'", scope + source.name));
		}

		void register_type_template(const template_declaration &source, const std::string &scope)
		{
			auto target = source.nominal;
			if (!target)
			{
				auto object = std::make_shared<class_declaration>(source.line(), source.column());
				object->name = source.name;
				object->access_modifier = source.access_modifier;
				object->members = source.members;
				object->base_class = source.base_class;
				object->interfaces = source.interfaces;
				target = std::move(object);
			}
			if (!_type_templates[_source_index].emplace(scope + source.name,
				type_template{std::move(target), &source, _source_index, scope, template_parameters(source), {}}).second)
				fail(source, std::format("duplicate type template '{}'", scope + source.name));
		}

		void queue_template_bounds(const ast_node &site, const template_declaration &syntax, std::size_t source,
			const std::string &scope, const type_bindings &arguments)
		{
			if (std::any_of(syntax.parameters.begin(), syntax.parameters.end(), [](const auto &param) {
				return !param.bounds.empty();
			}))
				_pending_template_bounds.push_back({&site, _source_index, &syntax, source, scope, arguments});
		}

		void check_template_bounds()
		{
			if (!_layouts_ready || _building_layouts || _checking_template_bounds || _pending_template_bounds.empty())
				return;
			_checking_template_bounds = true;
			try
			{
				while (!_pending_template_bounds.empty())
				{
					const auto pending = std::move(_pending_template_bounds.front());
					_pending_template_bounds.pop_front();
					for (const auto &parameter : pending.syntax->parameters)
					{
						const auto &name = static_cast<const identifier_type &>(*parameter.name).name;
						const auto &argument = pending.arguments.at(name);
						for (const auto &bound : parameter.bounds)
						{
							std::shared_ptr<hir_type> required;
							{
								const type_environment context(*this, pending.definition_source, pending.scope, pending.arguments);
								required = type(*bound, false);
								if (!object_reference(required))
									fail(*bound, "template type bound must name a class or interface");
							}
							if (!assignable(argument, required))
							{
								const type_environment context(*this, pending.site_source, {}, {});
								fail(*pending.site, std::format("type '{}' does not satisfy bound '{}' for template parameter '{}'",
									argument->name, required->name, name));
							}
						}
					}
				}
			}
			catch (const diagnostic_error &error)
			{
				// An invalid specialization may already be referenced by another declaration.
				throw source_diagnostic(error);
			}
			_checking_template_bounds = false;
		}

		std::shared_ptr<hir_type> specialize_type(const ast_node &site, const std::string &name,
			std::span<const std::shared_ptr<type_node>> arguments)
		{
			const auto [generic, imported] = find_name(name, _type_templates);
			if (!generic)
				fail(site, std::format("unknown type template '{}'", name));
			if (imported && generic->source->access_modifier != access_modifier_t::public_)
				fail(site, std::format("type template '{}' is private to its source module", name));
			if (arguments.size() != generic->parameters.size())
				fail(site, std::format("type template '{}' expects {} type argument(s)", name, generic->parameters.size()));

			std::vector<const hir_type *> key;
			std::vector<std::shared_ptr<hir_type>> actual_types;
			type_bindings bindings;
			const auto *object = dynamic_cast<const class_declaration *>(generic->source.get());
			const auto *contract = dynamic_cast<const interface_declaration *>(generic->source.get());
			auto display = generic->scope + (object ? object->name : contract->name) + "<";
			for (std::size_t i = 0; i < arguments.size(); ++i)
			{
				auto argument = type(*arguments[i], false);
				if (display.size() < 512)
				{
					if (i)
						display += ", ";
					display += argument->name;
				}
				key.push_back(argument.get());
				actual_types.push_back(argument);
				bindings.emplace(generic->parameters[i], std::move(argument));
			}
			if (const auto existing = generic->instances.find(key); existing != generic->instances.end())
				return existing->second;
			if (_specialization_count >= 4096)
				fail(site, "template specialization limit exceeded");
			if (display.size() >= 512)
				display += "...";
			display += ">";
			const auto identity = std::format("<type specialization {}>", ++_specialization_count);
			queue_template_bounds(site, generic->declaration(), generic->source_index, generic->scope, bindings);
			std::shared_ptr<hir_type> result;
			{
				const type_environment context(*this, generic->source_index, generic->scope, std::move(bindings));
				result = object ? declare_class_type(*object, generic->scope, display, identity)
					: declare_interface_type(*contract, generic->scope, display, identity);
				generic->instances.emplace(std::move(key), result);
				_type_specializations.emplace(result.get(), type_specialization{generic, std::move(actual_types)});
			}
			if (_layouts_ready && !_building_layouts)
				complete_type_layouts();
			return result;
		}

		void declare(const ast_node &node, const std::string &scope)
		{
			if (const auto *import = dynamic_cast<const import_node *>(&node))
			{
				if (_sources[_source_index].binary_libraries.contains(import->alias))
					declare_module_import(*import);
				else if (import->import_type == import_t::source_ && import->source == "std.internal")
					_standard_aliases[_source_index].insert(import->alias);
				else if (import->import_type == import_t::source_ && import->source == "std.async")
					_async_aliases[_source_index].insert(import->alias);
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

			if (node.ast_type() == astnode_t::enum_declaration || node.ast_type() == astnode_t::class_declaration ||
				node.ast_type() == astnode_t::struct_declaration || node.ast_type() == astnode_t::interface_declaration ||
				node.ast_type() == astnode_t::using_node)
				return;
			if (node.ast_type() == astnode_t::template_declaration)
				return;
			if (const auto *global = dynamic_cast<const variable_declaration *>(&node))
			{
				declare_global(*global, scope);
				return;
			}
			const auto *source = dynamic_cast<const function_declaration *>(&node);
			if (!source)
				fail(node, "unsupported declaration at module scope");
			if (source->is_constructor)
				fail(node, "'construct' is only allowed inside a class");

			const auto fullname = scope + source->name;
			const auto function = declare_function(*source, scope, fullname);
			auto &overloads = _functions[_source_index][fullname];
			if (std::any_of(overloads.begin(), overloads.end(),
				[&](auto *other) { return same_parameters(*other, *function); }))
				fail(node, std::format("duplicate function signature '{}'", fullname));
			overloads.push_back(function.get());
		}

		std::shared_ptr<hir_type> imported_type(const ast_node &source, const module_type_ref &shape)
		{
			if (!shape)
				return _module->type_void;
			if (const auto known = _imported_types.find(shape.get()); known != _imported_types.end())
				return known->second;
			std::shared_ptr<hir_type> result;
			switch (shape->kind)
			{
			case module_type_kind::primitive:
				result = type(base_type(shape->primitive, source.line(), source.column()), false);
				break;
			case module_type_kind::array:
				result = array_type_for(source, imported_type(source, shape->children.front()));
				break;
			case module_type_kind::tuple:
			{
				std::vector<std::shared_ptr<hir_type>> elements;
				for (const auto &child : shape->children)
					elements.push_back(imported_type(source, child));
				result = tuple_type_for(source, elements);
				break;
			}
			case module_type_kind::function:
			{
				std::vector<std::shared_ptr<hir_type>> parameters;
				for (const auto &param : std::span(shape->children).subspan(1))
					parameters.push_back(imported_type(source, param));
				result = function_type_for(imported_type(source, shape->children.front()), parameters);
				break;
			}
			case module_type_kind::task:
				result = task_type_for(imported_type(source, shape->children.front()));
				break;
			case module_type_kind::generator:
				result = generator_type_for(imported_type(source, shape->children.front()));
				break;
			case module_type_kind::enumeration:
				result = declare_imported_enum(source, *shape->enumeration);
				break;
			case module_type_kind::structure:
				result = declare_imported_struct(source, shape);
				break;
			case module_type_kind::interface_:
				result = declare_imported_interface(source, *_object_contracts.at(shape.get()));
				break;
			case module_type_kind::class_:
				result = declare_imported_class(source, *_object_contracts.at(shape.get()));
				break;
			}
			_imported_types.emplace(shape.get(), result);
			if (shape->nominal && _layouts_ready && !_building_layouts)
				complete_type_layouts();
			return result;
		}

		std::string library_path(const ast_node &source, const std::filesystem::path &file)
		{
			if (_module_import_root.empty())
				_module_import_root = std::filesystem::canonical(utf8_path(_module->path())).parent_path();
			const auto relative = file.lexically_relative(_module_import_root);
			if (relative.empty())
				fail(source, "cannot describe the library path relative to the root source");
			const auto path = relative.generic_u8string();
			return {path.begin(), path.end()};
		}

		std::shared_ptr<hir_type> declare_imported_enum(const ast_node &source, const module_enum_type &contract)
		{
			auto enumeration = std::make_shared<hir_enum_decl>(contract.name);
			enumeration->set_location(source.line(), source.column());
			enumeration->set_fullname(contract.name);
			enumeration->imported_module = library_path(source, contract.file);
			enumeration->imported_symbol = contract.symbol;
			enumeration->is_exported = contract.is_public;
			enumeration->values = contract.members;
			auto type = std::make_shared<hir_type>(contract.name, type_kind_t::enum_);
			type->fullname = std::format("<imported enum {}>", _imported_types.size());
			enumeration->type = type;
			_enum_types.emplace(type.get(), enumeration.get());
			_module->add_type(type);
			_module->enums.push_back(std::move(enumeration));
			return type;
		}

		std::shared_ptr<hir_type> declare_imported_struct(const ast_node &source, const module_type_ref &shape)
		{
			const auto &contract = *shape->structure;
			auto declaration = std::make_shared<hir_struct_decl>(contract.name);
			declaration->set_location(source.line(), source.column());
			declaration->set_fullname(contract.name);
			declaration->imported_module = library_path(source, shape->nominal->file);
			declaration->imported_symbol = shape->nominal->symbol;
			declaration->is_exported = contract.is_public;
			auto type = std::make_shared<hir_type>(contract.name, type_kind_t::struct_);
			type->fullname = std::format("<imported struct {}>", _struct_types.size());
			declaration->type = type;
			_imported_types.emplace(shape.get(), type);
			_struct_types.emplace(type.get(), declaration.get());
			_aggregate_depths.emplace(type.get(), shape->depth);
			for (std::size_t i = 0; i < contract.fields.size(); ++i)
			{
				const auto &[name, is_mutable] = contract.fields[i];
				auto field = at<hir_local_stmt>(source);
				field->name = name;
				field->qualified = is_mutable ? qualified_t::none_ : qualified_t::const_;
				field->type = imported_type(source, shape->children[i]);
				type->element_types.push_back(field->type);
				declaration->fields.push_back(std::move(field));
			}
			_module->add_type(type);
			_module->structs.push_back(std::move(declaration));
			return type;
		}

		std::shared_ptr<hir_type> declare_imported_interface(const ast_node &source, const module_object_contract &contract)
		{
			const auto &nominal = *contract.type->nominal;
			auto declaration = std::make_shared<hir_interface_decl>(contract.name);
			declaration->set_fullname(contract.name);
			declaration->set_location(source.line(), source.column());
			declaration->imported_module = library_path(source, nominal.file);
			declaration->imported_symbol = nominal.symbol;
			declaration->is_exported = (contract.flags & public_object_contract) != 0;
			auto type = std::make_shared<hir_type>(contract.name, type_kind_t::interface_);
			type->fullname = std::format("<imported interface {}>", _imported_types.size());
			declaration->type = type;
			_interface_types.emplace(type.get(), declaration.get());
			_interface_indices.emplace(declaration.get(), _interface_definitions.size());
			_interface_definitions.push_back({.source = nullptr, .declaration = declaration.get(),
				.source_index = _source_index, .imported = &contract});
			_module->add_type(type);
			_module->interfaces.push_back(std::move(declaration));
			return type;
		}

		std::shared_ptr<hir_type> declare_imported_class(const ast_node &source, const module_object_contract &contract)
		{
			const auto &nominal = *contract.type->nominal;
			auto declaration = std::make_shared<hir_class_decl>(contract.name);
			declaration->set_fullname(contract.name);
			declaration->set_location(source.line(), source.column());
			declaration->imported_module = library_path(source, nominal.file);
			declaration->imported_symbol = nominal.symbol;
			declaration->is_exported = (contract.flags & public_object_contract) != 0;
			declaration->is_abstract = (contract.flags & abstract_object_contract) != 0;
			declaration->is_final = (contract.flags & final_object_contract) != 0;
			auto type = std::make_shared<hir_type>(contract.name, type_kind_t::class_);
			type->fullname = std::format("<imported class {}>", _imported_types.size());
			declaration->type = type;
			_class_types.emplace(type.get(), declaration.get());
			_class_indices.emplace(declaration.get(), _class_definitions.size());
			_class_definitions.push_back({.source = nullptr, .declaration = declaration.get(),
				.source_index = _source_index, .imported = &contract});
			_module->add_type(type);
			_module->classes.push_back(std::move(declaration));
			return type;
		}

		void declare_module_import(const import_node &declaration)
		{
			const auto &library = _sources[_source_index].binary_libraries.at(declaration.alias);
			const auto prefix = declaration.alias.empty() ? std::string{} : declaration.alias + ".";
			if (_import_paths.insert(library.runtime_path).second)
				_module->module_imports.push_back(library.runtime_path);
			for (const auto &symbol : library.exports->functions)
			{
				const auto name = prefix + symbol.name;
				auto function = std::make_shared<hir_function>(name);
				function->set_fullname(std::format("<module import {}:{}:{}>", _source_index, name, symbol.index));
				function->source_path = _sources[_source_index].program->path();
				function->set_location(declaration.line(), declaration.column());
				function->is_async = symbol.is_async;
				function->imported_module = library.runtime_path;
				function->imported_symbol = symbol.name;
				function->return_type = imported_type(declaration, symbol.signature.result);
				for (const auto &parameter_type : symbol.signature.parameters)
				{
					auto parameter = at<hir_parameter>(declaration);
					parameter->index = static_cast<std::uint32_t>(function->parameters.size());
					parameter->type = imported_type(declaration, parameter_type);
					function->parameters.push_back(std::move(parameter));
				}
				_module_functions[_source_index][name].push_back(function.get());
				_module->add_function(std::move(function));
			}
			for (const auto &symbol : library.exports->globals)
			{
				auto slot = at<hir_local_stmt>(declaration);
				slot->name = prefix + symbol.name;
				slot->type = imported_type(declaration, symbol.signature.type);
				slot->access = access_modifier_t::public_;
				slot->qualified = symbol.signature.is_mutable ? qualified_t::none_ : qualified_t::const_;
				if (symbol.signature.is_thread)
					slot->qualified = slot->qualified | qualified_t::thread_local_;
				slot->imported_module = library.runtime_path;
				slot->imported_symbol = symbol.name;
				_module_globals[_source_index].emplace(slot->name, slot.get());
				_module->globals.push_back(std::move(slot));
			}
		}

		void declare_global(const variable_declaration &source, const std::string &scope)
		{
			if (!source.attributes.empty())
				fail(source, "global variable attributes are not supported");
			if (!source.initializer)
				fail(source, "global variables require an initializer");
			auto slot = at<hir_local_stmt>(source);
			slot->name = source.name;
			locate_variable(*slot, source.name_line, source.name_column, source.name, source_symbol_kind::global);
			slot->access = source.access_modifier;
			slot->qualified = source.is_const ? qualified_t::const_ : qualified_t::none_;
			if (source.is_thread_local)
				slot->qualified = slot->qualified | qualified_t::thread_local_;
			_namespace = scope;
			if (source.type)
				slot->type = type(*source.type, false);
			if (!_globals[_source_index].emplace(scope + source.name, slot.get()).second)
				fail(source, std::format("duplicate global variable '{}'", scope + source.name));
			_module->globals.push_back(slot);
			_global_definitions[_source_index].push_back({&source, std::move(slot), scope});
		}

		void initialize_source_globals(std::size_t index, std::vector<bool> &initialized, hir_block_stmt &body)
		{
			if (initialized[index])
				return;
			initialized[index] = true;
			const auto &source = _sources[index];
			for (const auto &node : source.program->nodes)
				if (const auto *import = dynamic_cast<const import_node *>(node.get()))
					if (const auto dependency = source.dependencies.find(import->alias); dependency != source.dependencies.end())
						initialize_source_globals(dependency->second, initialized, body);
			_source_index = index;
			for (const auto &[input, slot, scope] : _global_definitions[index])
			{
				_namespace = scope;
				slot->init_value = expression(*input->initializer, slot->type);
				if (!slot->type)
					slot->type = slot->init_value->result_type;
				if (slot->type->is_void())
					fail(*input, "cannot initialize a global variable with a void expression");
				record_variable_declaration(*slot, *slot->type);
				require_type(*input, slot->init_value->result_type, slot->type);
				body.statements.push_back(slot);
			}
		}

		void collect_exports()
		{
			for (const auto &[name, overloads] : _functions.front())
			{
				if (name.find(' ') != std::string::npos)
					continue; // Operators do not have an importable function name.
				for (auto *function : overloads)
					if (function->access == access_modifier_t::public_)
						_module->function_exports.emplace_back(name, function);
			}
			for (const auto &[name, slot] : _globals.front())
				if (slot->access == access_modifier_t::public_)
					_module->global_exports.emplace_back(name, slot);
			for (const auto &[name, entry] : _named_types.front())
				if (entry.access == access_modifier_t::public_)
				{
					if (entry.alias)
						_module->type_alias_exports.emplace_back(name, entry.type);
					else if (entry.type->kind == type_kind_t::enum_)
						_enum_types.at(entry.type.get())->is_exported = true;
					else if (entry.type->kind == type_kind_t::interface_)
						_interface_types.at(entry.type.get())->is_exported = true;
					else if (entry.type->kind == type_kind_t::class_)
						_class_types.at(entry.type.get())->is_exported = true;
				else if (entry.type->kind == type_kind_t::struct_)
					_struct_types.at(entry.type.get())->is_exported = true;
				}
		}

		hir_function *build_entry(hir_function *main)
		{
			const auto name = main ? "<entry>" : "<module initializer>";
			auto entry = std::make_shared<hir_function>(name);
			entry->set_fullname(name);
			entry->return_type = main ? main->return_type : _module->type_void;
			_function = entry.get();
			entry->body = std::make_shared<hir_block_stmt>();
			auto &body = *entry->body;
			if (main)
			{
				append_main_call(body, *_module->initializer);
				append_main_call(body, *main);
			}
			else
			{
				std::vector<bool> initialized(_sources.size());
				initialize_source_globals(0, initialized, body);
			}
			auto *result = entry.get();
			_module->add_function(std::move(entry));
			return result;
		}

		void append_main_call(hir_block_stmt &body, hir_function &main)
		{
			auto call = std::make_shared<hir_call_expr>();
			call->resolved_function = &main;
			call->result_type = main.is_async ? task_type_for(main.return_type) : main.return_type;
			std::shared_ptr<hir_expression> result = call;
			if (main.is_async)
			{
				auto await = std::make_shared<hir_unary_expr>();
				await->op = operator_t::await_;
				await->operand = std::move(call);
				await->result_type = main.return_type;
				result = std::move(await);
			}
			if (main.return_type->is_void())
			{
				auto invoke = std::make_shared<hir_expr_stmt>();
				invoke->expression = std::move(result);
				body.statements.push_back(std::move(invoke));
			}
			else
			{
				auto finish = std::make_shared<hir_return_stmt>();
				finish->value = std::move(result);
				body.statements.push_back(std::move(finish));
			}
		}

		std::shared_ptr<hir_function> declare_function(const function_declaration &source, const std::string &scope,
			const std::string &fullname, hir_node *owner = nullptr, const class_declaration *class_source = nullptr)
		{
			const auto *contract = dynamic_cast<hir_interface_decl *>(owner);
			const auto *object = dynamic_cast<hir_class_decl *>(owner);
			const bool abstract_method = source.qualifiers & qualified_t::abstract_;
			const auto binding = std::ranges::find(source.attributes, "extern", &attribute_node::name);
			const bool is_foreign = binding != source.attributes.end();
			if (source.is_generator && (owner || is_foreign ||
				(source.qualifiers != qualified_t::none_ && source.qualifiers != qualified_t::async_)))
				fail(source, "generator functions must be module functions with at most the async modifier");
			if (contract && (source.body || source.is_constructor ||
				(source.qualifiers != qualified_t::none_ && source.qualifiers != qualified_t::async_)
				|| source.access_modifier != access_modifier_t::public_))
				fail(source, "interface members must be public method signatures");
			if (abstract_method && (!object || !object->is_abstract || source.body ||
				(source.qualifiers & (qualified_t::static_ | qualified_t::final_))))
				fail(source, "abstract methods require an abstract class, no body and no static or final modifier");
			if (!contract && !abstract_method && !is_foreign && (!source.body || source.body->ast_type() != astnode_t::block_statement))
				fail(source, "function declarations must have a body");
			if (!source.attributes.empty() && !is_foreign)
				fail(source, "function attributes are not supported");
			if (is_foreign && (owner || source.body || source.is_constructor || source.qualifiers != qualified_t::none_))
				fail(source, "extern requires a module function signature without a body or modifiers");
			const bool overrides = source.qualifiers & qualified_t::override_;
			const bool virtual_method = source.qualifiers & qualified_t::virtual_;
			const bool static_method = source.qualifiers & qualified_t::static_;
			const bool async_function = source.qualifiers & qualified_t::async_;
			const auto method_modifiers = qualified_t::virtual_ | qualified_t::override_ | qualified_t::final_ |
				qualified_t::static_ | qualified_t::abstract_ | qualified_t::async_;
			const auto allowed_modifiers = source.is_constructor ? qualified_t::none_ : (owner ? method_modifiers : qualified_t::async_);
			if ((static_cast<std::uint32_t>(source.qualifiers) & ~static_cast<std::uint32_t>(allowed_modifiers))
				|| (overrides && virtual_method) || ((source.qualifiers & qualified_t::final_) && !overrides))
				fail(source, "this function modifier is not supported");
			if (static_method && (virtual_method || overrides))
				fail(source, "static methods cannot be virtual or override an instance method");
			auto function = std::make_shared<hir_function>(source.name);
			function->source_path = _sources[_source_index].program->path();
			function->set_location(source.line(), source.column());
			function->access = source.access_modifier;
			function->is_constructor = source.is_constructor;
			function->is_abstract = contract || abstract_method;
			function->qualified = source.qualifiers;
			function->is_virtual = virtual_method || overrides || abstract_method;
			function->is_override = overrides;
			function->is_static = static_method;
			function->is_async = async_function && !source.is_generator;
			function->is_external = is_foreign;
			if (owner)
			{
				function->parent = owner;
				if (!static_method)
				{
					function->receiver = at<hir_parameter>(source);
					function->receiver->name = "this";
					function->receiver->type = contract ? contract->type : object->type;
				}
			}
			_namespace = scope;
			function->return_type = type(*source.return_type, true);

			std::set<std::string> names;
			for (const auto &input : source.parameters)
			{
				if (!names.insert(input->name).second)
					fail(*input, std::format("duplicate parameter '{}'", input->name));
				auto parameter = at<hir_parameter>(*input);
				parameter->name = input->name;
				locate_variable(*parameter, input->name_line, input->name_column, input->name, source_symbol_kind::parameter);
				parameter->type = type(*input->type, false);
				record_variable_declaration(*parameter, *parameter->type);
				parameter->index = static_cast<std::uint32_t>(function->parameters.size()) + (function->receiver ? 1 : 0);
				function->parameters.push_back(std::move(parameter));
			}
			if (const auto *operation = dynamic_cast<const operator_declaration *>(&source))
				validate_operator(*operation, *function);
			if (is_foreign)
				bind_foreign(source, **binding, *function);
			auto qualified = (_source_index == 0 ? fullname : function->source_path + ":" + fullname) + "(";
			for (std::size_t i = 0; i < function->parameters.size(); ++i)
			{
				if (i)
					qualified += ",";
				qualified += function->parameters[i]->type->fullname;
			}
			function->set_fullname(qualified + ")");
			function->debug_name = fullname;
			function->name_line = source.name_line;
			function->name_column = source.name_column;
			if (source.is_generator)
			{
				if (function->return_type->is_void())
					fail(source, "generator function requires a non-void element type");
				auto body = std::make_shared<hir_function>(source.name + "<generator>");
				body->source_path = function->source_path;
				body->set_location(source.line(), source.column());
				body->set_fullname(function->fullname() + "<generator>");
				body->debug_name = fullname + "<generator>";
				body->parameters = function->parameters;
				body->yield_type = function->return_type;
				body->is_async = async_function;
				body->return_type = _module->type_void;
				function->return_type = generator_type_for(body->yield_type);
				function->generator_body = body.get();
				_definitions.push_back({&source, body.get(), _source_index, scope, nullptr, _type_bindings});
				_module->add_function(std::move(body));
			}
			else if (!function->is_abstract && !is_foreign)
				_definitions.push_back({&source, function.get(), _source_index, scope, class_source, _type_bindings});
			_module->add_function(function);
			return function;
		}

		void bind_foreign(const function_declaration &source, const attribute_node &external, hir_function &function)
		{
			for (const auto &attribute : source.attributes)
			{
				if (attribute.get() == &external)
					continue;
				if (attribute->name == "threaded" && !attribute->argument && !function.foreign_threaded)
				{
					function.foreign_threaded = true;
					continue;
				}
				if (attribute->name != "variadic" || function.foreign_fixed_arguments)
					fail(*attribute, "unsupported or duplicate extern function attribute");
				if (!attribute->argument && !function.parameters.empty() &&
					_sources[_source_index].foreign_libraries.contains("__c_header_library"))
				{
					function.foreign_fixed_arguments = static_cast<std::uint32_t>(function.parameters.size());
					function.foreign_infer_arguments = true;
					continue;
				}
				const auto *count = dynamic_cast<const integer_literal *>(attribute->argument.get());
				if (!count || count->value <= 0 || static_cast<std::uint64_t>(count->value) > function.parameters.size())
					fail(*attribute, "variadic requires the number of fixed arguments, from 1 to the parameter count");
				function.foreign_fixed_arguments = static_cast<std::uint32_t>(count->value);
			}
			const auto *binding = dynamic_cast<const string_literal *>(external.argument.get());
			if (!binding || binding->value.find('\0') != std::string::npos)
				fail(source, "extern requires a string in the form 'library.symbol'");
			const auto dot = binding->value.find('.');
			if (dot == std::string::npos || dot == 0 || dot + 1 == binding->value.size())
				fail(source, "extern requires a string in the form 'library.symbol'");
			const auto alias = binding->value.substr(0, dot);
			const auto &libraries = _sources[_source_index].foreign_libraries;
			const auto library = libraries.find(alias);
			if (library == libraries.end())
				fail(source, std::format("unknown native library alias '{}'", alias));
			const auto compatible = [](const auto &type) { return type->is_base() && foreign_scalar(type->base_type); };
			const auto c_structure = [](const auto &type) {
				std::size_t remaining = max_foreign_layout_nodes;
				const auto check = [&](auto &&self, const hir_type &field, std::size_t depth) -> bool {
					if (remaining == 0 || depth > max_inheritance_depth)
						return false;
					--remaining;
					if (field.is_base())
						return foreign_struct_field(field.base_type);
					return field.kind == type_kind_t::struct_ && !field.element_types.empty() &&
						std::ranges::all_of(field.element_types,
							[&](const auto &nested) { return self(self, *nested, depth + 1); });
				};
				return type->kind == type_kind_t::struct_ && check(check, *type, 0);
			};
			const auto callback = [&](const auto &type) {
				if (type->kind != type_kind_t::function_)
					return false;
				const auto &result = type->return_type;
				return (result->is_void() || c_structure(result) ||
					(compatible(result) && result->base_type != basetype_t::string_)) &&
					std::ranges::all_of(type->param_types, [&](const auto &parameter) {
						return compatible(parameter) || c_structure(parameter);
					});
			};
			for (const auto &parameter : function.parameters)
			{
				const auto &type = parameter->type;
				const bool byte_buffer = type->kind == type_kind_t::array_ && type->element_type->is_base() &&
					type->element_type->base_type == basetype_t::byte_;
				if (function.foreign_threaded && callback(type))
					fail(source, "threaded extern calls require retained C callback pointers");
				if (!compatible(type) && !byte_buffer && !c_structure(type) && !callback(type))
					fail(source, "extern parameters require C-compatible scalar types, byte[] buffers, C structs or synchronous callbacks");
			}
			if (!function.return_type->is_void() && !compatible(function.return_type) && !c_structure(function.return_type))
				fail(source, "extern results require void, a C-compatible scalar type or a struct of C numeric fields");
			function.foreign_static = library->second.is_static;
			function.foreign_library = library->second.name;
			function.foreign_symbol = binding->value.substr(dot + 1);
		}

		static std::string_view operator_name(operator_t op, std::size_t arity)
		{
			if (arity == 1 || arity == 2)
			{
				if (op == operator_t::add_) return "operator +";
				if (op == operator_t::sub_) return "operator -";
			}
			if (arity == 1)
			{
				if (op == operator_t::not_) return "operator !";
				if (op == operator_t::bitnot_) return "operator ~";
			}
			if (arity != 2)
				return {};
			switch (op)
			{
			case operator_t::mul_: return "operator *";
			case operator_t::div_: return "operator /";
			case operator_t::mod_: return "operator %";
			case operator_t::bitand_: return "operator &";
			case operator_t::bitor_: return "operator |";
			case operator_t::bitxor_: return "operator ^";
			case operator_t::sleft_: return "operator <<";
			case operator_t::sright_: return "operator >>";
			case operator_t::equal_: return "operator ==";
			case operator_t::notequal_: return "operator !=";
			case operator_t::less_: return "operator <";
			case operator_t::lessequal_: return "operator <=";
			case operator_t::gre_: return "operator >";
			case operator_t::greequal_: return "operator >=";
			default: return {};
			}
		}

		void validate_operator(const operator_declaration &source, const hir_function &function)
		{
			if (operator_name(source.operator_kind, function.parameters.size() + (function.receiver ? 1 : 0)).empty())
				fail(source, "operator cannot be overloaded with this parameter count");
			if (function.return_type->is_void())
				fail(source, "an operator must return a value");
			switch (source.operator_kind)
			{
			case operator_t::equal_: case operator_t::notequal_:
			case operator_t::less_: case operator_t::lessequal_:
			case operator_t::gre_: case operator_t::greequal_: case operator_t::not_:
				require_type(source, function.return_type, _module->type_bool);
				break;
			default: break;
			}
			if (!function.receiver && std::none_of(function.parameters.begin(), function.parameters.end(), [](const auto &argument)
				{ return object_reference(argument->type) || argument->type->kind == type_kind_t::enum_; }))
				fail(source, "a module operator requires a class, interface or enum parameter");
		}

		static void include_interface(std::vector<std::shared_ptr<hir_type>> &interfaces,
			const std::shared_ptr<hir_type> &contract)
		{
			if (std::find(interfaces.begin(), interfaces.end(), contract) == interfaces.end())
				interfaces.push_back(contract);
			for (const auto &ancestor : contract->interfaces)
				if (std::find(interfaces.begin(), interfaces.end(), ancestor) == interfaces.end())
					interfaces.push_back(ancestor);
		}

		void merge_interface_method(const ast_node &source, hir_interface_decl &contract,
			const std::shared_ptr<hir_function> &signature)
		{
			const auto inherited = std::find_if(contract.methods.begin(), contract.methods.end(),
				[&](const auto &other) { return other->name() == signature->name() && same_parameters(*other, *signature); });
			if (inherited == contract.methods.end())
				contract.methods.push_back(signature);
			else if ((*inherited)->return_type != signature->return_type)
				fail(source, std::format("conflicting return types for inherited interface method '{}.{}'",
					contract.fullname(), signature->name()));
			else if ((*inherited)->is_async != signature->is_async)
				fail(source, std::format("conflicting async modifiers for inherited interface method '{}.{}'",
					contract.fullname(), signature->name()));
			else if (signature->parent == &contract)
				*inherited = signature;
		}

		std::size_t aggregate_depth(const ast_node &source, const hir_type &input, std::size_t level)
		{
			const bool signature = input.kind == type_kind_t::function_ || input.kind == type_kind_t::task_ ||
				input.kind == type_kind_t::generator_;
			if (!signature && input.kind != type_kind_t::array_ && input.kind != type_kind_t::tuple_ &&
				input.kind != type_kind_t::struct_)
				return 0;
			if (level > max_inheritance_depth)
				fail(source, "aggregate nesting limit exceeded");
			const auto [entry, fresh] = _aggregate_depths.try_emplace(&input, 0);
			if (!fresh)
			{
				if (!entry->second)
					fail(source, "recursive struct value layout");
				return entry->second;
			}
			std::size_t depth = 1;
			const auto add = [&](const hir_type &type) {
				depth = std::max(depth, 1 + aggregate_depth(source, type, level + 1));
			};
			if (input.kind == type_kind_t::array_)
				add(*input.element_type);
			else if (input.kind == type_kind_t::struct_)
				for (const auto &field : _struct_types.at(&input)->fields)
					add(*field->type);
			else if (signature)
			{
				add(*input.return_type);
				for (const auto &parameter : input.param_types)
					add(*parameter);
			}
			else
				for (const auto &element : input.element_types)
					add(*element);
			if (depth > max_inheritance_depth)
				fail(source, "aggregate nesting limit exceeded");
			return entry->second = depth;
		}

		void complete_struct_layouts()
		{
			if (_struct_definitions.empty())
				return;
			for (const auto &definition : _struct_definitions)
			{
				const type_environment context(*this, definition.source_index, definition.scope, {});
				std::set<std::string_view> names;
				for (const auto &member : definition.source->variables)
				{
					if (!names.insert(member->name).second)
						fail(*member, "duplicate struct field '" + member->name + "'");
					auto field = at<hir_local_stmt>(*member);
					field->name = member->name;
					field->qualified = member->is_const ? qualified_t::const_ : qualified_t::none_;
					field->type = type(*member->type, false);
					definition.declaration->fields.push_back(std::move(field));
				}
			}
			_aggregate_depths.clear();
			for (const auto &definition : _struct_definitions)
			{
				const type_environment context(*this, definition.source_index, definition.scope, {});
				aggregate_depth(*definition.source, *definition.declaration->type, 1);
			}
			for (const auto &[name, value] : _module->types)
				aggregate_depth(*_sources.front().program, *value, 1);
			for (const auto &definition : _struct_definitions)
				for (const auto &field : definition.declaration->fields)
					definition.declaration->type->element_types.push_back(field->type);
		}

		void complete_type_layouts()
		{
			_building_layouts = true;
			try
			{
				while (_next_interface < _interface_definitions.size() || _next_class < _class_definitions.size())
				{
					while (_next_interface < _interface_definitions.size())
						declare_interface_members(_interface_definitions[_next_interface++]);
					if (_next_class < _class_definitions.size())
						declare_members(_class_definitions[_next_class++]);
				}
			}
			catch (const diagnostic_error &error)
			{
				// A failed layout cannot be reused by speculative overload resolution.
				throw source_diagnostic(error);
			}
			_building_layouts = false;
			check_template_bounds();
		}

		void declare_interface_members(interface_definition &definition, std::size_t visiting_depth = 1)
		{
			if (definition.complete)
				return;
			const type_environment context(*this, definition.source_index, definition.scope, definition.types);
			const auto &location = definition.source ? static_cast<const ast_node &>(*definition.source)
				: *_sources[definition.source_index].program;
			auto &contract = *definition.declaration;
			if (definition.visiting)
				fail(location, "cyclic interface inheritance");
			if (visiting_depth > max_inheritance_depth)
				fail(location, "interface inheritance depth exceeded");
			definition.visiting = true;
			definition.depth = 1;

			if (definition.imported)
			{
				for (const auto &base : definition.imported->bases)
					add_interface_base(location, definition, imported_type(location, base), visiting_depth);
				for (const auto &method : definition.imported->methods)
				{
					auto signature = imported_method(location, contract, contract.type, method);
					signature->is_abstract = true;
					merge_interface_method(location, contract, signature);
					contract.declared_methods.push_back(std::move(signature));
				}
				definition.visiting = false;
				definition.complete = true;
				return;
			}

			const auto &source = *definition.source;
			for (const auto &input : source.bases)
				add_interface_base(*input, definition, type(*input, false), visiting_depth);

			for (const auto &input : source.members)
			{
				const auto &method = static_cast<const function_declaration &>(*input);
				auto signature = declare_function(method, definition.scope,
					contract.fullname() + "." + method.name, &contract);
				if (std::any_of(contract.declared_methods.begin(), contract.declared_methods.end(),
					[&](const auto &other) { return other->name() == method.name && same_parameters(*other, *signature); }))
					fail(method, std::format("duplicate interface method signature '{}'", method.name));
				merge_interface_method(method, contract, signature);
				contract.declared_methods.push_back(std::move(signature));
			}
			definition.visiting = false;
			definition.complete = true;
		}

		void add_interface_base(const ast_node &source, interface_definition &definition,
			const std::shared_ptr<hir_type> &base, std::size_t visiting_depth)
		{
			auto &contract = *definition.declaration;
			if (base->kind != type_kind_t::interface_)
				fail(source, "an interface may only inherit other interfaces");
			if (std::find(contract.base_interfaces.begin(), contract.base_interfaces.end(), base) != contract.base_interfaces.end())
				fail(source, "duplicate base interface");
			const auto *base_contract = _interface_types.at(base.get());
			auto &base_definition = _interface_definitions[_interface_indices.at(base_contract)];
			declare_interface_members(base_definition, visiting_depth + 1);
			definition.depth = std::max(definition.depth, base_definition.depth + 1);
			if (definition.depth > max_inheritance_depth)
				fail(source, "interface inheritance depth exceeded");
			contract.base_interfaces.push_back(base);
			include_interface(contract.type->interfaces, base);
			for (const auto &signature : base_contract->methods)
				merge_interface_method(source, contract, signature);
		}

		std::shared_ptr<hir_function> imported_method(const ast_node &source, hir_node &owner,
			const std::shared_ptr<hir_type> &type, const module_method_contract &method)
		{
			auto function = std::make_shared<hir_function>(method.name);
			function->set_location(source.line(), source.column());
			function->set_fullname(std::format("{}.<method {}>", type->fullname, method.index));
			function->parent = &owner;
			function->is_imported_member = true;
			function->access = method.access();
			function->qualified = method.qualifiers();
			function->is_constructor = method.is_constructor();
			function->is_static = function->qualified & qualified_t::static_;
			function->is_async = function->qualified & qualified_t::async_;
			function->is_abstract = function->qualified & qualified_t::abstract_;
			function->is_override = function->qualified & qualified_t::override_;
			function->is_virtual = function->is_abstract || function->is_override || (function->qualified & qualified_t::virtual_);
			function->return_type = imported_type(source, method.signature.result);
			if (!function->is_static)
			{
				function->receiver = at<hir_parameter>(source);
				function->receiver->name = "this";
				function->receiver->type = type;
			}
			for (std::size_t i = function->receiver ? 1 : 0; i < method.signature.parameters.size(); ++i)
			{
				auto param = at<hir_parameter>(source);
				param->index = static_cast<std::uint32_t>(i);
				param->type = imported_type(source, method.signature.parameters[i]);
				function->parameters.push_back(std::move(param));
			}
			_module->add_function(function);
			return function;
		}

		void declare_members(class_definition &definition, std::size_t visiting_depth = 1)
		{
			if (definition.complete)
				return;
			const type_environment context(*this, definition.source_index, definition.scope, definition.types);
			const auto &location = definition.source ? static_cast<const ast_node &>(*definition.source)
				: *_sources[definition.source_index].program;
			auto &owner = *definition.declaration;
			if (definition.visiting)
				fail(location, "cyclic class inheritance");
			if (visiting_depth > max_inheritance_depth)
				fail(location, "class inheritance depth exceeded");
			definition.visiting = true;
			definition.depth = 1;
			if (definition.imported)
			{
				declare_imported_class_members(location, definition, visiting_depth);
				complete_class_members(location, owner);
				definition.visiting = false;
				definition.complete = true;
				return;
			}
			const auto &source = *definition.source;
			std::vector<std::shared_ptr<hir_type>> declared_interfaces;
			if (source.base_class)
			{
				auto base_type = type(*source.base_class, false);
				if (base_type->kind == type_kind_t::interface_)
					declared_interfaces.push_back(std::move(base_type));
				else
					add_class_base(*source.base_class, definition, base_type, visiting_depth);
			}
			for (const auto &contract : source.interfaces)
			{
				auto contract_type = type(*contract, false);
				if (contract_type->kind != type_kind_t::interface_)
					fail(*contract, "only interfaces may follow the first base type");
				if (std::find(declared_interfaces.begin(), declared_interfaces.end(), contract_type) != declared_interfaces.end())
					fail(*contract, "duplicate interface in class declaration");
				declared_interfaces.push_back(std::move(contract_type));
			}
			for (const auto &contract : declared_interfaces)
				add_class_interface(owner, contract);
			owner.type->interfaces = owner.interfaces;

			for (const auto &input : source.members)
			{
				if (const auto *field = dynamic_cast<const variable_declaration *>(input.get()))
				{
					if (!field->type || !field->attributes.empty())
						fail(*field, "fields require an explicit type and no attributes");
					if (field->is_thread_local)
						fail(*field, "thread_local is only allowed on module variables");
					if (field->is_const && !field->initializer)
						fail(*field, "a const field requires an initializer");
					if (std::any_of(owner.fields.begin(), owner.fields.end(), [&](const auto &other) { return other->name == field->name; }) ||
						std::any_of(owner.methods.begin(), owner.methods.end(), [&](const auto &other) { return other->name() == field->name; }))
						fail(*field, std::format("duplicate class member '{}'", field->name));
					auto declaration = at<hir_local_stmt>(*field);
					declaration->name = field->name;
					declaration->access = field->access_modifier;
					declaration->qualified = field->is_const ? qualified_t::const_ : qualified_t::none_;
					declaration->type = type(*field->type, false);
					declaration->declaring_class = &owner;
					owner.fields.push_back(std::move(declaration));
				}
				else if (const auto *method = dynamic_cast<const function_declaration *>(input.get()))
				{
					const auto member_name = method->is_constructor ? "<construct>" : method->name;
					auto lowered = declare_function(*method, definition.scope, owner.fullname() + "." + member_name, &owner, &source);
					if (method->is_constructor)
					{
						if (std::any_of(owner.constructors.begin(), owner.constructors.end(),
							[&](auto *other) { return same_parameters(*other, *lowered); }))
							fail(*method, "duplicate constructor signature");
						owner.constructors.push_back(lowered.get());
					}
					else
						add_method(*method, owner, std::move(lowered));
				}
				else
					fail(*input, "class members must be fields, methods or one constructor");
			}
			if (owner.constructors.empty())
			{
				auto ctor = std::make_shared<function_declaration>(source.line(), source.column());
				ctor->name = "construct";
				ctor->is_constructor = true;
				ctor->access_modifier = access_modifier_t::public_;
				ctor->return_type = std::make_shared<base_type>(basetype_t::void_, source.line(), source.column());
				ctor->body = std::make_shared<block_statement>(source.line(), source.column());
				definition.default_constructor = ctor;
				owner.constructors.push_back(
					declare_function(*ctor, definition.scope, owner.fullname() + ".<construct>", &owner, &source).get());
			}
			complete_class_members(source, owner);
			definition.visiting = false;
			definition.complete = true;
		}

		void add_class_base(const ast_node &source, class_definition &definition,
			const std::shared_ptr<hir_type> &type, std::size_t visiting_depth)
		{
			const auto *base = object_class(source, type);
			if (base->is_final)
				fail(source, "cannot inherit a final class");
			auto &base_definition = _class_definitions[_class_indices.at(base)];
			declare_members(base_definition, visiting_depth + 1);
			definition.depth = base_definition.depth + 1;
			if (definition.depth > max_inheritance_depth)
				fail(source, "class inheritance depth exceeded");
			auto &owner = *definition.declaration;
			owner.type->base_class = owner.base_class = type;
			owner.fields = base->fields;
			owner.methods = base->methods;
			owner.virtual_methods = base->virtual_methods;
			owner.interfaces = base->interfaces;
		}

		void add_class_interface(hir_class_decl &owner, const std::shared_ptr<hir_type> &contract)
		{
			declare_interface_members(_interface_definitions[_interface_indices.at(_interface_types.at(contract.get()))]);
			include_interface(owner.interfaces, contract);
		}

		void declare_imported_class_members(const ast_node &location, class_definition &definition, std::size_t visiting_depth)
		{
			auto &owner = *definition.declaration;
			const auto &contract = *definition.imported;
			for (const auto &base : contract.bases)
			{
				const auto type = imported_type(location, base);
				if (type->kind == type_kind_t::class_)
					add_class_base(location, definition, type, visiting_depth);
				else
					add_class_interface(owner, type);
			}
			owner.type->interfaces = owner.interfaces;
			for (const auto &field : contract.fields)
			{
				auto member = at<hir_local_stmt>(location);
				member->name = field.name;
				member->type = imported_type(location, field.type);
				member->access = field.access;
				member->qualified = field.is_mutable ? qualified_t::none_ : qualified_t::const_;
				member->declaring_class = &owner;
				owner.fields.push_back(std::move(member));
			}
			for (const auto &method : contract.methods)
			{
				auto member = imported_method(location, owner, owner.type, method);
				if (member->is_constructor)
					owner.constructors.push_back(member.get());
				else
					add_method(location, owner, std::move(member));
			}
		}

		void complete_class_members(const ast_node &source, hir_class_decl &owner)
		{
			if (!owner.is_abstract)
				for (auto *method : owner.virtual_methods)
					if (method->is_abstract)
						fail(source, std::format("class '{}' must implement abstract method '{}'",
							owner.fullname(), method->name()));

			for (const auto &contract_type : owner.interfaces)
			{
				const auto &contract = *_interface_types.at(contract_type.get());
				hir_interface_binding binding{contract_type, {}};
				for (const auto &signature : contract.declared_methods)
				{
					const auto implementation = std::find_if(owner.methods.begin(), owner.methods.end(),
						[&](const auto &method) { return method->name() == signature->name() && same_parameters(*method, *signature); });
					if (implementation == owner.methods.end() && owner.is_abstract)
					{
						binding.methods.push_back(signature.get());
						continue;
					}
					if (implementation == owner.methods.end() || (*implementation)->is_static ||
						(*implementation)->access != access_modifier_t::public_ ||
						!same_signature(**implementation, *signature))
						fail(source, std::format("class '{}' must implement public method '{}.{}' with a matching signature",
							owner.fullname(), contract.fullname(), signature->name()));
					binding.methods.push_back(implementation->get());
				}
				owner.interface_bindings.push_back(std::move(binding));
			}
		}

		static bool same_parameters(const hir_function &lhs, const hir_function &rhs)
		{
			return std::equal(lhs.parameters.begin(), lhs.parameters.end(), rhs.parameters.begin(), rhs.parameters.end(),
				[](const auto &a, const auto &b) { return a->type == b->type; });
		}

		static bool same_signature(const hir_function &lhs, const hir_function &rhs)
		{
			return lhs.is_async == rhs.is_async && lhs.return_type == rhs.return_type && same_parameters(lhs, rhs);
		}

		void add_method(const ast_node &source, hir_class_decl &owner, std::shared_ptr<hir_function> method)
		{
			if (std::any_of(owner.fields.begin(), owner.fields.end(), [&](const auto &field) { return field->name == method->name(); }))
				fail(source, std::format("duplicate class member '{}'", method->name()));
			const auto inherited = std::find_if(owner.methods.begin(), owner.methods.end(),
				[&](const auto &other) { return other->name() == method->name() && same_parameters(*other, *method); });
			if (inherited != owner.methods.end() && (*inherited)->parent == &owner)
				fail(source, std::format("duplicate method signature '{}'", method->name()));
			if (method->is_virtual && method->access == access_modifier_t::private_)
				fail(source, "virtual methods must be public or protected");
			if (method->is_override)
			{
				if (inherited == owner.methods.end() && std::any_of(owner.methods.begin(), owner.methods.end(),
					[&](const auto &other) { return other->name() == method->name() && other->is_virtual; }))
					fail(source, "override must match the inherited method's signature");
				if (inherited == owner.methods.end() || !(*inherited)->is_virtual)
					fail(source, "override requires an inherited virtual method");
				if ((*inherited)->qualified & qualified_t::final_)
					fail(source, "cannot override a final method");
				if (!same_signature(**inherited, *method))
					fail(source, "override must match the inherited method's signature");
				if ((*inherited)->access == access_modifier_t::public_ && method->access != access_modifier_t::public_)
					fail(source, "override cannot reduce method visibility");
				const auto slot = std::find(owner.virtual_methods.begin(), owner.virtual_methods.end(), inherited->get());
				*slot = method.get();
				*inherited = std::move(method);
				return;
			}
			if (inherited != owner.methods.end())
				fail(source, "redeclaring an inherited method requires override");
			if (method->is_virtual)
				owner.virtual_methods.push_back(method.get());
			owner.methods.push_back(std::move(method));
		}

		hir_function *select_entry(std::string_view requested) const
		{
			const auto &root = _functions.front();
			const definition *entry = nullptr;
			const definition *invalid_entry = nullptr;
			const auto top = root.find(requested.empty() ? "main" : std::string(requested));
			for (const auto &candidate : _definitions)
			{
				if (candidate.source_index != 0 || candidate.function->parent)
					continue;
				if (top == root.end() ? !requested.empty() || candidate.function->name() != "main" :
					std::find(top->second.begin(), top->second.end(), candidate.function) == top->second.end())
					continue;
				if (!candidate.function->parameters.empty() ||
					(candidate.function->return_type != _module->type_int32 && candidate.function->return_type != _module->type_void))
				{
					invalid_entry = &candidate;
					continue;
				}
				if (entry)
					fail(*candidate.source, requested.empty() ? "multiple namespace functions named main; add a top-level main"
						: std::format("multiple entry functions named '{}'", requested));
				entry = &candidate;
			}
			if (entry)
				return entry->function;
			if (invalid_entry)
				fail(*invalid_entry->source, "entry function must take no arguments and return int32 or void");
			throw std::runtime_error(std::format("{}: missing entry function '{}'", _module->path(), requested.empty() ? "main" : requested));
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

		template<typename T>
		const T *find_scoped(const std::string &name, const std::map<std::string, T> &local) const
		{
			auto scope = _namespace;
			for (;;)
			{
				if (const auto target = local.find(scope + name); target != local.end())
					return &target->second;
				if (scope.empty())
					break;
				scope.pop_back();
				const auto parent = scope.rfind('.');
				scope.resize(parent == std::string::npos ? 0 : parent + 1);
			}
			return nullptr;
		}

		template<typename T>
		std::pair<const T *, bool> find_name(const std::string &name,
			const std::vector<std::map<std::string, T>> &declarations) const
		{
			if (const auto *target = find_scoped(name, declarations[_source_index]))
				return {target, false};

			const auto dot = name.find('.');
			if (dot == std::string::npos)
				return {};
			const auto &dependencies = _sources[_source_index].dependencies;
			const auto dependency = dependencies.find(name.substr(0, dot));
			if (dependency == dependencies.end())
				return {};
			const auto &imported = declarations[dependency->second];
			const auto target = imported.find(name.substr(dot + 1));
			if (target == imported.end())
				return {};
			return {&target->second, true};
		}

		std::shared_ptr<hir_type> resolve_alias(const named_type &entry)
		{
			if (entry.type)
				return entry.type;
			const auto previous_source = std::exchange(_source_index, entry.source_index);
			const auto previous_scope = std::exchange(_namespace, entry.scope);
			if (entry.resolving)
				fail(*entry.alias, "cyclic type alias");
			if (_alias_depth >= 128)
				fail(*entry.alias, "type alias depth exceeded");
			entry.resolving = true;
			++_alias_depth;
			entry.type = type(*entry.alias->alias, true);
			--_alias_depth;
			entry.resolving = false;
			_source_index = previous_source;
			_namespace = previous_scope;
			return entry.type;
		}

		std::shared_ptr<hir_type> find_named_type(const ast_node &node, const std::string &name, const ast_node *reference = nullptr)
		{
			const auto [entry, imported] = find_name(name, _named_types);
			if (!entry)
			{
				const auto &types = _module_named_types[_source_index];
				if (const auto *type = find_scoped(name, types))
					return imported_type(node, *type);
				return {};
			}
			if (imported && entry->access != access_modifier_t::public_)
			{
				const auto kind = entry->alias ? "type alias" :
					entry->type->kind == type_kind_t::enum_ ? "enum" :
					entry->type->kind == type_kind_t::class_ ? "class" : "interface";
				fail(node, std::format("{} '{}' is private to its source module", kind, name));
			}
			const auto result = entry->alias ? resolve_alias(*entry) : entry->type;
			if (_symbols && reference && entry->symbol.line)
				record_symbol(*reference, entry->symbol, *result);
			return result;
		}

		overload_set find_functions(const ast_node &node, const std::string &name) const
		{
			const auto [entry, imported] = find_name(name, _functions);
			if (!entry)
			{
				const auto &binary = _module_functions[_source_index];
				if (const auto *function = find_scoped(name, binary))
					return *function;
				return {};
			}
			if (!imported)
				return *entry;
			overload_set visible;
			for (auto *function : *entry)
				if (function->access == access_modifier_t::public_)
					visible.push_back(function);
			if (visible.empty())
				fail(node, std::format("function '{}' is private to its source module", name));
			return visible;
		}

		std::string qualified_name(const ast_node &node)
		{
			if (const auto *name = dynamic_cast<const identifier_expression *>(&node))
				return lookup(name->name) ? std::string{} : name->name;
			if (const auto *member = dynamic_cast<const member_expression *>(&node))
			{
				auto owner = qualified_name(*member->object);
				if (!owner.empty())
					return owner + "." + member->member;
			}
			return {};
		}

		std::shared_ptr<hir_expression> variable_reference(const ast_node &source, const std::string &name,
			hir_node *declaration, const std::shared_ptr<hir_type> &type, bool is_mutable = true)
		{
			if (!type)
				fail(source, std::format("type of global variable '{}' is not yet known", name));
			if (_symbols)
				if (const auto *symbol = variable_symbol(declaration))
					record_symbol(source, *symbol, *type);
			auto node = at<hir_identifier_expr>(source);
			node->name = name;
			node->resolved = declaration;
			node->result_type = type;
			const auto *local = dynamic_cast<const hir_local_stmt *>(declaration);
			node->is_lvalue = is_mutable && (!local || !(local->qualified & qualified_t::const_));
			return node;
		}

		std::shared_ptr<hir_expression> global_reference(const ast_node &source, const std::string &name)
		{
			const auto [entry, imported] = find_name(name, _globals);
			if (!entry)
			{
				const auto &binary = _module_globals[_source_index];
				if (const auto *slot = find_scoped(name, binary))
					return variable_reference(source, name, *slot, (*slot)->type);
				return {};
			}
			auto *slot = *entry;
			if (imported && slot->access != access_modifier_t::public_)
				fail(source, std::format("global variable '{}' is private to its source module", name));
			return variable_reference(source, name, slot, slot->type);
		}

		hir_class_decl *current_class() const
		{
			return dynamic_cast<hir_class_decl *>(_function->parent);
		}

		void check_member_access(const ast_node &node, const hir_class_decl &owner, access_modifier_t access, std::string_view name)
		{
			if (access == access_modifier_t::public_ || current_class() == &owner)
				return;
			if (access == access_modifier_t::protected_ && current_class() && assignable(current_class()->type, owner.type))
				return;
			fail(node, std::format("member '{}.{}' is not accessible here", owner.fullname(), name));
		}

		std::shared_ptr<hir_this_expr> receiver(const ast_node &source)
		{
			if (!_function->receiver)
				fail(source, "'this' requires an instance method or constructor");
			auto node = at<hir_this_expr>(source);
			node->result_type = _function->receiver->type;
			node->resolved_class = _function->parent;
			return node;
		}

		std::shared_ptr<hir_member_expr> field_reference(const ast_node &source,
			std::shared_ptr<hir_expression> object, const hir_class_decl &owner, std::size_t index)
		{
			const auto &field = owner.fields[index];
			check_member_access(source, *field->declaring_class, field->access, field->name);
			auto node = at<hir_member_expr>(source);
			node->object = std::move(object);
			node->member_name = field->name;
			node->resolved_member = field.get();
			node->field_index = static_cast<std::uint32_t>(index);
			node->result_type = field->type;
			node->is_lvalue = !(field->qualified & qualified_t::const_);
			return node;
		}

		std::shared_ptr<hir_block_stmt> initialize_fields(const class_declaration &source)
		{
			auto body = at<hir_block_stmt>(source);
			const auto *owner = current_class();
			std::size_t index = owner->base_class ? _class_types.at(owner->base_class.get())->fields.size() : 0;
			for (const auto &member : source.members)
			{
				const auto *field = dynamic_cast<const variable_declaration *>(member.get());
				if (!field)
					continue;
				if (field->initializer)
				{
					auto assign = at<hir_assign_expr>(*field);
					assign->target = field_reference(*field, receiver(*field), *owner, index);
					assign->result_type = assign->target->result_type;
					assign->value = expression(*field->initializer, assign->result_type);
					require_type(*field->initializer, assign->value->result_type, assign->result_type);
					auto statement = at<hir_expr_stmt>(*field);
					statement->expression = std::move(assign);
					body->statements.push_back(std::move(statement));
				}
				++index;
			}
			return body;
		}

		std::shared_ptr<hir_block_stmt> constructor_body(const block_statement &source, hir_block_stmt &initializers)
		{
			auto result = at<hir_block_stmt>(source);
			const auto *owner = current_class();
			auto body = source.statements.begin();
			const auto *call = body != source.statements.end() ? dynamic_cast<const call_expression *>(body->get()) : nullptr;
			const auto *name = call ? dynamic_cast<const identifier_expression *>(call->callee.get()) : nullptr;
			const bool explicit_base = call && (call->callee->ast_type() == astnode_t::base_expression ||
				(name && name->name == "super"));
			if (owner->base_class)
			{
				const auto *base = _class_types.at(owner->base_class.get());
				const auto &site = explicit_base ? static_cast<const ast_node &>(*call) : static_cast<const ast_node &>(source);
				std::span<const std::shared_ptr<x::expression>> arguments;
				if (explicit_base)
					arguments = call->arguments;
				else if (std::none_of(base->constructors.begin(), base->constructors.end(),
					[](auto *ctor) { return ctor->parameters.empty(); }))
					fail(site, "base constructor requires an explicit first super(...) or base(...) call");
				auto selected = resolve_overload(site, base->fullname(), base->constructors, arguments);
				check_member_access(site, *base, selected.function->access, "construct");
				auto invoke = at<hir_call_expr>(site);
				invoke->receiver = receiver(site);
				invoke->direct_dispatch = true;
				invoke->resolved_function = selected.function;
				invoke->arguments = std::move(selected.arguments);
				invoke->result_type = _module->type_void;
				if (explicit_base)
					++body;
				auto statement = at<hir_expr_stmt>(site);
				statement->expression = std::move(invoke);
				result->statements.push_back(std::move(statement));
			}
			else if (explicit_base)
				fail(*call, "class has no base constructor");
			for (auto &initializer : initializers.statements)
				result->statements.push_back(std::move(initializer));
			for (; body != source.statements.end(); ++body)
				result->statements.push_back(statement(**body));
			return result;
		}

		std::shared_ptr<hir_block_stmt> block(const block_statement &source)
		{
			auto node = at<hir_block_stmt>(source);
			for (const auto &child : source.statements)
				node->statements.push_back(statement(*child));
			return node;
		}

		std::shared_ptr<hir_statement> loop_body(const ast_node &source, const ast_node &body, std::string_view label)
		{
			if (!label.empty() && std::ranges::find(_loop_labels, label) != _loop_labels.end())
				fail(source, "duplicate active loop label '" + std::string(label) + "'");
			_loop_labels.push_back(label);
			auto result = scoped_statement(body);
			_loop_labels.pop_back();
			return result;
		}

		void check_loop_label(const ast_node &source, std::string_view label)
		{
			if (!label.empty() && std::ranges::find(_loop_labels, label) == _loop_labels.end())
				fail(source, "unknown loop label '" + std::string(label) + "'");
		}

		std::shared_ptr<hir_statement> scoped_statement(const ast_node &source)
		{
			_scopes.emplace_back();
			auto result = statement(source);
			_scopes.pop_back();
			if (result->kind() == hirnode_t::stmt_defer)
			{
				auto scope = at<hir_block_stmt>(source);
				scope->statements.push_back(std::move(result));
				return scope;
			}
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
				locate_variable(*node, input.name_line, input.name_column, input.name, source_symbol_kind::local);
				node->qualified = input.is_const ? qualified_t::const_ : qualified_t::none_;
				if (input.type)
					node->type = type(*input.type, false);
				node->init_value = expression(*input.initializer, node->type);
				if (!node->type)
					node->type = node->init_value->result_type;
				if (node->type->is_void())
					fail(source, "cannot initialize a variable with a void expression");
				require_type(source, node->init_value->result_type, node->type);
				record_variable_declaration(*node, *node->type);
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
				node->label = input.label;
				node->body = loop_body(source, *input.body, input.label);
				return node;
			}
			case astnode_t::do_while_statement:
			{
				const auto &input = static_cast<const do_while_statement &>(source);
				auto node = at<hir_do_while_stmt>(source);
				node->label = input.label;
				node->body = loop_body(source, *input.body, input.label);
				node->condition = condition(*input.condition);
				return node;
			}
			case astnode_t::for_statement:
			{
				const auto &input = static_cast<const for_statement &>(source);
				auto node = at<hir_for_stmt>(source);
				node->label = input.label;
				_scopes.emplace_back();
				if (input.init)
					node->init = statement(*input.init);
				if (input.condition)
					node->condition = condition(*input.condition);
				if (input.increment)
					node->increment = expression(*input.increment);
				node->body = loop_body(source, *input.body, input.label);
				_scopes.pop_back();
				return node;
			}
			case astnode_t::break_statement:
			{
				auto node = at<hir_break_stmt>(source);
				node->label = static_cast<const break_statement &>(source).label;
				check_loop_label(source, node->label);
				if (_loop_labels.empty() && _switch_depth == 0)
					fail(source, "'break' requires a loop or switch");
				return node;
			}
			case astnode_t::switch_statement:
				return lower_switch(static_cast<const switch_statement &>(source));
			case astnode_t::foreach_statement:
				return lower_foreach(static_cast<const foreach_statement &>(source));
			case astnode_t::continue_statement:
			{
				auto node = at<hir_continue_stmt>(source);
				node->label = static_cast<const continue_statement &>(source).label;
				check_loop_label(source, node->label);
				if (_loop_labels.empty())
					fail(source, "'continue' requires a loop");
				return node;
			}
			case astnode_t::return_statement:
			{
				if (_in_defer)
					fail(source, "'return' cannot leave a defer block");
				if (_in_finally)
					fail(source, "'return' cannot leave a finally block");
				const auto &input = static_cast<const return_statement &>(source);
				auto node = at<hir_return_stmt>(source);
				if (input.expressions.size() > 1)
					node->value = tuple_value(input, input.expressions, _function->return_type);
				else if (!input.expressions.empty())
					node->value = expression(*input.expressions.front(), _function->return_type);
				if (node->value && node->value->result_type->is_void())
					fail(source, "cannot return a void expression");
				require_type(source, node->value ? node->value->result_type : _module->type_void, _function->return_type);
				return node;
			}
			case astnode_t::tuple_statement:
				return lower_tuple_assignment(static_cast<const tuple_statement &>(source));
			case astnode_t::yield_statement:
			{
				const auto &input = static_cast<const yield_statement &>(source);
				auto node = at<hir_yield_stmt>(source);
				if (_function->yield_type)
				{
					if (!input.expression && _function->is_async)
						return node;
					if (!input.expression || _in_finally || _in_defer)
						fail(source, "generator yield requires a value and must be outside a cleanup");
					node->value = expression(*input.expression, _function->yield_type);
					require_type(source, node->value->result_type, _function->yield_type);
				}
				else if (input.expression)
					fail(source, "task yield uses 'yield;' without a value");
				return node;
			}
			case astnode_t::defer_statement:
			{
				const auto &input = static_cast<const defer_statement &>(source);
				auto node = at<hir_defer_stmt>(source);
				auto loops = std::exchange(_loop_labels, {});
				const auto switches = std::exchange(_switch_depth, 0);
				const auto inside_defer = std::exchange(_in_defer, true);
				node->body = statement(*input.body);
				_in_defer = inside_defer;
				_switch_depth = switches;
				_loop_labels = std::move(loops);
				return node;
			}
			case astnode_t::throw_statement:
			{
				auto node = at<hir_throw_stmt>(source);
				const auto &input = static_cast<const throw_statement &>(source);
				if (!input.expression)
				{
					if (_catch_depth == 0)
						fail(source, "'throw;' requires a catch block");
				}
				else
				{
					node->exception = expression(*input.expression);
					if (node->exception->result_type->is_void())
						fail(source, "cannot throw a void expression");
				}
				return node;
			}
			case astnode_t::try_statement:
				return lower_try(static_cast<const try_statement &>(source));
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

		std::shared_ptr<hir_statement> lower_try(const try_statement &input)
		{
			if (input.catch_clauses.empty() && !input.finally_clause)
				fail(input, "'try' requires a catch or finally block");
			auto node = at<hir_try_stmt>(input);
			node->try_block = std::static_pointer_cast<hir_block_stmt>(statement(*input.body));
			bool exhaustive = false;
			std::set<const hir_type *> handled;
			for (const auto &clause : input.catch_clauses)
			{
				const auto &source = static_cast<const catch_statement &>(*clause);
				auto handler = at<hir_catch_stmt>(source);
				if (exhaustive)
					fail(source, "a catch-all must be the last catch block");
				_scopes.emplace_back();
				if (source.exception_type)
				{
					handler->exception_type = type(*source.exception_type, false);
					if (!handled.insert(handler->exception_type.get()).second)
						fail(source, "duplicate catch type");
				}
				else
				{
					if (!source.exception_var.empty())
						fail(source, "a catch variable requires a type");
					exhaustive = true;
				}
				handler->exception_name = source.exception_var;
				if (!handler->exception_name.empty())
					_scopes.back().emplace(handler->exception_name, binding{handler.get(), handler->exception_type});
				++_catch_depth;
				handler->body = block(static_cast<const block_statement &>(*source.body));
				--_catch_depth;
				_scopes.pop_back();
				node->catch_blocks.push_back(std::move(handler));
			}
			if (input.finally_clause)
			{
				const auto &source = static_cast<const finally_statement &>(*input.finally_clause);
				node->finally_block = at<hir_finally_stmt>(source);
				auto loops = std::exchange(_loop_labels, {});
				const auto switches = std::exchange(_switch_depth, 0);
				const auto inside_finally = std::exchange(_in_finally, true);
				node->finally_block->body = std::static_pointer_cast<hir_block_stmt>(statement(*source.body));
				_in_finally = inside_finally;
				_switch_depth = switches;
				_loop_labels = std::move(loops);
			}
			return node;
		}

		std::shared_ptr<hir_statement> lower_tuple_assignment(const tuple_statement &input)
		{
			auto node = at<hir_tuple_stmt>(input);
			std::vector<std::shared_ptr<hir_type>> types;
			for (const auto &target : input.elements)
			{
				auto value = expression(*target);
				if (!value->is_lvalue)
					fail(*target, "tuple assignment requires a mutable target");
				types.push_back(value->result_type);
				node->targets.push_back(std::move(value));
			}
			node->value = expression(*input.initializer, tuple_type_for(input, types));
			const auto &actual = node->value->result_type;
			if (actual->kind != type_kind_t::tuple_ || actual->element_types.size() != types.size())
				fail(input, "tuple assignment requires a value with the same number of elements");
			for (std::size_t i = 0; i < types.size(); ++i)
				require_type(*input.elements[i], actual->element_types[i], types[i]);
			return node;
		}

		template<typename T>
		std::shared_ptr<hir_expression> tuple_value(const ast_node &source,
			const std::vector<std::shared_ptr<T>> &elements, const std::shared_ptr<hir_type> &expected)
		{
			const bool contextual = expected && expected->kind == type_kind_t::tuple_;
			if (contextual && expected->element_types.size() != elements.size())
				fail(source, "tuple has the wrong number of elements");
			auto node = at<hir_tuple_expr>(source);
			std::vector<std::shared_ptr<hir_type>> types;
			for (std::size_t i = 0; i < elements.size(); ++i)
			{
				auto element = expression(*elements[i], contextual ? expected->element_types[i] : nullptr);
				if (element->result_type->is_void())
					fail(*elements[i], "a tuple element cannot be void");
				if (contextual)
					require_type(*elements[i], element->result_type, expected->element_types[i]);
				types.push_back(element->result_type);
				node->elements.push_back(std::move(element));
			}
			node->result_type = contextual ? expected : tuple_type_for(source, types);
			return node;
		}

		std::shared_ptr<hir_expression> construct_struct(const ast_node &source, const std::shared_ptr<hir_type> &type,
			const std::vector<std::shared_ptr<expression>> &arguments)
		{
			const auto &fields = _struct_types.at(type.get())->fields;
			check_argument_count(source, type->name, arguments.size(), fields.size());
			auto result = at<hir_tuple_expr>(source);
			result->result_type = type;
			for (std::size_t i = 0; i < fields.size(); ++i)
			{
				auto value = expression(*arguments[i], fields[i]->type);
				require_type(*arguments[i], value->result_type, fields[i]->type);
				result->elements.push_back(std::move(value));
			}
			return result;
		}

		std::shared_ptr<hir_foreach_stmt> lower_foreach(const foreach_statement &input)
		{
			auto node = at<hir_foreach_stmt>(input);
			node->label = input.label;
			std::shared_ptr<hir_type> element;
			if (input.range_end)
			{
				if (is_integer_literal(*input.collection) && !is_integer_literal(*input.range_end))
				{
					node->range_end = expression(*input.range_end);
					node->iterable = expression(*input.collection, node->range_end->result_type);
				}
				else
				{
					node->iterable = expression(*input.collection);
					node->range_end = expression(*input.range_end, node->iterable->result_type);
				}
				element = node->iterable->result_type;
				if (!element->is_integer() || !node->range_end->result_type->is_integer())
					fail(input, "range bounds must be integers");
				require_type(input, node->range_end->result_type, element);
				node->range_inclusive = input.range_inclusive;
			}
			else
			{
				node->iterable = expression(*input.collection);
				const auto &collection = node->iterable->result_type;
				if (collection->kind == type_kind_t::array_)
					element = collection->element_type;
				else if (collection->kind == type_kind_t::generator_)
					element = collection->return_type;
				else
					fail(*input.collection, "foreach requires an array, integer range or generator");
			}
			if (!input.index.empty() && input.index == input.iterator)
				fail(input, "foreach value and index require different names");

			_scopes.emplace_back();
			node->value_variable = at<hir_local_stmt>(input);
			node->value_variable->name = input.iterator;
			node->value_variable->type = element;
			_scopes.back().emplace(input.iterator, binding{node->value_variable.get(), node->value_variable->type});
			if (!input.index.empty())
			{
				node->index_variable = at<hir_local_stmt>(input);
				node->index_variable->name = input.index;
				node->index_variable->type = _module->type_int32;
				_scopes.back().emplace(input.index, binding{node->index_variable.get(), _module->type_int32});
			}
			node->body = loop_body(input, *input.body, input.label);
			_scopes.pop_back();
			return node;
		}

		std::shared_ptr<hir_switch_stmt> lower_switch(const switch_statement &input)
		{
			auto node = at<hir_switch_stmt>(input);
			node->condition = expression(*input.expression);
			const auto &type = node->condition->result_type;
			if (!type->is_integer() && type != _module->type_bool &&
				type != _module->type_string && type->kind != type_kind_t::enum_)
				fail(*input.expression, "switch requires an integer, bool, string or an enum");

			std::set<decltype(hir_literal_expr::value)> labels;
			++_switch_depth;
			for (const auto &branch : input.cases)
			{
				if (branch->values.empty())
				{
					if (node->default_case)
						fail(*branch, "duplicate default branch in switch");
					_scopes.emplace_back();
					node->default_case = block(*branch->body);
					_scopes.pop_back();
					continue;
				}

				auto item = at<hir_case_stmt>(*branch);
				for (const auto &label : branch->values)
				{
					auto value = expression(*label, type);
					require_type(*label, value->result_type, type);
					const auto *literal = dynamic_cast<const hir_literal_expr *>(value.get());
					if (!literal)
						fail(*label, "case label requires a literal or enum member");
					if (!labels.insert(literal->value).second)
						fail(*label, "duplicate case value in switch");
					item->values.push_back(std::move(value));
				}
				_scopes.emplace_back();
				item->body = block(*branch->body);
				_scopes.pop_back();
				node->cases.push_back(std::move(item));
			}
			--_switch_depth;
			return node;
		}

		static std::optional<std::uint64_t> integer_magnitude(const ast_node &node)
		{
			if (const auto *literal = dynamic_cast<const integer_literal *>(&node))
				return static_cast<std::uint64_t>(literal->value);
			if (const auto *literal = dynamic_cast<const unsigned_literal *>(&node))
				return literal->value;
			return {};
		}

		static bool is_integer_literal(const ast_node &node)
		{
			if (integer_magnitude(node))
				return true;
			const auto *unary = dynamic_cast<const unary_expression *>(&node);
			return unary && (unary->op == operator_t::add_ || unary->op == operator_t::sub_) &&
				integer_magnitude(*unary->operand).has_value();
		}

		static bool is_floating_literal(const ast_node &node)
		{
			if (node.ast_type() == astnode_t::floating_literal)
				return true;
			const auto *unary = dynamic_cast<const unary_expression *>(&node);
			return unary && (unary->op == operator_t::add_ || unary->op == operator_t::sub_) &&
				unary->operand->ast_type() == astnode_t::floating_literal;
		}

		static bool is_numeric(const std::shared_ptr<hir_type> &type)
		{
			return type && (type->is_integer() || type->is_floating());
		}

		std::shared_ptr<hir_literal_expr> floating(const ast_node &node, double value,
			const std::shared_ptr<hir_type> &expected)
		{
			auto type = expected && expected->is_floating() ? expected : _module->type_float64;
			const auto &format = *floating_format_of(type->base_type);
			const auto rounded = round_floating(format, value);
			if (!rounded)
				fail(node, std::format("floating-point literal is out of range for {}", format.name));
			auto result = at<hir_literal_expr>(node);
			result->value = *rounded;
			result->literal_type = format.type;
			result->result_type = std::move(type);
			return result;
		}

		std::shared_ptr<hir_literal_expr> integer(const ast_node &node, std::uint64_t magnitude, bool negative,
			const std::shared_ptr<hir_type> &expected)
		{
			if (expected && expected->is_floating())
				return floating(node, integer_to_floating(*floating_format_of(expected->base_type), magnitude, negative), expected);
			auto type = expected && expected->is_integer() ? expected : _module->type_int32;
			const auto &format = *integer_format_of(type->base_type);
			if (magnitude > format.max_magnitude(negative) || (negative && !format.is_signed))
				fail(node, std::format("integer literal is out of range for {}", format.name));
			auto result = at<hir_literal_expr>(node);
			if (format.is_signed)
				result->value = std::bit_cast<std::int64_t>(negative ? std::uint64_t{0} - magnitude : magnitude);
			else
				result->value = magnitude;
			result->literal_type = format.type;
			result->result_type = std::move(type);
			return result;
		}

		void check_argument_count(const ast_node &source, std::string_view name, std::size_t actual, std::size_t expected)
		{
			if (actual != expected)
				fail(source, std::format("'{}' expects {} argument(s), got {}", name, expected, actual));
		}

		std::shared_ptr<hir_type> standard_hir_type(const ast_node &source, standard_type type)
		{
			switch (type)
			{
			case standard_type::void_: return _module->type_void;
			case standard_type::bool_: return _module->type_bool;
			case standard_type::int32_: return _module->type_int32;
			case standard_type::int64_: return _module->find_type("int64");
			case standard_type::float64_: return _module->type_float64;
			case standard_type::string_: return _module->type_string;
			case standard_type::object_: return _module->type_object;
			case standard_type::cptr_: return _module->find_type("cptr");
			case standard_type::bytes: return array_type_for(source, _module->find_type("byte"));
			case standard_type::strings: return array_type_for(source, _module->type_string);
			case standard_type::datagram: return tuple_type_for(source, {
				array_type_for(source, _module->find_type("byte")), _module->type_string, _module->type_int32});
			case standard_type::http_response: return tuple_type_for(source, {
				_module->type_int32, array_type_for(source, _module->type_string),
				array_type_for(source, _module->find_type("byte"))});
			case standard_type::process_capture:
			{
				const auto bytes = array_type_for(source, _module->find_type("byte"));
				return tuple_type_for(source, {_module->type_int32, bytes, bytes});
			}
			case standard_type::gc_statistics:
				return tuple_type_for(source, std::vector(standard_gc_statistic_fields, _module->type_int64));
			case standard_type::signal: return task_type_for(_module->type_void);
			case standard_type::any_task: case standard_type::worker_function: case standard_type::worker_result: break;
			}
			throw std::logic_error("invalid standard library type");
		}

		struct resolved_overload
		{
			hir_function *function;
			std::vector<std::shared_ptr<hir_expression>> arguments;
			std::size_t contextual_literals = 0;
		};

		resolved_overload resolve_foreign_variadic(const ast_node &source, hir_function &declaration,
			std::span<const std::shared_ptr<x::expression>> arguments)
		{
			const auto fixed = declaration.parameters.size();
			if (arguments.size() < fixed || arguments.size() > 256)
				fail(source, std::format("C variadic function '{}' takes {} to 256 arguments",
					declaration.name(), fixed));

			resolved_overload result{&declaration, {}};
			result.arguments.reserve(arguments.size());
			for (std::size_t i = 0; i < fixed; ++i)
			{
				const auto &expected = declaration.parameters[i]->type;
				auto argument = expression(*arguments[i], expected);
				require_type(*arguments[i], argument->result_type, expected);
				result.arguments.push_back(std::move(argument));
			}
			if (arguments.size() == fixed)
				return result;

			auto key = declaration.fullname() + "<";
			for (std::size_t i = fixed; i < arguments.size(); ++i)
			{
				auto argument = expression(*arguments[i]);
				const auto &type = argument->result_type;
				if (!type->is_base() || !foreign_scalar(type->base_type))
					fail(*arguments[i], "C variadic arguments require C-compatible scalar types");
				if (i != fixed) key += ',';
				key += type->fullname;
				result.arguments.push_back(std::move(argument));
			}
			key += '>';
			auto [instance, inserted] = _foreign_variadic_instances.try_emplace(key, nullptr);
			if (inserted)
			{
				auto function = std::make_shared<hir_function>(declaration);
				function->foreign_infer_arguments = false;
				function->set_fullname(key);
				for (std::size_t i = fixed; i < arguments.size(); ++i)
				{
					auto parameter = at<hir_parameter>(*arguments[i]);
					parameter->name = "arg" + std::to_string(i);
					parameter->index = static_cast<std::uint32_t>(i);
					parameter->type = result.arguments[i]->result_type;
					function->parameters.push_back(std::move(parameter));
				}
				instance->second = function.get();
				_module->add_function(std::move(function));
			}
			result.function = instance->second;
			return result;
		}

		static bool more_specific(const hir_function &left, const hir_function &right)
		{
			bool strict = false;
			for (std::size_t i = 0; i < left.parameters.size(); ++i)
			{
				const auto &a = left.parameters[i]->type;
				const auto &b = right.parameters[i]->type;
				if (!assignable(a, b))
					return false;
				strict |= a != b;
			}
			return strict;
		}

		resolved_overload resolve_overload(const ast_node &source, std::string_view name, const overload_set &functions,
			std::span<const std::shared_ptr<x::expression>> arguments,
			std::span<const std::shared_ptr<hir_expression>> inferred_arguments = {}, bool optional_match = false)
		{
			if (!optional_match && functions.size() == 1 && functions.front()->foreign_infer_arguments)
				return resolve_foreign_variadic(source, *functions.front(), arguments);
			overload_set candidates;
			for (auto *function : functions)
				if (function->parameters.size() == arguments.size())
					candidates.push_back(function);
			if (!optional_match && functions.size() == 1)
				check_argument_count(source, name, arguments.size(), functions.front()->parameters.size());
			if (candidates.empty())
			{
				if (optional_match)
					return {};
				fail(source, std::format("no overload of '{}' takes {} argument(s)", name, arguments.size()));
			}
			if (!optional_match && candidates.size() == 1)
			{
				resolved_overload result{candidates.front(), {}};
				for (std::size_t i = 0; i < arguments.size(); ++i)
				{
					const auto &expected = result.function->parameters[i]->type;
					auto argument = expression(*arguments[i], expected);
					require_type(*arguments[i], argument->result_type, expected);
					result.arguments.push_back(std::move(argument));
				}
				return result;
			}

			// Context-dependent arguments such as null and [] are lowered once
			// for each distinct parameter type in the overload set.
			std::vector<std::shared_ptr<hir_expression>> inferred(arguments.size());
			std::vector<std::map<const hir_type *, std::shared_ptr<hir_expression>>> contextual(arguments.size());
			for (std::size_t i = 0; i < arguments.size(); ++i)
			{
				if (optional_match)
					inferred[i] = inferred_arguments[i];
				else
				{
					try { inferred[i] = expression(*arguments[i]); }
					catch (const diagnostic_error &) {}
				}
			}

			std::vector<resolved_overload> matches;
			for (auto *function : candidates)
			{
				resolved_overload possible{function, {}};
				for (std::size_t i = 0; i < arguments.size(); ++i)
				{
					const auto &expected = function->parameters[i]->type;
					auto argument = inferred[i];
					const bool contextual_number = (is_numeric(expected) && is_integer_literal(*arguments[i])) ||
						(expected->is_floating() && is_floating_literal(*arguments[i]));
					if (!argument || (contextual_number && !assignable(argument->result_type, expected)))
					{
						auto [entry, inserted] = contextual[i].try_emplace(expected.get());
						if (inserted)
						{
							try { entry->second = expression(*arguments[i], expected); }
							catch (const diagnostic_error &) {}
						}
						argument = entry->second;
						if (contextual_number)
							++possible.contextual_literals;
					}
					if (!argument || !assignable(argument->result_type, expected))
						break;
					possible.arguments.push_back(std::move(argument));
				}
				if (possible.arguments.size() == arguments.size())
					matches.push_back(std::move(possible));
			}
			if (matches.empty())
			{
				if (optional_match)
					return {};
				fail(source, std::format("no matching overload for '{}'", name));
			}
			for (auto &match : matches)
			{
				if (std::all_of(matches.begin(), matches.end(), [&](const auto &other)
					{
						return &match == &other || match.contextual_literals < other.contextual_literals ||
							(match.contextual_literals == other.contextual_literals && more_specific(*match.function, *other.function));
					}))
					return std::move(match);
			}
			fail(source, std::format("ambiguous overload for '{}'", name));
		}

		void set_call_target(hir_call_expr &call, resolved_overload selected)
		{
			call.resolved_function = selected.function;
			call.result_type = selected.function->is_async
				? task_type_for(selected.function->return_type) : selected.function->return_type;
			call.arguments = std::move(selected.arguments);
		}

		std::shared_ptr<hir_expression> lower_custom_operator(const ast_node &source, operator_t operation,
			std::span<const std::shared_ptr<x::expression>> arguments, std::span<std::shared_ptr<hir_expression>> inferred)
		{
			const auto symbol = operator_name(operation, arguments.size());
			if (symbol.empty())
				return {};
			const std::string name(symbol);
			overload_set methods;
			if (const auto object = _class_types.find(inferred.front()->result_type.get()); object != _class_types.end())
				for (const auto &method : object->second->methods)
					if (method->name() == name && method->parameters.size() == arguments.size() - 1)
						methods.push_back(method.get());

			auto functions = find_functions(source, name);
			std::set<std::size_t> searched;
			for (const auto &[alias, index] : _sources[_source_index].dependencies)
			{
				if (!searched.insert(index).second)
					continue;
				if (const auto imported = _functions[index].find(name); imported != _functions[index].end())
					for (auto *function : imported->second)
						if (function->access == access_modifier_t::public_)
							functions.push_back(function);
			}
			std::erase_if(functions, [&](auto *function) {
				return function->parameters.size() != arguments.size() ||
					!assignable(inferred.front()->result_type, function->parameters.front()->type);
			});
			if (methods.empty() && functions.empty())
				return {};
			for (std::size_t i = 1; i < arguments.size(); ++i)
			{
				if (inferred[i])
					continue;
				try { inferred[i] = expression(*arguments[i]); }
				catch (const diagnostic_error &) {}
			}
			auto match = resolve_overload(source, name, methods, arguments.subspan(1), inferred.subspan(1), true);
			if (match.function)
			{
				const auto *owner = static_cast<const hir_class_decl *>(match.function->parent);
				check_member_access(source, *owner, match.function->access, name);
				auto call = at<hir_call_expr>(source);
				call->receiver = inferred.front();
				set_call_target(*call, std::move(match));
				return call;
			}
			match = resolve_overload(source, name, functions, arguments, inferred, true);
			if (!match.function)
				return {};
			auto call = at<hir_call_expr>(source);
			set_call_target(*call, std::move(match));
			return call;
		}

		std::shared_ptr<hir_new_expr> construct(const ast_node &source, hir_class_decl &owner,
			const std::vector<std::shared_ptr<x::expression>> &arguments)
		{
			if (owner.is_abstract)
				fail(source, std::format("cannot instantiate abstract class '{}'", owner.fullname()));
			auto selected = resolve_overload(source, owner.fullname(), owner.constructors, arguments);
			check_member_access(source, owner, selected.function->access, "construct");
			auto node = at<hir_new_expr>(source);
			node->target_type = owner.type;
			node->result_type = owner.type;
			node->constructor = selected.function;
			node->arguments = std::move(selected.arguments);
			return node;
		}

		std::shared_ptr<hir_expression> function_value(const ast_node &source, const std::string &name,
			const std::shared_ptr<hir_type> &expected)
		{
			const auto functions = find_functions(source, name);
			if (functions.empty())
				return {};
			hir_function *selected = nullptr;
			std::shared_ptr<hir_type> signature;
			for (auto *function : functions)
			{
				std::vector<std::shared_ptr<hir_type>> parameters;
				for (const auto &parameter : function->parameters)
					parameters.push_back(parameter->type);
				auto candidate = function_type_for(function->return_type, parameters);
				if (expected && expected->kind == type_kind_t::function_ && candidate != expected)
					continue;
				if (selected)
					fail(source, std::format("function value '{}' requires an unambiguous signature", name));
				selected = function;
				signature = std::move(candidate);
			}
			if (!selected)
				fail(source, std::format("no overload of '{}' matches the function type", name));
			if (selected->is_async)
				fail(source, "use a closure to pass an async function as a value");
			record_reference(source, *selected);
			auto node = at<hir_closure_expr>(source);
			node->target = selected;
			node->result_type = std::move(signature);
			return node;
		}

		std::shared_ptr<hir_expression> lower_closure(const closure_expression &source)
		{
			const auto site = std::pair<const hir_function *, const closure_expression *>{_function, &source};
			if (const auto cached = _closures.find(site); cached != _closures.end())
				return cached->second;
			auto node = at<hir_closure_expr>(source);
			auto function = std::make_shared<hir_function>("<closure>");
			function->set_fullname(std::format("<closure {}>", ++_closure_count));
			function->debug_name = _function->debug_name.empty() ? "<closure>" : _function->debug_name + ".<closure>";
			function->set_location(source.line(), source.column());
			function->source_path = _sources[_source_index].program->path();
			function->return_type = type(*source.return_type, true);
			function->parent = _function->parent;

			std::map<std::string, binding> bindings;
			auto bind_parameter = [&](const ast_node &site, const std::string &name,
				const std::shared_ptr<hir_type> &type, bool is_mutable) {
				auto parameter = at<hir_parameter>(site);
				parameter->name = name;
				parameter->type = type;
				if (const auto *declared = dynamic_cast<const parameter_node *>(&site))
				{
					locate_variable(*parameter, declared->name_line, declared->name_column, declared->name, source_symbol_kind::parameter);
					record_variable_declaration(*parameter, *parameter->type);
				}
				parameter->index = static_cast<std::uint32_t>(function->parameters.size());
				if (!bindings.emplace(name, binding{parameter.get(), type, is_mutable}).second)
					fail(site, std::format("duplicate closure binding '{}'", name));
				function->parameters.push_back(std::move(parameter));
			};
			for (const auto &[name, line, column] : source.capture_list)
			{
				const auto *variable = lookup(name);
				if (!variable)
					fail(source, std::format("unknown local capture '{}'", name));
				node->captures.push_back(variable_reference(source, name, variable->node, variable->type, variable->is_mutable));
				bind_parameter(source, name, variable->type, false);
				if (_symbols)
					if (const auto *symbol = variable_symbol(variable->node))
					{
						identifier_expression capture(line, column);
						record_symbol(capture, *symbol, *variable->type);
						const auto &parameter = function->parameters.back();
						_variable_sources.insert_or_assign(parameter.get(), located_variable{parameter, *symbol});
					}
			}
			std::vector<std::shared_ptr<hir_type>> parameters;
			for (const auto &param : source.parameters)
			{
				auto declared = type(*param->type, false);
				bind_parameter(*param, param->name, declared, true);
				parameters.push_back(std::move(declared));
			}
			node->result_type = function_type_for(function->return_type, parameters);

			auto saved_scopes = std::exchange(_scopes, {});
			auto *saved_function = std::exchange(_function, function.get());
			auto loops = std::exchange(_loop_labels, {});
			const auto switches = std::exchange(_switch_depth, 0);
			const auto catches = std::exchange(_catch_depth, 0);
			const auto inside_defer = std::exchange(_in_defer, false);
			const auto inside_finally = std::exchange(_in_finally, false);
			const auto restore = [&] {
				_scopes = std::move(saved_scopes);
				_function = saved_function;
				_loop_labels = std::move(loops);
				_switch_depth = switches;
				_catch_depth = catches;
				_in_defer = inside_defer;
				_in_finally = inside_finally;
			};
			try
			{
				_scopes.push_back(std::move(bindings));
				function->body = block(static_cast<const block_statement &>(*source.body));
			}
			catch (...)
			{
				restore();
				throw;
			}
			restore();
			node->target = function.get();
			_module->add_function(std::move(function));
			_closures.emplace(site, node);
			return node;
		}

		std::shared_ptr<hir_expression> indirect_call(const call_expression &input, std::shared_ptr<hir_expression> callee)
		{
			const auto &type = callee->result_type;
			if (type->kind != type_kind_t::function_)
				fail(*input.callee, "expression cannot be called");
			check_argument_count(input, "function value", input.arguments.size(), type->param_types.size());
			auto node = at<hir_call_expr>(input);
			node->indirect = true;
			node->result_type = type->return_type;
			for (std::size_t i = 0; i < input.arguments.size(); ++i)
			{
				const auto &expected = type->param_types[i];
				auto argument = expression(*input.arguments[i], expected);
				require_type(*input.arguments[i], argument->result_type, expected);
				node->arguments.push_back(std::move(argument));
			}
			node->callee = std::move(callee);
			return node;
		}

		hir_function *instantiate_function(const ast_node &site, const function_template &generic, type_bindings bindings)
		{
			std::vector<const hir_type *> key;
			for (const auto &parameter : generic.parameters)
				key.push_back(bindings.at(parameter).get());
			if (const auto existing = generic.instances.find(key); existing != generic.instances.end())
				return existing->second;
			if (_specialization_count >= 4096)
				fail(site, "template specialization limit exceeded");

			const auto instance_name = std::format("{}{}<{}>", generic.scope, generic.source->name, ++_specialization_count);
			queue_template_bounds(site, generic.declaration(), generic.source_index, generic.scope, bindings);
			hir_function *function;
			{
				const type_environment context(*this, generic.source_index, generic.scope, std::move(bindings));
				function = declare_function(*generic.source->function, generic.scope, instance_name).get();
				generic.instances.emplace(std::move(key), function);
			}
			check_template_bounds();
			return function;
		}

		hir_function *specialize_function(const call_expression &input, const std::string &name)
		{
			const auto [generic, imported] = find_name(name, _function_templates);
			if (!generic)
				fail(input, std::format("unknown function template '{}'", name));
			if (imported && generic->source->access_modifier != access_modifier_t::public_)
				fail(input, std::format("function template '{}' is private to its source module", name));
			if (input.type_arguments.size() != generic->parameters.size())
				fail(input, std::format("function template '{}' expects {} type argument(s)", name, generic->parameters.size()));

			type_bindings bindings;
			for (std::size_t i = 0; i < input.type_arguments.size(); ++i)
				bindings.emplace(generic->parameters[i], type(*input.type_arguments[i], false));
			return instantiate_function(input, *generic, std::move(bindings));
		}

		void infer_type_arguments(const type_node &pattern, const std::shared_ptr<hir_type> &actual,
			type_bindings &bindings, std::string &conflict)
		{
			if (!actual || actual->is_void() || !conflict.empty())
				return;
			if (const auto *name = dynamic_cast<const identifier_type *>(&pattern))
			{
				if (const auto entry = bindings.find(name->name); entry != bindings.end())
				{
					if (!entry->second)
						entry->second = actual;
					else if (entry->second != actual)
						conflict = name->name;
				}
				return;
			}
			if (const auto *array = dynamic_cast<const array_type *>(&pattern))
			{
				if (actual->kind == type_kind_t::array_)
					infer_type_arguments(*array->element_type, actual->element_type, bindings, conflict);
				return;
			}
			if (const auto *tuple = dynamic_cast<const tuple_type *>(&pattern))
			{
				if (actual->kind == type_kind_t::tuple_ && tuple->element_types.size() == actual->element_types.size())
					for (std::size_t i = 0; i < tuple->element_types.size(); ++i)
						infer_type_arguments(*tuple->element_types[i], actual->element_types[i], bindings, conflict);
				return;
			}
			if (const auto *function = dynamic_cast<const function_type *>(&pattern))
			{
				if (actual->kind == type_kind_t::function_ && function->parameter_types.size() == actual->param_types.size())
				{
					for (std::size_t i = 0; i < function->parameter_types.size(); ++i)
						infer_type_arguments(*function->parameter_types[i], actual->param_types[i], bindings, conflict);
					infer_type_arguments(*function->return_type, actual->return_type, bindings, conflict);
				}
				return;
			}
			std::string name;
			if (const auto *applied = template_application(pattern, name))
			{
				const bool coroutine = (name == "task" && actual->kind == type_kind_t::task_) ||
					(name == "generator" && actual->kind == type_kind_t::generator_);
				if (coroutine && applied->type_arguments.size() == 1)
				{
					infer_type_arguments(*applied->type_arguments.front(), actual->return_type, bindings, conflict);
					return;
				}
				const auto *generic = find_name(name, _type_templates).first;
				const auto infer_nominal = [&](const std::shared_ptr<hir_type> &candidate) {
					const auto specialization = _type_specializations.find(candidate.get());
					if (specialization == _type_specializations.end() || specialization->second.definition != generic)
						return;
					const auto &arguments = specialization->second.arguments;
					if (arguments.size() == applied->type_arguments.size())
						for (std::size_t i = 0; i < arguments.size(); ++i)
							infer_type_arguments(*applied->type_arguments[i], arguments[i], bindings, conflict);
				};
				for (auto candidate = actual; candidate; candidate = candidate->base_class)
					infer_nominal(candidate);
				for (const auto &contract : actual->interfaces)
					infer_nominal(contract);
			}
		}

		hir_function *infer_function(const call_expression &input, const std::string &name,
			const function_template &generic, std::span<const std::shared_ptr<hir_expression>> arguments,
			const std::shared_ptr<hir_type> &expected)
		{
			const auto &source = *generic.source->function;
			auto expected_result = expected;
			if (source.is_generator || (source.qualifiers & qualified_t::async_))
			{
				const auto kind = source.is_generator ? type_kind_t::generator_ : type_kind_t::task_;
				expected_result = expected && expected->kind == kind ? expected->return_type : nullptr;
			}
			check_argument_count(input, name, input.arguments.size(), source.parameters.size());
			type_bindings types;
			for (const auto &name : generic.parameters)
				types.emplace(name, nullptr);
			std::string conflict;
			{
				const type_environment context(*this, generic.source_index, generic.scope, {});
				for (std::size_t i = 0; i < arguments.size(); ++i)
					if (arguments[i])
						infer_type_arguments(*source.parameters[i]->type, arguments[i]->result_type, types, conflict);
				if (conflict.empty() && expected_result &&
					std::any_of(types.begin(), types.end(), [](const auto &entry) { return !entry.second; }))
				{
					auto from_result = types;
					for (auto &[name, binding] : from_result)
						binding.reset();
					infer_type_arguments(*source.return_type, expected_result, from_result, conflict);
					for (auto &[name, binding] : types)
						if (!binding)
							binding = from_result.at(name);
				}
			}
			if (!conflict.empty())
				fail(input, std::format("conflicting deductions for template parameter '{}' in '{}'", conflict, name));
			for (const auto &[parameter, argument] : types)
				if (!argument)
					fail(input, std::format("cannot infer type argument '{}' for '{}'", parameter, name));
			return instantiate_function(input, generic, std::move(types));
		}

		void record_reference(const ast_node &site, const hir_function &target) const
		{
			if (!_references || target.source_path.empty() || target.name_line == 0)
				return;
			if (const auto *member = dynamic_cast<const member_expression *>(&site))
				_references(_sources[_source_index].program->path(), member->name_line, member->name_column, target);
			else if (dynamic_cast<const identifier_expression *>(&site))
				_references(_sources[_source_index].program->path(), site.line(), site.column(), target);
		}

		std::shared_ptr<hir_expression> lower_call(const call_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			auto result = lower_call_expression(input, expected);
			if (_references)
				if (const auto *call = dynamic_cast<const hir_call_expr *>(result.get()); call && call->resolved_function)
					record_reference(*input.callee, *call->resolved_function);
			return result;
		}

		std::shared_ptr<hir_expression> lower_call_expression(const call_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			const auto name = qualified_name(*input.callee);
			auto node = at<hir_call_expr>(input);
			if (!input.type_arguments.empty())
			{
				if (find_name(name, _function_templates).first)
				{
					auto *target = specialize_function(input, name);
					set_call_target(*node, resolve_overload(input, name, {target}, input.arguments));
					return node;
				}
				if (find_name(name, _type_templates).first)
				{
					const auto target = specialize_type(input, name, input.type_arguments);
					if (target->kind == type_kind_t::interface_)
						fail(input, "cannot instantiate an interface");
					return construct(input, *_class_types.at(target.get()), input.arguments);
				}
				fail(input, std::format("unknown template '{}'", name));
			}
			const auto *member = dynamic_cast<const member_expression *>(input.callee.get());
			if (!name.empty())
			{
				const auto functions = find_functions(input, name);
				const auto [generic, imported] = find_name(name, _function_templates);
				if (!functions.empty() && (!generic || (imported && generic->source->access_modifier != access_modifier_t::public_)))
				{
					set_call_target(*node, resolve_overload(input, name, functions, input.arguments));
					return node;
				}
				if (generic)
				{
					if (imported && generic->source->access_modifier != access_modifier_t::public_)
						fail(input, std::format("function template '{}' is private to its source module", name));
					std::vector<std::shared_ptr<hir_expression>> arguments(input.arguments.size());
					for (std::size_t i = 0; i < input.arguments.size(); ++i)
					{
						try { arguments[i] = expression(*input.arguments[i]); }
						catch (const diagnostic_error &) {}
					}
					if (!functions.empty())
					{
						auto selected = resolve_overload(input, name, functions, input.arguments, arguments, true);
						if (selected.function)
						{
							set_call_target(*node, std::move(selected));
							return node;
						}
					}
					auto *target = infer_function(input, name, *generic, arguments, expected);
					set_call_target(*node, resolve_overload(input, name, {target}, input.arguments));
					return node;
				}
				if (auto value = global_reference(*input.callee, name))
					return indirect_call(input, std::move(value));
				if (const auto target = find_named_type(input, name, input.callee.get()))
				{
					if (target->kind == type_kind_t::class_)
						return construct(input, *_class_types.at(target.get()), input.arguments);
					if (target->kind == type_kind_t::struct_)
						return construct_struct(input, target, input.arguments);
					if (target->kind == type_kind_t::interface_)
						fail(input, "cannot instantiate an interface");
				}
				if (member)
				{
					const auto class_name = qualified_name(*member->object);
					const auto target = find_named_type(*member, class_name, member->object.get());
					if (target && target->kind == type_kind_t::class_)
					{
						const auto *owner = _class_types.at(target.get());
						set_call_target(*node, resolve_method(*member, owner->type, owner->methods, input.arguments, true));
						return node;
					}
				}
			}
			if (name == typeof_name)
			{
				check_argument_count(input, name, input.arguments.size(), 1);
				auto value = at<hir_typeof_expr>(input);
				value->target_expr = expression(*input.arguments.front(), _module->type_object);
				if (value->target_expr->result_type->is_void())
					fail(input, "typeof requires a value");
				value->result_type = _module->type_string;
				return value;
			}
			if (name == array_length_name)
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
			const auto builtin_dot = name.find('.');
			const auto builtin_alias = name.substr(0, builtin_dot);
			const bool task_cancel = builtin_dot != std::string::npos && name.substr(builtin_dot + 1) == "cancel" &&
				_async_aliases[_source_index].contains(builtin_alias);
			if (task_cancel || (builtin_dot != std::string::npos && _standard_aliases[_source_index].contains(builtin_alias)))
			{
				const auto symbol = task_cancel ? std::string_view("cancelTask") : std::string_view(name).substr(builtin_dot + 1);
				const auto builtin = std::ranges::find(standard_functions, symbol, &standard_signature::name);
				if (builtin == std::end(standard_functions))
					fail(input, "unknown standard library intrinsic '" + std::string(symbol) + "'");
				const auto arguments = builtin->arguments();
				check_argument_count(input, name, input.arguments.size(), arguments.size());
				for (std::size_t i = 0; i < arguments.size(); ++i)
				{
					const auto kind = arguments[i];
					const auto expected = kind == standard_type::any_task || kind == standard_type::worker_function
						? nullptr : standard_hir_type(input, kind);
					auto argument = expression(*input.arguments[i], expected);
					if (expected)
						require_type(*input.arguments[i], argument->result_type, expected);
					else if (kind == standard_type::any_task && argument->result_type->kind != type_kind_t::task_)
						fail(*input.arguments[i], "expected a task");
					else if (kind == standard_type::worker_function &&
						(argument->result_type->kind != type_kind_t::function_ || !argument->result_type->param_types.empty()))
						fail(*input.arguments[i], "parallel operation must be a zero-argument function value");
					node->arguments.push_back(std::move(argument));
				}
				auto callee = at<hir_identifier_expr>(*input.callee);
				callee->fullname = std::string(standard_intrinsic_prefix) + std::string(symbol);
				node->callee = std::move(callee);
				node->result_type = builtin->result == standard_type::worker_result
					? node->arguments.front()->result_type->return_type : standard_hir_type(input, builtin->result);
				if (builtin->asynchronous)
					node->result_type = task_type_for(node->result_type);
				return node;
			}
			if (const auto dot = name.find('.'); dot != std::string::npos &&
				_async_aliases[_source_index].contains(name.substr(0, dot)))
			{
				const auto symbol = std::string_view(name).substr(dot + 1);
				if (symbol == "sleep" || symbol == "readText" || symbol == "writeText")
				{
					const bool is_timer = symbol == "sleep";
					const bool is_write = symbol == "writeText";
					const auto &parameter = is_timer ? _module->type_int32 : _module->type_string;
					check_argument_count(input, name, input.arguments.size(), is_write ? 2 : 1);
					for (const auto &source : input.arguments)
					{
						auto argument = expression(*source, parameter);
						require_type(*source, argument->result_type, parameter);
						node->arguments.push_back(std::move(argument));
					}
					auto callee = at<hir_identifier_expr>(*input.callee);
					callee->fullname = is_timer ? sleep_name : is_write ? write_text_name : read_text_name;
					node->callee = std::move(callee);
					node->result_type = task_type_for(is_timer || is_write ? _module->type_void : _module->type_string);
					return node;
				}
			}
			if (member)
			{
				const auto dot = name.find('.');
				const auto owner_name = name.substr(0, dot);
				if (dot != std::string::npos && _sources[_source_index].binary_libraries.contains(owner_name) &&
					!find_name(owner_name, _globals).first)
					fail(input, std::format("unknown library function '{}'", name));
				node->receiver = expression(*member->object);
				node->direct_dispatch = member->object->ast_type() == astnode_t::base_expression;
				const auto &type = node->receiver->result_type;
				const auto contract = _interface_types.find(type.get());
				auto *owner = contract == _interface_types.end() ? object_class(*member->object, type) : nullptr;
				const auto &methods = owner ? owner->methods : contract->second->methods;
				if (owner && std::none_of(methods.begin(), methods.end(),
					[&](const auto &method) { return method->name() == member->member; }))
					for (std::size_t i = 0; i < owner->fields.size(); ++i)
						if (owner->fields[i]->name == member->member &&
							owner->fields[i]->type->kind == type_kind_t::function_)
							return indirect_call(input, field_reference(*member, std::move(node->receiver), *owner, i));
				set_call_target(*node, resolve_method(*member, type, methods, input.arguments, false));
				if (node->direct_dispatch && node->resolved_function->is_abstract)
					fail(*member, "cannot call an abstract method through 'base'");
				return node;
			}
			if (name.empty())
				return indirect_call(input, expression(*input.callee));
			fail(input, std::format("unknown function '{}'", name));
		}

		resolved_overload resolve_method(const member_expression &source, const std::shared_ptr<hir_type> &type,
			const std::vector<std::shared_ptr<hir_function>> &methods,
			std::span<const std::shared_ptr<x::expression>> arguments, bool static_call)
		{
			bool has_name = false;
			overload_set candidates;
			for (const auto &method : methods)
			{
				if (method->name() != source.member)
					continue;
				has_name = true;
				if (method->is_static == static_call)
					candidates.push_back(method.get());
			}
			if (!has_name)
				fail(source, std::format("type '{}' has no method '{}'", type->name, source.member));
			if (candidates.empty())
				fail(source, static_call ? "instance method requires an object receiver" : "static method must be called on a class name");
			auto selected = resolve_overload(source, source.member, candidates, arguments);
			if (const auto *owner = dynamic_cast<const hir_class_decl *>(selected.function->parent))
				check_member_access(source, *owner, selected.function->access, selected.function->name());
			return selected;
		}

		hir_class_decl *object_class(const ast_node &source, const std::shared_ptr<hir_type> &type)
		{
			const auto owner = _class_types.find(type.get());
			if (owner == _class_types.end())
				fail(source, "instance members require a class value");
			return owner->second;
		}

		hir_match_pattern lower_pattern(const ast_node &source, const match_pattern &input, const std::shared_ptr<hir_type> &type)
		{
			hir_match_pattern pattern;
			if (!input.binding.empty())
			{
				pattern.binding = at<hir_local_stmt>(source);
				pattern.binding->name = input.binding;
				pattern.binding->type = type;
				pattern.binding->qualified = qualified_t::const_;
				if (!_scopes.back().emplace(input.binding, binding{pattern.binding.get(), type, false}).second)
					fail(source, "duplicate pattern binding '" + input.binding + "'");
			}
			else if (input.value)
			{
				pattern.value = expression(*input.value, type);
				require_type(*input.value, pattern.value->result_type, type);
				if (!dynamic_cast<const hir_literal_expr *>(pattern.value.get()))
					fail(*input.value, "match pattern requires a literal or enum member");
				if (input.range_end)
				{
					if (!type->is_integer())
						fail(*input.value, "range patterns require integers");
					pattern.range_end = expression(*input.range_end, type);
					require_type(*input.range_end, pattern.range_end->result_type, type);
					if (!dynamic_cast<const hir_literal_expr *>(pattern.range_end.get()))
						fail(*input.range_end, "range pattern bounds must be integer literals");
					pattern.range_inclusive = input.range_inclusive;
				}
			}
			else if (!input.elements.empty())
			{
				if (type->kind != type_kind_t::tuple_ || type->element_types.size() != input.elements.size())
					fail(source, "tuple pattern requires a tuple with the same number of elements");
				for (std::size_t index = 0; index < input.elements.size(); ++index)
					pattern.elements.push_back(lower_pattern(source, input.elements[index], type->element_types[index]));
			}
			return pattern;
		}

		static bool irrefutable(const hir_match_pattern &pattern)
		{
			return !pattern.value && std::ranges::all_of(pattern.elements, irrefutable);
		}

		std::shared_ptr<hir_expression> lower_match(const match_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			auto result = at<hir_match_expr>(input);
			result->subject = expression(*input.subject);
			const auto &subject_type = result->subject->result_type;
			if (subject_type->is_void())
				fail(*input.subject, "cannot match a void expression");
			bool exhaustive = false;
			for (const auto &arm : input.arms)
			{
				if (exhaustive)
					fail(*arm.result, "unreachable match arm");
				_scopes.emplace_back();
				auto pattern = lower_pattern(*arm.result, arm.pattern, subject_type);
				auto guard = arm.guard ? condition(*arm.guard) : nullptr;
				auto value = expression(*arm.result, result->result_type ? result->result_type : expected);
				if (value->result_type->is_void())
					fail(*arm.result, "match arm must produce a value");
				if (!result->result_type)
					result->result_type = value->result_type;
				require_type(*arm.result, value->result_type, result->result_type);
				exhaustive = !guard && irrefutable(pattern);
				result->arms.push_back({std::move(pattern), std::move(guard), std::move(value)});
				_scopes.pop_back();
			}
			if (!exhaustive)
				fail(input, "match requires a final unguarded pattern that covers all remaining values");
			return result;
		}

		std::shared_ptr<hir_expression> interpolate(const interpolation_expression &input, std::size_t first, std::size_t last)
		{
			if (first == last)
			{
				auto empty = at<hir_literal_expr>(input);
				empty->result_type = _module->type_string;
				empty->literal_type = basetype_t::string_;
				empty->value = std::string{};
				return empty;
			}
			if (last - first == 1)
			{
				const auto &part = *input.parts[first];
				auto value = expression(part);
				const auto &type = value->result_type;
				if (type == _module->type_string)
					return value;
				if (!is_numeric(type) && type != _module->type_bool && type->kind != type_kind_t::enum_)
					fail(part, "interpolation requires a string, bool, number or enum");
				auto converted = at<hir_cast_expr>(part);
				converted->mode = cast_mode::stringify_;
				converted->target_type = converted->result_type = _module->type_string;
				converted->operand = std::move(value);
				return converted;
			}
			const auto middle = first + (last - first) / 2;
			auto combined = at<hir_binary_expr>(input);
			combined->op = operator_t::add_;
			combined->result_type = _module->type_string;
			combined->left = interpolate(input, first, middle);
			combined->right = interpolate(input, middle, last);
			return combined;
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
			case astnode_t::integer_literal: case astnode_t::unsigned_literal:
				return integer(source, *integer_magnitude(source), false, expected);
			case astnode_t::floating_literal:
				return floating(source, static_cast<const floating_literal &>(source).value, expected);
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
			case astnode_t::interpolation_expression:
			{
				const auto &input = static_cast<const interpolation_expression &>(source);
				return interpolate(input, 0, input.parts.size());
			}
			case astnode_t::match_expression:
				return lower_match(static_cast<const match_expression &>(source), expected);
			case astnode_t::identifier_expression:
			{
				const auto &input = static_cast<const identifier_expression &>(source);
				if (const auto *variable = lookup(input.name))
					return variable_reference(source, input.name, variable->node, variable->type, variable->is_mutable);
				if (auto global = global_reference(source, input.name))
					return global;
				if (auto function = function_value(source, input.name, expected))
					return function;
				fail(source, std::format("unknown variable '{}'", input.name));
			}
			case astnode_t::array_expression:
				return array_literal(static_cast<const array_expression &>(source), expected);
			case astnode_t::tuple_expression:
				return tuple_value(source, static_cast<const tuple_expression &>(source).elements, expected);
			case astnode_t::closure_expression:
				return lower_closure(static_cast<const closure_expression &>(source));
			case astnode_t::member_expression:
			{
				const auto &input = static_cast<const member_expression &>(source);
				if (const auto fullname = qualified_name(input); !fullname.empty())
				{
					if (auto global = global_reference(source, fullname))
						return global;
					if (auto function = function_value(source, fullname, expected))
						return function;
				}
				const auto name = qualified_name(*input.object);
				const auto target = find_named_type(input, name, input.object.get());
				if (target && target->kind == type_kind_t::enum_)
				{
					const auto *enumeration = _enum_types.at(target.get());
					const auto member = enumeration->values.find(input.member);
					if (member == enumeration->values.end())
						fail(input, std::format("enum '{}' has no member '{}'", name, input.member));
					auto node = at<hir_literal_expr>(input);
					node->value = std::int64_t{member->second};
					node->result_type = enumeration->type;
					return node;
				}
				auto object = expression(*input.object);
				if (object->result_type->kind == type_kind_t::struct_)
				{
					const auto *record = _struct_types.at(object->result_type.get());
					for (std::size_t i = 0; i < record->fields.size(); ++i)
					{
						const auto &member = record->fields[i];
						if (member->name != input.member)
							continue;
						auto field = at<hir_member_expr>(input);
						field->is_lvalue = object->is_lvalue && !(member->qualified & qualified_t::const_);
						field->object = std::move(object);
						field->member_name = member->name;
						field->field_index = static_cast<std::uint32_t>(i);
						field->result_type = member->type;
						return field;
					}
					fail(input, std::format("struct '{}' has no field '{}'", record->fullname(), input.member));
				}
				if (dynamic_object(object->result_type))
				{
					auto field = at<hir_member_expr>(input);
					field->object = std::move(object);
					field->member_name = input.member;
					field->result_type = _module->type_object;
					field->is_dynamic = true;
					field->is_lvalue = true;
					return field;
				}
				const auto *owner = object_class(*input.object, object->result_type);
				for (std::size_t i = 0; i < owner->fields.size(); ++i)
					if (owner->fields[i]->name == input.member)
						return field_reference(input, std::move(object), *owner, i);
				fail(input, std::format("class '{}' has no field '{}'", owner->fullname(), input.member));
			}
			case astnode_t::this_expression:
				return receiver(source);
			case astnode_t::base_expression:
			{
				const auto *owner = current_class();
				if (!_function->receiver || !owner || !owner->base_class)
					fail(source, "'base' requires a derived instance method or constructor");
				auto node = at<hir_base_expr>(source);
				node->result_type = owner->base_class;
				node->resolved_base_class = _class_types.at(owner->base_class.get());
				return node;
			}
			case astnode_t::null_expression:
			{
				if (!object_reference(expected) && !dynamic_object(expected) && expected != _module->find_type("cptr"))
					fail(source, "'null' requires an expected object, class or interface type, or cptr");
				auto node = at<hir_null_expr>(source);
				node->result_type = expected;
				return node;
			}
			case astnode_t::cast_expression:
			{
				const auto &input = static_cast<const cast_expression &>(source);
				auto node = at<hir_cast_expr>(input);
				node->mode = input.mode;
				node->target_type = type(*input.target_type, false);
				node->operand = expression(*input.operand, node->target_type);
				const auto from = node->operand->result_type;
				const auto to = node->target_type;
				const bool reference_types = object_reference(from) && object_reference(to);
				const bool dynamic_types = dynamic_object(from) || dynamic_object(to);
				const bool numeric_types = is_numeric(from) && is_numeric(to);
				if (from->is_void())
					fail(input, "cannot cast or test a void expression");
				if (input.mode != cast_mode::checked_ && !reference_types && !dynamic_types)
					fail(input, "'is' and 'as' require class or interface types");
				if (input.mode == cast_mode::nullable_ && !object_reference(to) && !dynamic_object(to))
					fail(input, "'as' requires a nullable object, class or interface target");
				if (!reference_types && !dynamic_types && !numeric_types && !((from == _module->type_int32 && to->kind == type_kind_t::enum_) ||
					(from->kind == type_kind_t::enum_ && to == _module->type_int32)))
					fail(input, "casts require numeric types, object references or a conversion between int32 and an enum");
				node->result_type = input.mode == cast_mode::test_ ? _module->type_bool : to;
				return node;
			}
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
				if (node->target_type->kind == type_kind_t::class_)
					return construct(input, *object_class(input, node->target_type), input.arguments);
				if (node->target_type->kind == type_kind_t::struct_)
					return construct_struct(input, node->target_type, input.arguments);
				if (node->target_type->kind == type_kind_t::interface_)
					fail(source, "cannot instantiate an interface");
				if (node->target_type->kind != type_kind_t::array_ || input.arguments.size() != 1)
					fail(input, "allocate an array with new T[](length)");
				node->is_array = true;
				node->array_size = expression(*input.arguments.front());
				require_type(*input.arguments.front(), node->array_size->result_type, _module->type_int32);
				node->result_type = node->target_type;
				return node;
			}
			case astnode_t::binary_expression:
				return lower_binary(static_cast<const binary_expression &>(source), expected);
			case astnode_t::unary_expression:
				return lower_unary(static_cast<const unary_expression &>(source), expected);
			case astnode_t::assignment_expression:
			{
				const auto &input = static_cast<const assignment_expression &>(source);
				auto node = at<hir_assign_expr>(source);
				node->target = expression(*input.target);
				node->value = expression(*input.value, node->target->result_type);
				node->op = input.op;
				if (!node->target->is_lvalue)
					fail(source, "assignment target must be a mutable variable, field or array element");
				node->result_type = node->target->result_type;
				require_type(source, node->value->result_type, node->result_type);
				switch (input.op)
				{
				case operator_t::assign_: break;
				case operator_t::addassign_:
					if (node->result_type == _module->type_string)
						break;
					[[fallthrough]];
				case operator_t::subassign_: case operator_t::mulassign_:
				case operator_t::divassign_:
					if (!is_numeric(node->result_type))
						require_type(source, node->result_type, _module->type_int32);
					break;
				case operator_t::modassign_:
				case operator_t::andassign_: case operator_t::orassign_: case operator_t::xorassign_:
				case operator_t::sleftassign_: case operator_t::srightassign_:
					if (!node->result_type->is_integer())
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
				if (object_reference(expected) || dynamic_object(expected))
					node->result_type = expected;
				require_type(source, node->then_expr->result_type, node->result_type);
				if (node->result_type->is_void())
					fail(source, "conditional expressions must produce a value");
				require_type(source, node->else_expr->result_type, node->result_type);
				return node;
			}
			case astnode_t::call_expression:
				return lower_call(static_cast<const call_expression &>(source), expected);
			default:
				fail(source, "unsupported expression");
			}
		}

		std::shared_ptr<hir_expression> lower_unary(const unary_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			if (input.op == operator_t::await_ && _function && _function->yield_type && !_function->is_async)
				fail(input, "a generator cannot await a task");
			if (input.op == operator_t::sub_ || input.op == operator_t::add_)
				if (const auto magnitude = integer_magnitude(*input.operand))
					return integer(input, *magnitude, input.op == operator_t::sub_, expected);
			auto node = at<hir_unary_expr>(input);
			node->operand = expression(*input.operand,
				input.op == operator_t::await_ && expected ? task_type_for(expected) : expected);
			if (input.op == operator_t::await_)
			{
				if (node->operand->result_type->kind != type_kind_t::task_)
					fail(input, "'await' requires a task");
				node->op = input.op;
				node->result_type = node->operand->result_type->return_type;
				return node;
			}
			const std::array arguments{std::static_pointer_cast<x::expression>(input.operand)};
			std::array inferred{node->operand};
			if (auto custom = lower_custom_operator(input, input.op, arguments, inferred))
				return custom;
			node->op = input.op;
			node->is_prefix = input.is_prefix;
			switch (input.op)
			{
			case operator_t::not_: node->result_type = _module->type_bool; break;
			case operator_t::inc_: case operator_t::dec_:
				if (!node->operand->is_lvalue)
					fail(input, "increment or decrement requires a mutable variable, field or array element");
				[[fallthrough]];
			case operator_t::add_: case operator_t::sub_: case operator_t::bitnot_:
				node->result_type = node->operand->result_type;
				if (!is_numeric(node->result_type) || (input.op == operator_t::bitnot_ && !node->result_type->is_integer()))
					require_type(input, node->result_type, _module->type_int32);
				if (input.op == operator_t::sub_ && node->result_type->is_unsigned())
					fail(input, "unary '-' requires a signed integer");
				break;
			default:
				fail(input, "unsupported unary operator");
			}
			require_type(input, node->operand->result_type, node->result_type);
			return node;
		}

		std::shared_ptr<hir_expression> lower_binary(const binary_expression &input, const std::shared_ptr<hir_type> &expected)
		{
			auto node = at<hir_binary_expr>(input);
			if (input.left->ast_type() == astnode_t::null_expression)
			{
				node->right = expression(*input.right);
				node->left = expression(*input.left, node->right->result_type);
			}
			else
			{
				auto context = is_numeric(expected) ? expected : nullptr;
				if (!context && is_integer_literal(*input.left) && is_floating_literal(*input.right))
					context = _module->type_float64;
				if (!context && (is_integer_literal(*input.left) || is_floating_literal(*input.left)) &&
					!is_integer_literal(*input.right) && !is_floating_literal(*input.right))
				{
					try { node->right = expression(*input.right); }
					catch (const diagnostic_error &) {}
					if (node->right && is_numeric(node->right->result_type))
						context = node->right->result_type;
				}
				node->left = expression(*input.left, context);
				const std::array arguments{std::static_pointer_cast<x::expression>(input.left),
					std::static_pointer_cast<x::expression>(input.right)};
				std::array inferred{node->left, node->right};
				if (auto custom = lower_custom_operator(input, input.op, arguments, inferred))
					return custom;
				node->right = inferred[1] && !is_integer_literal(*input.right) && !is_floating_literal(*input.right) ? inferred[1]
					: expression(*input.right, node->left->result_type);
			}
			node->op = input.op;
			auto type = node->left->result_type;
			const bool equality = node->op == operator_t::equal_ || node->op == operator_t::notequal_;
			if (!equality || !assignable(type, node->right->result_type))
				require_type(input, node->right->result_type, type);
			switch (node->op)
			{
			case operator_t::add_:
				if (type == _module->type_string)
				{
					node->result_type = type;
					break;
				}
				[[fallthrough]];
			case operator_t::sub_: case operator_t::mul_:
			case operator_t::div_:
				if (!is_numeric(type))
					require_type(input, type, _module->type_int32);
				node->result_type = type;
				break;
			case operator_t::mod_:
			case operator_t::bitand_: case operator_t::bitor_: case operator_t::bitxor_:
			case operator_t::sleft_: case operator_t::sright_:
				if (!type->is_integer())
					require_type(input, type, _module->type_int32);
				node->result_type = type;
				break;
			case operator_t::less_: case operator_t::lessequal_: case operator_t::gre_: case operator_t::greequal_:
				if (!is_numeric(type))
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
		const function_reference_handler &_references;
		const symbol_reference_handler &_symbols;
		struct located_variable
		{
			std::weak_ptr<const hir_node> node;
			source_symbol symbol;
		};
		std::map<const hir_node *, located_variable> _variable_sources;
		std::map<const hir_type *, source_symbol> _type_sources;
		std::shared_ptr<hir_module> _module;
		std::vector<definition> _definitions;
		std::vector<std::map<std::string, overload_set>> _functions;
		std::vector<std::map<std::string, overload_set>> _module_functions;
		std::map<std::string, hir_function *> _foreign_variadic_instances;
		std::map<const module_type *, std::shared_ptr<hir_type>> _imported_types;
		std::filesystem::path _module_import_root;
		std::map<const module_type *, const module_object_contract *> _object_contracts;
		std::set<std::string> _import_paths;
		std::vector<std::map<std::string, named_type>> _named_types;
		std::vector<std::map<std::string, module_type_ref>> _module_named_types;
		std::vector<std::map<std::string, function_template>> _function_templates;
		std::vector<std::map<std::string, type_template>> _type_templates;
		std::map<const hir_type *, type_specialization> _type_specializations;
		std::deque<template_bounds> _pending_template_bounds;
		std::map<std::vector<const hir_type *>, std::shared_ptr<hir_type>> _tuple_types;
		std::map<std::vector<const hir_type *>, std::shared_ptr<hir_type>> _function_types;
		std::map<std::pair<const hir_function *, const closure_expression *>, std::shared_ptr<hir_expression>> _closures;
		std::map<const hir_type *, std::size_t> _aggregate_depths;
		std::map<const hir_type *, hir_struct_decl *> _struct_types;
		std::vector<struct_definition> _struct_definitions;
		std::vector<std::map<std::string, hir_local_stmt *>> _globals;
		std::vector<std::map<std::string, hir_local_stmt *>> _module_globals;
		std::vector<std::vector<global_definition>> _global_definitions;
		std::deque<class_definition> _class_definitions;
		std::deque<interface_definition> _interface_definitions;
		std::size_t _next_class = 0;
		std::size_t _next_interface = 0;
		bool _building_layouts = false;
		bool _layouts_ready = false;
		bool _checking_template_bounds = false;
		std::map<const hir_type *, hir_enum_decl *> _enum_types;
		std::map<const hir_type *, hir_class_decl *> _class_types;
		std::map<const hir_type *, hir_interface_decl *> _interface_types;
		std::map<const hir_class_decl *, std::size_t> _class_indices;
		std::map<const hir_interface_decl *, std::size_t> _interface_indices;
		std::vector<std::set<std::string>> _standard_aliases;
		std::vector<std::set<std::string>> _async_aliases;
		std::vector<std::map<std::string, binding>> _scopes;
		hir_function *_function = nullptr;
		std::size_t _source_index = 0;
		std::size_t _alias_depth = 0;
		std::size_t _closure_count = 0;
		std::size_t _specialization_count = 0;
		type_bindings _type_bindings;
		bool _in_defer = false;
		bool _in_finally = false;
		std::string _namespace;
		std::vector<std::string_view> _loop_labels;
		std::size_t _catch_depth = 0;
		std::size_t _switch_depth = 0;
	};
}

std::shared_ptr<x::hir_module> x::generate_hir(std::span<const source_module> sources, bool library,
	std::string_view entry, const std::filesystem::path &module_directory, const function_reference_handler &references,
	const symbol_reference_handler &symbols)
{
	if (sources.empty())
		throw std::logic_error("expected at least one source module");
	return hir_lowering(sources, library, entry, module_directory, references, symbols).result();
}
