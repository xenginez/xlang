#include "parser.h"

#include <algorithm>
#include <charconv>

#include "logger.h"

namespace
{
	struct nesting_limit {};
}

class x::parser::nesting_guard
{
public:
	explicit nesting_guard(parser &owner) : _owner(owner)
	{
		if (_owner._nesting >= 192)
		{
			_owner.error("syntax nesting limit exceeded");
			throw nesting_limit{};
		}
		++_owner._nesting;
	}

	~nesting_guard() { --_owner._nesting; }

private:
	parser &_owner;
};

std::shared_ptr<x::ast_node> x::parser::parse(const std::span<const x::token> &tokens, bool allow_partial)
try
{
	_current = 0;
	_nesting = 0;
	_has_error = false;
	_tokens = tokens;

	if (tokens.size() == 0)
		return nullptr;

	auto program = parse_program();
	return _has_error && !allow_partial ? nullptr : program;
}
catch (const nesting_limit &)
{
	return nullptr;
}

std::shared_ptr<x::ast_node> x::parser::parse_program()
{
	auto program = std::make_shared<program_node>(_tokens[0].path(), 0, 0);

	while (!is_at_end())
	{
		if (check(x::keyword_t::import_))
		{
			auto import_node = parse_import_node();
			if (import_node)
			{
				program->nodes.push_back(import_node);
				continue;
			}
		}
		else if (match(x::operator_t::semicolon_))
		{
			continue;
		}
		else
		{
			auto declaration = parse_declaration();
			if (declaration)
				program->nodes.push_back(declaration);
			else
			{
				error("expected a top-level declaration");
				break;
			}
		}
	}

	return program;
}

std::shared_ptr<x::declaration> x::parser::parse_using_node()
{
	if (!match(x::keyword_t::using_))
	{
		return nullptr;
	}

	auto using_node = std::make_shared<x::using_node>(prev().line(), prev().column());

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'using'");

		return nullptr;
	}

	using_node->name = prev().value();
	using_node->name_line = prev().line();
	using_node->name_column = prev().column();

	if (!match(x::operator_t::assign_))
	{
		error("expected '=' after type alias name");
		return using_node;
	}
	using_node->alias = parse_type_node();
	if (!using_node->alias)
		error("expected type after '=' in using declaration");
	else if (!match(x::operator_t::semicolon_))
		error("expected ';' after type alias");

	return using_node;
}

std::shared_ptr<x::ast_node> x::parser::parse_import_node()
{
	if (!match(x::keyword_t::import_))
	{
		return nullptr;
	}

	auto import_node = std::make_shared<x::import_node>(prev().line(), prev().column());

	if (check(x::token_t::string))
	{
		import_node->source = get().value();
	}
	else
	{
		error("expected source string in import declaration");
		return import_node;
	}

	while (match(x::operator_t::comma_))
	{
		std::string key;
		if (match(x::token_t::identifier))
		{
			key = prev().value();
		}
		else
		{
			error("expected identifier in import options");
			break;
		}

		if (!match(x::operator_t::assign_))
		{
			error("expected '=' after identifier in import options");
			break;
		}

		if (key == "type")
		{
			if (match(x::keyword_t::static_))
				import_node->import_type = import_t::static_;
			else if (check(x::token_t::identifier))
			{
				std::string type_str = get().value();
				if (type_str == "source")
					import_node->import_type = import_t::source_;
				else if (type_str == "module")
					import_node->import_type = import_t::module_;
				else if (type_str == "dynamic")
					import_node->import_type = import_t::dynamic_;
				else if (type_str == "package")
					import_node->import_type = import_t::package_;
				else
				{
					error("unknown import type in import options");
				}
			}
			else
			{
				error("expected identifier for import type in import options");
			}
			continue;
		}
		else if (key == "arch")
		{
			do
			{
				if (check(x::token_t::identifier))
				{
					std::string arch_str = get().value();
					if (arch_str == "x64")
						import_node->arch = import_node->arch | arch_t::x64;
					else if (arch_str == "arm64")
						import_node->arch = import_node->arch | arch_t::arm64;
					else if (arch_str == "mips64")
						import_node->arch = import_node->arch | arch_t::mips64;
					else if (arch_str == "risc64")
						import_node->arch = import_node->arch | arch_t::risc64;
					else
					{
						error("unknown architecture in import options");
						break;
					}
				}
				else
				{
					error("expected identifier for architecture in import options");
					break;
				}
			} while (match(x::operator_t::bitor_));
		}
		else if (key == "version")
		{
			if (check(x::token_t::string))
			{
				import_node->version = get().value();
			}
			else
			{
				error("expected string for version in import options");
			}
		}
		else if (key == "hash")
		{
			if (import_node->hash)
				error("duplicate hash in import options");
			if (match(x::token_t::string))
				import_node->hash = prev().value();
			else
				error("expected string for hash in import options");
		}
		else if (key == "header")
		{
			if (import_node->header)
				error("duplicate header in import options");
			if (match(x::token_t::string))
				import_node->header = prev().value();
			else
				error("expected string for header in import options");
		}
		else if (key == "platform")
		{
			do
			{
				if (check(x::token_t::identifier))
				{
					std::string platform_str = get().value();
					if (platform_str == "web")
						import_node->platform = import_node->platform | platform_t::web;
					else if (platform_str == "ios")
						import_node->platform = import_node->platform | platform_t::ios;
					else if (platform_str == "linux")
						import_node->platform = import_node->platform | platform_t::linux;
					else if (platform_str == "macos")
						import_node->platform = import_node->platform | platform_t::macos;
					else if (platform_str == "windows")
						import_node->platform = import_node->platform | platform_t::windows;
					else if (platform_str == "android")
						import_node->platform = import_node->platform | platform_t::android;
					else
					{
						error("unknown platform in import options");
						break;
					}
				}
				else
				{
					error("expected identifier for platform in import options");
					break;
				}
			} while (match(x::operator_t::bitor_));
		}
		else
		{
			error("unknown key in import options");
			break;
		}
	}

	if (!match(x::keyword_t::as_))
	{
		error("expected 'as' in import declaration");
		return import_node;
	}

	if (check(x::token_t::identifier))
	{
		import_node->alias = get().value();
	}
	else
	{
		error("expected identifier after 'as' in import declaration");
	}

	return import_node;
}

std::shared_ptr<x::type_node> x::parser::parse_type_node()
{
	const nesting_guard nesting(*this);
	return parse_qualified_type();
}

std::shared_ptr<x::type_node> x::parser::parse_qualified_type()
{
	x::qualified_t qualifier;
	if (match(x::keyword_t::const_))
		qualifier = x::qualified_t::const_;
	else if (match(x::keyword_t::final_))
		qualifier = x::qualified_t::final_;
	else if (match(x::keyword_t::async_))
		qualifier = x::qualified_t::async_;
	else if (match(x::keyword_t::static_))
		qualifier = x::qualified_t::static_;
	else if (match(x::keyword_t::virtual_))
		qualifier = x::qualified_t::virtual_;
	else if (match(x::keyword_t::override_))
		qualifier = x::qualified_t::override_;
	else if (match(x::keyword_t::thread_local_))
		qualifier = x::qualified_t::thread_local_;
	else
		return parse_array_type();

	auto qualified_type = std::make_shared<x::qualified_type>(prev().line(), prev().column());
	qualified_type->qualifier = qualifier;
	qualified_type->base_type = parse_array_type();

	return qualified_type;
}

std::shared_ptr<x::type_node> x::parser::parse_scope_type()
{
	auto left_type = parse_template_type();

	while (left_type && match(x::operator_t::dot_))
	{
		auto scope_type = std::make_shared<x::scope_type>(left_type->line(), left_type->column());
		scope_type->left_type = left_type;
		scope_type->right_type = parse_template_type();
		if (!scope_type->right_type)
		{
			error("expected a type after '.'");
			return nullptr;
		}
		left_type = scope_type;
	}

	return left_type;
}

std::shared_ptr<x::type_node> x::parser::parse_array_type()
{
	auto base_type = parse_scope_type();

	std::size_t rank = 0;
	while (base_type && match(x::operator_t::leftbracket_))
	{
		if (++rank > 128)
		{
			error("array nesting limit exceeded");
			return nullptr;
		}
		size_t dimensions = 0;

		auto tk = peek();
		const bool has_fixed_length = tk.is_integer() || tk.is_unsigned();
		if (has_fixed_length)
		{
			get();
			const auto value = tk.value();
			if (std::from_chars(value.data(), value.data() + value.size(), dimensions).ec != std::errc{})
			{
				error("array dimension is out of range");
				return nullptr;
			}
		}

		if (!match(x::operator_t::rightbracket_))
		{
			error("expected ']' after '[' in array type");
			break;
		}

		auto array_type = std::make_shared<x::array_type>(base_type->line(), base_type->column());
		array_type->element_type = base_type;
		array_type->dimensions = dimensions;
		array_type->has_fixed_length = has_fixed_length;
		base_type = array_type;
	}

	return base_type;
}

std::shared_ptr<x::type_node> x::parser::parse_template_type()
{
	auto left_type = parse_function_type();

	if (left_type && match(x::operator_t::less_))
	{
		auto template_type = std::make_shared<x::template_type>(left_type->line(), left_type->column());
		template_type->identifier = left_type;

		do
		{
			auto type_arg = parse_type_node();
			if (!type_arg)
			{
				error("expected type argument in template type");
				break;
			}
			template_type->type_arguments.push_back(type_arg);
		} while (match(x::operator_t::comma_));

		if (!match(x::operator_t::gre_))
		{
			error("expected '>' at the end of template type");
			return template_type;
		}

		return template_type;
	}

	return left_type;
}

std::shared_ptr<x::type_node> x::parser::parse_function_type()
{
	if (match(x::keyword_t::func_))
	{
		size_t line = prev().line();
		size_t column = prev().column();

		if (!match(x::operator_t::leftparent_))
		{
			error("expected '(' after 'function' in function type");
			return nullptr;
		}

		auto function_type = std::make_shared<x::function_type>(line, column);

		if (!check(x::operator_t::rightparent_))
		{
			do
			{
				auto param_type = parse_type_node();
				if (!param_type)
				{
					error("expected parameter type in function type");
					break;
				}

				function_type->parameter_types.push_back(param_type);
			} while (match(x::operator_t::comma_));
		}

		if (!match(x::operator_t::rightparent_))
		{
			error("expected ')' after function parameter list");
			return function_type;
		}

		if (match(x::operator_t::sub_) && match(x::operator_t::gre_))
		{
			auto return_type = parse_type_node();
			if (!return_type)
			{
				error("expected return type after '->' in function type");
				return function_type;
			}
			function_type->return_type = return_type;
		}
		else
		{
			function_type->return_type = std::make_shared<x::base_type>(x::basetype_t::void_, peek().line(), peek().column());
		}

		return function_type;
	}

	return parse_primary_type();
}

std::shared_ptr<x::type_node> x::parser::parse_primary_type()
{
	if (match(x::operator_t::leftparent_))
	{
		auto grouped = parse_tuple_type();
		if (!grouped)
			error("expected type after '('");
		if (!match(x::operator_t::rightparent_))
			error("expected ')' after type");
		return grouped;
	}
	if (match(x::keyword_t::void_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::void_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::bool_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::bool_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::byte_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::byte_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::int8_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::int8_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::int16_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::int16_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::int32_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::int32_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::int64_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::int64_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::uint8_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::uint8_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::uint16_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::uint16_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::uint32_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::uint32_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::uint64_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::uint64_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::float16_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::float16_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::float32_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::float32_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::float64_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::float64_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::string_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::string_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::object_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::object_, prev().line(), prev().column());
	}
	else if (match(x::keyword_t::cptr_))
	{
		return std::make_shared<x::base_type>(x::basetype_t::cptr_, prev().line(), prev().column());
	}
	else if (match(x::token_t::identifier))
	{
		auto identifier_type = std::make_shared<x::identifier_type>(prev().line(), prev().column());
		identifier_type->name = prev().value();
		return identifier_type;
	}

	return nullptr;
}

std::shared_ptr<x::type_node> x::parser::parse_tuple_type()
{
	auto type_node = parse_type_node();

	if (type_node && match(x::operator_t::comma_))
	{
		auto tuple_type = std::make_shared<x::tuple_type>(type_node->line(), type_node->column());
		tuple_type->element_types.push_back(type_node);

		do
		{
			auto element_type = parse_type_node();
			if (!element_type)
			{
				error("expected type in tuple type");
				break;
			}
			tuple_type->element_types.push_back(element_type);
		} while (match(x::operator_t::comma_));

		type_node = tuple_type;
	}

	return type_node;
}

std::shared_ptr<x::declaration> x::parser::parse_declaration(access_modifier_t default_access)
{
	const nesting_guard nesting(*this);
	const auto first_line = peek().line();
	const auto first_column = peek().column();
	auto attributes = parse_attributes();
	const bool explicit_access = check(x::keyword_t::public_) || check(x::keyword_t::private_) ||
		check(x::keyword_t::protected_);
	auto access_modifier = explicit_access ? parse_access_modifier() : default_access;

	std::shared_ptr<x::declaration> declaration;

	if (check(x::keyword_t::enum_))
	{
		declaration = parse_enum_declaration();
	}
	else if (check(x::keyword_t::class_))
	{
		declaration = parse_class_declaration();
	}
	else if (check(keyword_t::struct_))
	{
		declaration = parse_struct_declaration();
	}
	else if (check(x::keyword_t::final_) || (peek().is_identifier() && peek().value() == "abstract"))
	{
		const bool is_final = get().is(x::keyword_t::final_);
		auto object = std::dynamic_pointer_cast<x::class_declaration>(parse_class_declaration());
		if (!object)
			error("expected 'class' after class modifier");
		else
		{
			object->is_final = is_final;
			object->is_abstract = !is_final;
		}
		declaration = std::move(object);
	}
	else if (check(x::keyword_t::var_))
	{
		declaration = parse_variable_declaration();
	}
	else if (check(x::keyword_t::func_))
	{
		declaration = parse_function_declaration();
	}
	else if (peek().is_identifier() && peek().value() == "construct")
	{
		declaration = parse_function_declaration(true);
		if (!explicit_access)
			access_modifier = access_modifier_t::public_;
	}
	else if (check(x::keyword_t::operator_))
	{
		declaration = parse_operator_declaration();
	}
	else if (check(x::keyword_t::template_))
	{
		declaration = parse_template_declaration();
	}
	else if (check(x::keyword_t::interface_))
	{
		declaration = parse_interface_declaration();
	}
	else if (check(x::keyword_t::namespace_))
	{
		declaration = parse_namespace_declaration();
	}
	else if (check(x::keyword_t::using_))
	{
		declaration = parse_using_node();
	}

	if (declaration)
	{
		declaration->attributes = attributes;
		declaration->access_modifier = access_modifier;
		declaration->start_line = first_line;
		declaration->start_column = first_column;
		declaration->end_line = prev().line();
		declaration->end_column = prev().column();
		if (auto function_template = std::dynamic_pointer_cast<x::template_declaration>(declaration);
			function_template)
		{
			function_template->source = {first_line, first_column, prev().line(), prev().column()};
			if (function_template->function)
				function_template->function->access_modifier = access_modifier;
			if (function_template->nominal)
				function_template->nominal->access_modifier = access_modifier;
		}
	}

	return declaration;
}

std::shared_ptr<x::declaration> x::parser::parse_struct_declaration()
{
	const auto start = get();
	auto node = std::make_shared<struct_declaration>(start.line(), start.column());
	if (!match(token_t::identifier))
	{
		error("expected a struct name");
		return node;
	}
	node->name = prev().value();
	node->name_line = prev().line();
	node->name_column = prev().column();
	if (!match(operator_t::leftbrace_))
	{
		error("expected '{' after the struct name");
		return node;
	}
	while (!check(operator_t::rightbrace_) && !is_at_end())
	{
		match(keyword_t::var_);
		const bool is_const = match(keyword_t::const_);
		if (!match(token_t::identifier))
		{
			error("expected a struct field name");
			return node;
		}
		const auto name = prev();
		auto field = std::make_shared<variable_declaration>(name.line(), name.column());
		field->name = name.value();
		field->is_const = is_const;
		field->access_modifier = access_modifier_t::public_;
		if (!match(operator_t::colon_) || !(field->type = parse_type_node()))
		{
			error("expected ':' and a type after the struct field name");
			return node;
		}
		node->variables.push_back(std::move(field));
		if (!match(operator_t::semicolon_))
		{
			error("expected ';' after the struct field type");
			return node;
		}
	}
	if (!match(operator_t::rightbrace_))
		error("expected '}' after the struct fields");
	return node;
}

std::shared_ptr<x::declaration> x::parser::parse_enum_declaration()
{
	if (!match(x::keyword_t::enum_))
	{
		return nullptr;
	}

	auto enum_node = std::make_shared<x::enum_declaration>(prev().line(), prev().column());

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'enum'");
		return enum_node;
	}

	enum_node->name = prev().value();
	enum_node->name_line = prev().line();
	enum_node->name_column = prev().column();

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after enum name");
		return enum_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		if (!match(x::token_t::identifier))
		{
			error("expected identifier in enum declaration");
			break;
		}

		const auto name_token = prev();
		std::shared_ptr<x::expression> value_expression = nullptr;

		if (match(x::operator_t::assign_))
		{
			value_expression = parse_expression();
			if (!value_expression)
			{
				error("expected expression after '=' in enum declaration");
				break;
			}
		}

		auto value_node = std::make_shared<x::enumvalue_node>(name_token.line(), name_token.column());
		value_node->name = name_token.value();
		value_node->value = value_expression;
		enum_node->values.push_back(value_node);

		if (!match(x::operator_t::comma_))
		{
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of enum declaration");
		return enum_node;
	}

	return enum_node;
}

std::shared_ptr<x::declaration> x::parser::parse_class_declaration()
{
	if (!match(x::keyword_t::class_))
	{
		return nullptr;
	}

	auto class_node = std::make_shared<x::class_declaration>(prev().line(), prev().column());

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'class'");
		return class_node;
	}

	class_node->name = prev().value();
	class_node->name_line = prev().line();
	class_node->name_column = prev().column();

	if (match(x::operator_t::colon_))
	{
		auto base_class = parse_type_node();
		if (!base_class)
		{
			error("expected base class type after ':' in class declaration");
			return class_node;
		}
		class_node->base_class = base_class;
	}

	while (match(x::operator_t::comma_))
	{
		auto interface_type = parse_type_node();
		if (!interface_type)
		{
			error("expected interface type in class declaration");
			break;
		}
		class_node->interfaces.push_back(interface_type);
	}

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after class declaration");
		return class_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto member = parse_declaration();
		if (member)
		{
			class_node->members.push_back(member);
		}
		else
		{
			error("expected class member declaration");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of class declaration");
		return class_node;
	}

	return class_node;
}

std::shared_ptr<x::declaration> x::parser::parse_variable_declaration()
{
	if (!match(x::keyword_t::var_))
	{
		return nullptr;
	}

	auto variable_node = std::make_shared<x::variable_declaration>(prev().line(), prev().column());
	while (check(x::keyword_t::const_) || check(x::keyword_t::thread_local_))
	{
		const bool constant = get().is(x::keyword_t::const_);
		auto &seen = constant ? variable_node->is_const : variable_node->is_thread_local;
		if (seen)
			error("duplicate variable modifier");
		seen = true;
	}

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'var'");
		return variable_node;
	}

	variable_node->name = prev().value();
	variable_node->name_line = prev().line();
	variable_node->name_column = prev().column();

	if (match(x::operator_t::colon_))
	{
		auto type_node = parse_type_node();
		if (!type_node)
		{
			error("expected type after ':' in variable declaration");
			return variable_node;
		}
		variable_node->type = type_node;
	}

	if (match(x::operator_t::assign_))
	{
		auto initializer = parse_expression();
		if (!initializer)
		{
			error("expected expression after '=' in variable declaration");
			return variable_node;
		}
		variable_node->initializer = initializer;
	}

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' at the end of variable declaration");
		return variable_node;
	}

	return variable_node;
}

std::shared_ptr<x::declaration> x::parser::parse_function_declaration(bool constructor)
{
	get();

	auto function_node = std::make_shared<x::function_declaration>(prev().line(), prev().column());
	function_node->is_constructor = constructor;
	if (constructor)
		function_node->name = "construct";
	else
	{
		for (;;)
		{
			x::qualified_t qualifier;
			if (peek().is_identifier() && peek().value() == "generator" && _current + 1 < _tokens.size() &&
				!_tokens[_current + 1].is(operator_t::leftparent_))
			{
				get();
				if (function_node->is_generator)
					error("duplicate generator modifier");
				function_node->is_generator = true;
				continue;
			}
			if (match(x::keyword_t::virtual_)) qualifier = x::qualified_t::virtual_;
			else if (match(x::keyword_t::override_)) qualifier = x::qualified_t::override_;
			else if (match(x::keyword_t::static_)) qualifier = x::qualified_t::static_;
			else if (match(x::keyword_t::const_)) qualifier = x::qualified_t::const_;
			else if (match(x::keyword_t::final_)) qualifier = x::qualified_t::final_;
			else if (match(x::keyword_t::async_)) qualifier = x::qualified_t::async_;
			else if (peek().is_identifier() && peek().value() == "abstract" && _current + 1 < _tokens.size()
				&& !_tokens[_current + 1].is(x::operator_t::leftparent_))
			{
				get();
				qualifier = x::qualified_t::abstract_;
			}
			else break;
			if (function_node->qualifiers & qualifier)
			{
				error("duplicate function modifier");
				return function_node;
			}
			function_node->qualifiers = function_node->qualifiers | qualifier;
		}
		if (!match(x::token_t::identifier))
		{
			error("expected identifier after 'func'");
			return function_node;
		}
		function_node->name = prev().value();
	}
	function_node->name_line = prev().line();
	function_node->name_column = prev().column();

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after function name");
		return function_node;
	}

	function_node->parameters = parse_parameters();

	if (match(x::operator_t::sub_) && match(x::operator_t::gre_))
	{
		if (constructor)
			error("constructors do not declare a return type");
		auto return_type = parse_tuple_type();
		if (!return_type)
		{
			error("expected return type after '->' in function declaration");
			return function_node;
		}
		function_node->return_type = return_type;
	}
	else
	{
		function_node->return_type = std::make_shared<x::base_type>(x::basetype_t::void_, peek().line(), peek().column());
	}

	if (check(x::operator_t::leftbrace_))
	{
		auto body = parse_block_statement();
		if (!body)
		{
			error("expected function body after '{' in function declaration");
			return function_node;
		}
		function_node->body = body;
	}
	else if (!match(x::operator_t::semicolon_))
	{
		error("expected function body or ';' in function declaration");
		return function_node;
	}

	return function_node;
}

std::shared_ptr<x::declaration> x::parser::parse_operator_declaration()
{
	if (!match(x::keyword_t::operator_))
	{
		return nullptr;
	}

	auto operator_node = std::make_shared<x::operator_declaration>(prev().line(), prev().column());

	if (!match(x::token_t::operator_))
	{
		error("expected operator after 'operator'");
		return operator_node;
	}

	const auto symbol = prev();
	operator_node->name = "operator " + symbol.value();
	operator_node->operator_kind = symbol.get_operator();
	if ((symbol.is(x::operator_t::less_) || symbol.is(x::operator_t::gre_)) &&
		peek().is(symbol.get_operator()) && peek().line() == symbol.line() && peek().column() == symbol.column() + 1)
	{
		operator_node->operator_kind = symbol.is(x::operator_t::less_) ? x::operator_t::sleft_ : x::operator_t::sright_;
		operator_node->name += get().value();
	}

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after function name");
		return operator_node;
	}

	operator_node->parameters = parse_parameters();

	if (match(x::operator_t::sub_) && match(x::operator_t::gre_))
	{
		auto return_type = parse_tuple_type();
		if (!return_type)
		{
			error("expected return type after '->' in function declaration");
			return operator_node;
		}
		operator_node->return_type = return_type;
	}
	else
	{
		operator_node->return_type = std::make_shared<x::base_type>(x::basetype_t::void_, peek().line(), peek().column());
	}

	if (check(x::operator_t::leftbrace_))
	{
		auto body = parse_block_statement();
		if (!body)
		{
			error("expected function body after '{' in function declaration");
			return operator_node;
		}
		operator_node->body = body;
	}
	else if (!match(x::operator_t::semicolon_))
	{
		error("expected function body or ';' in function declaration");
		return operator_node;
	}

	return operator_node;
}

std::shared_ptr<x::declaration> x::parser::parse_template_declaration()
{
	if (!match(x::keyword_t::template_))
	{
		return nullptr;
	}

	auto template_node = std::make_shared<x::template_declaration>(prev().line(), prev().column());

	const bool parameters_first = check(x::operator_t::less_);
	if (!parameters_first)
	{
		if (!match(x::token_t::identifier))
		{
			error("expected identifier after 'template'");
			return template_node;
		}
		template_node->name = prev().value();
	}

	if (!match(x::operator_t::less_))
	{
		error("expected '<' after template name");
		return template_node;
	}

	do
	{
		auto type_param = parse_type_node();
		if (!type_param)
		{
			error("expected type parameter in template declaration");
			break;
		}
		auto &parameter = template_node->parameters.emplace_back(x::template_declaration::parameter{std::move(type_param), {}});
		if (match(x::operator_t::colon_))
		{
			do
			{
				auto bound = parse_type_node();
				if (!bound)
				{
					error("expected a type bound for the template parameter");
					return template_node;
				}
				parameter.bounds.push_back(std::move(bound));
			} while (match(x::operator_t::bitand_));
		}
	} while (match(x::operator_t::comma_));

	if (!match(x::operator_t::gre_))
	{
		error("expected '>' at the end of template type parameter list");
		return template_node;
	}

	if (parameters_first)
	{
		auto target = parse_declaration();
		if (target && target->ast_type() == astnode_t::function_declaration)
		{
			auto function = std::static_pointer_cast<x::function_declaration>(target);
			if (function->is_constructor)
				error("a template cannot declare a standalone constructor");
			template_node->name = function->name;
			template_node->function = std::move(function);
		}
		else if (auto object = std::dynamic_pointer_cast<x::class_declaration>(target))
		{
			template_node->name = object->name;
			template_node->nominal = std::move(object);
		}
		else if (auto contract = std::dynamic_pointer_cast<x::interface_declaration>(target))
		{
			template_node->name = contract->name;
			template_node->nominal = std::move(contract);
		}
		else
			error("expected function, class or interface after template parameter list");
		return template_node;
	}

	if (match(x::operator_t::colon_))
	{
		auto base_class = parse_type_node();
		if (!base_class)
		{
			error("expected base class type after ':' in template declaration");
			return template_node;
		}
		template_node->base_class = base_class;

		while (match(x::operator_t::comma_))
		{
			auto interface_type = parse_type_node();
			if (!interface_type)
			{
				error("expected interface type in template declaration");
				break;
			}
			template_node->interfaces.push_back(interface_type);
		}
	}

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after template declaration");
		return template_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto member = parse_declaration();
		if (member)
		{
			template_node->members.push_back(member);
		}
		else
		{
			error("expected template member declaration");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of template declaration");
		return template_node;
	}

	return template_node;
}

std::shared_ptr<x::declaration> x::parser::parse_interface_declaration()
{
	if (!match(x::keyword_t::interface_))
	{
		return nullptr;
	}

	auto interface_node = std::make_shared<x::interface_declaration>(prev().line(), prev().column());

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'interface'");
		return interface_node;
	}

	interface_node->name = prev().value();
	interface_node->name_line = prev().line();
	interface_node->name_column = prev().column();

	if (match(x::operator_t::colon_))
	{
		do
		{
			auto base = parse_type_node();
			if (!base)
			{
				error("expected base interface type in interface declaration");
				return interface_node;
			}
			interface_node->bases.push_back(std::move(base));
		} while (match(x::operator_t::comma_));
	}

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after interface name");
		return interface_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto member = parse_declaration(access_modifier_t::public_);
		if (member)
		{
			if (member->ast_type() != x::astnode_t::function_declaration)
			{
				error("Interface members must be function declarations");
				continue;
			}

			interface_node->members.push_back(member);
		}
		else
		{
			error("expected interface member declaration");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of interface declaration");
		return interface_node;
	}

	return interface_node;
}

std::shared_ptr<x::declaration> x::parser::parse_namespace_declaration()
{
	if (!match(x::keyword_t::namespace_))
	{
		return nullptr;
	}

	auto namespace_node = std::make_shared<x::namespace_declaration>(prev().line(), prev().column());

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'namespace'");
		return namespace_node;
	}

	namespace_node->name = prev().value();
	namespace_node->name_line = prev().line();
	namespace_node->name_column = prev().column();

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after namespace name");
		return namespace_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto member = parse_declaration();
		if (member)
		{
			namespace_node->members.push_back(member);
		}
		else
		{
			error("expected namespace member declaration");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of namespace declaration");
		return namespace_node;
	}

	return namespace_node;
}

std::shared_ptr<x::statement> x::parser::parse_statement()
{
	const nesting_guard nesting(*this);
	std::shared_ptr<x::statement> statement;
	std::string label;
	if (check(x::token_t::identifier) && _current + 1 < _tokens.size() &&
		_tokens[_current + 1].is(x::operator_t::colon_))
	{
		label = get().value();
		get();
		if (!check(x::keyword_t::while_) && !check(x::keyword_t::do_) &&
			!check(x::keyword_t::for_) && !check(x::keyword_t::foreach_))
			error("a label must precede a loop");
	}

	if (check(x::operator_t::leftbrace_))
	{
		statement = parse_block_statement();
	}
	else if (check(x::keyword_t::var_))
	{
		statement = parse_local_statement();
	}
	else if (check(x::keyword_t::if_))
	{
		statement = parse_if_statement();
	}
	else if (check(x::keyword_t::while_))
	{
		statement = parse_while_statement(std::move(label));
	}
	else if (check(x::keyword_t::do_))
	{
		statement = parse_do_while_statement(std::move(label));
	}
	else if (check(x::keyword_t::for_))
	{
		statement = parse_for_statement(std::move(label));
	}
	else if (check(x::keyword_t::foreach_))
	{
		statement = parse_foreach_statement(std::move(label));
	}
	else if (check(x::keyword_t::switch_))
	{
		statement = parse_switch_statement();
	}
	else if (check(x::keyword_t::throw_))
	{
		statement = parse_throw_statement();
	}
	else if (check(x::keyword_t::try_))
	{
		statement = parse_try_statement();
	}
	else if (check(x::keyword_t::break_))
	{
		statement = parse_break_statement();
	}
	else if (check(x::keyword_t::continue_))
	{
		statement = parse_continue_statement();
	}
	else if (check(x::keyword_t::return_))
	{
		statement = parse_return_statement();
	}
	else if (check(x::keyword_t::yield_))
	{
		statement = parse_yield_statement();
	}
	else if (check(x::keyword_t::defer_))
	{
		statement = parse_defer_statement();
	}
	else if (check(x::keyword_t::tuple_))
	{
		statement = parse_tuple_statement();
	}
	else
	{
		statement = parse_expression();
		if (statement && !match(x::operator_t::semicolon_))
			error("expected ';' after expression statement");
	}

	return statement;
}

std::shared_ptr<x::statement> x::parser::parse_block_statement()
{
	if (!match(x::operator_t::leftbrace_))
	{
		return nullptr;
	}

	auto block_node = std::make_shared<x::block_statement>(prev().line(), prev().column());

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto stmt = parse_statement();
		if (stmt)
		{
			block_node->statements.push_back(stmt);
		}
		else
		{
			error("expected statement in block");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of block statement");
		return block_node;
	}

	return block_node;
}

std::shared_ptr<x::statement> x::parser::parse_local_statement()
{
	if (!match(x::keyword_t::var_))
	{
		return nullptr;
	}

	auto local_node = std::make_shared<x::local_statement>(prev().line(), prev().column());
	local_node->is_const = match(x::keyword_t::const_);

	if (!match(x::token_t::identifier))
	{
		error("expected identifier after 'var' in local declaration");
		return local_node;
	}

	local_node->name = prev().value();
	local_node->name_line = prev().line();
	local_node->name_column = prev().column();

	if (match(x::operator_t::colon_))
	{
		auto type_node = parse_type_node();
		if (!type_node)
		{
			error("expected type after ':' in local declaration");
			return local_node;
		}
		local_node->type = type_node;
	}

	if (match(x::operator_t::assign_))
	{
		auto initializer = parse_expression();
		if (!initializer)
		{
			error("expected expression after '=' in local declaration");
			return local_node;
		}
		local_node->initializer = initializer;
	}

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' at the end of local declaration");
		return local_node;
	}

	return local_node;
}

std::shared_ptr<x::statement> x::parser::parse_if_statement()
{
	if (!match(x::keyword_t::if_))
	{
		return nullptr;
	}

	auto if_node = std::make_shared<x::if_statement>(prev().line(), prev().column());

	auto condition = parse_expression();
	if (!condition)
	{
		error("expected condition expression in if statement");
		return if_node;
	}

	if_node->condition = condition;

	auto then_branch = parse_statement();
	if (!then_branch)
	{
		error("expected then branch statement in if statement");
		return if_node;
	}

	if_node->then_branch = then_branch;

	if (match(x::keyword_t::else_))
	{
		auto else_branch = parse_statement();
		if (!else_branch)
		{
			error("expected else branch statement in if statement");
			return if_node;
		}

		if_node->else_branch = else_branch;
	}

	return if_node;
}

std::shared_ptr<x::statement> x::parser::parse_while_statement(std::string label)
{
	if (!match(x::keyword_t::while_))
	{
		return nullptr;
	}

	auto while_node = std::make_shared<x::while_statement>(prev().line(), prev().column());
	while_node->label = std::move(label);

	auto condition = parse_expression();
	if (!condition)
	{
		error("expected condition expression in while statement");
		return while_node;
	}

	while_node->condition = condition;

	auto body = parse_statement();
	if (!body)
	{
		error("expected body statement in while statement");
		return while_node;
	}

	while_node->body = body;

	return while_node;
}

std::shared_ptr<x::statement> x::parser::parse_do_while_statement(std::string label)
{
	if (!match(x::keyword_t::do_))
	{
		return nullptr;
	}

	auto do_while_node = std::make_shared<x::do_while_statement>(prev().line(), prev().column());
	do_while_node->label = std::move(label);

	auto body = parse_statement();
	if (!body)
	{
		error("expected body statement in do-while statement");
		return do_while_node;
	}

	do_while_node->body = body;

	if (!match(x::keyword_t::while_))
	{
		error("expected 'while' after do-while body");
		return do_while_node;
	}

	auto condition = parse_expression();
	if (!condition)
	{
		error("expected condition expression in do-while statement");
		return do_while_node;
	}

	do_while_node->condition = condition;

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' at the end of do-while statement");
		return do_while_node;
	}

	return do_while_node;
}

std::shared_ptr<x::statement> x::parser::parse_for_statement(std::string label)
{
	if (!match(x::keyword_t::for_))
	{
		return nullptr;
	}

	auto for_node = std::make_shared<x::for_statement>(prev().line(), prev().column());
	for_node->label = std::move(label);

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after 'for'");
		return for_node;
	}

	if (!match(x::operator_t::semicolon_))
	{
		if (check(x::keyword_t::var_))
			for_node->init = parse_local_statement();
		else
		{
			for_node->init = parse_expression();
			if (!for_node->init)
			{
				error("expected a variable declaration or expression in for initializer");
				return for_node;
			}
			if (!match(x::operator_t::semicolon_))
			{
				error("expected ';' after initialization in for loop");
				return for_node;
			}
		}
	}

	if (!check(x::operator_t::semicolon_))
	{
		auto condition = parse_expression();
		if (!condition)
		{
			error("expected condition expression in for loop");
			return for_node;
		}
		for_node->condition = condition;
	}

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after condition in for loop");
		return for_node;
	}

	if (!check(x::operator_t::rightparent_))
	{
		auto increment = parse_expression();
		if (!increment)
		{
			error("expected increment expression in for loop");
			return for_node;
		}
		for_node->increment = increment;
	}

	if (!match(x::operator_t::rightparent_))
	{
		error("expected ')' after for loop clauses");
		return for_node;
	}

	auto body = parse_statement();
	if (!body)
	{
		error("expected body statement in for loop");
		return for_node;
	}

	for_node->body = body;

	return for_node;
}

std::shared_ptr<x::statement> x::parser::parse_foreach_statement(std::string label)
{
	if (!match(x::keyword_t::foreach_))
	{
		return nullptr;
	}

	auto foreach_node = std::make_shared<x::foreach_statement>(prev().line(), prev().column());
	foreach_node->label = std::move(label);

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after 'foreach'");
		return foreach_node;
	}

	if (!match(x::token_t::identifier))
	{
		error("expected iterator identifier in foreach statement");
		return foreach_node;
	}

	foreach_node->iterator = prev().value();

	const bool has_comma = match(x::operator_t::comma_);
	if (match(x::token_t::identifier))
	{
		foreach_node->index = prev().value();
	}
	else if (has_comma)
	{
		error("expected index identifier after ',' in foreach statement");
		return foreach_node;
	}

	if (!match(x::operator_t::colon_))
	{
		error("expected ':' in foreach statement");
		return foreach_node;
	}

	auto collection = parse_expression();
	if (!collection)
	{
		error("expected collection expression in foreach statement");
		return foreach_node;
	}

	foreach_node->collection = collection;

	if (match(x::operator_t::range_) || match(x::operator_t::range_inclusive_))
	{
		foreach_node->range_inclusive = prev().is(x::operator_t::range_inclusive_);
		foreach_node->range_end = parse_expression();
		if (!foreach_node->range_end)
			error("expected an upper bound after the range operator");
	}

	if (!match(x::operator_t::rightparent_))
	{
		error("expected ')' after foreach clauses");
		return foreach_node;
	}

	auto body = parse_statement();
	if (!body)
	{
		error("expected body statement in foreach loop");
		return foreach_node;
	}

	foreach_node->body = body;

	return foreach_node;
}

std::shared_ptr<x::statement> x::parser::parse_switch_statement()
{
	if (!match(x::keyword_t::switch_))
	{
		return nullptr;
	}

	auto switch_node = std::make_shared<x::switch_statement>(prev().line(), prev().column());

	auto expression = parse_expression();
	if (!expression)
	{
		error("expected switch expression");
		return switch_node;
	}

	switch_node->expression = expression;

	if (!match(x::operator_t::leftbrace_))
	{
		error("expected '{' after switch expression");
		return switch_node;
	}

	while (!check(x::operator_t::rightbrace_) && !is_at_end())
	{
		auto case_stmt = parse_case_statement();
		if (case_stmt)
		{
			switch_node->cases.push_back(case_stmt);
		}
		else
		{
			error("expected case statement in switch");
			break;
		}
	}

	if (!match(x::operator_t::rightbrace_))
	{
		error("expected '}' at the end of switch statement");
		return switch_node;
	}

	return switch_node;
}

std::shared_ptr<x::statement> x::parser::parse_throw_statement()
{
	if (!match(x::keyword_t::throw_))
	{
		return nullptr;
	}

	auto throw_node = std::make_shared<x::throw_statement>(prev().line(), prev().column());
	if (match(x::operator_t::semicolon_))
		return throw_node;

	auto expression = parse_expression();
	if (!expression)
	{
		error("expected expression after 'throw'");
		return throw_node;
	}

	throw_node->expression = expression;

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after throw statement");
		return throw_node;
	}

	return throw_node;
}

std::shared_ptr<x::statement> x::parser::parse_try_statement()
{
	if (!match(x::keyword_t::try_))
	{
		return nullptr;
	}

	auto try_node = std::make_shared<x::try_statement>(prev().line(), prev().column());

	auto try_block = parse_block_statement();
	if (!try_block)
	{
		error("expected try block");
		return try_node;
	}

	try_node->body = try_block;

	while (check(x::keyword_t::catch_))
	{
		auto catch_stmt = parse_catch_statement();
		if (catch_stmt)
		{
			try_node->catch_clauses.push_back(catch_stmt);
		}
		else
		{
			error("expected catch statement");
			break;
		}
	}

	if (check(x::keyword_t::finally_))
	{
		auto finally_stmt = parse_finally_statement();
		if (finally_stmt)
		{
			try_node->finally_clause = finally_stmt;
		}
		else
		{
			error("expected finally statement");
			return try_node;
		}
	}

	return try_node;
}

std::shared_ptr<x::statement> x::parser::parse_catch_statement()
{
	if (!match(x::keyword_t::catch_))
	{
		return nullptr;
	}

	auto catch_node = std::make_shared<x::catch_statement>(prev().line(), prev().column());

	if (match(x::operator_t::leftparent_))
	{
		if (match(x::token_t::identifier))
		{
			catch_node->exception_var = prev().value();
		}

		if (match(x::operator_t::colon_))
		{
			auto exception_type = parse_type_node();
			if (!exception_type)
			{
				error("expected exception type in catch statement");
				return catch_node;
			}
			catch_node->exception_type = exception_type;
		}

		if (!match(x::operator_t::rightparent_))
		{
			error("expected ')' at the end of catch clause");
			return catch_node;
		}
	}

	auto body = parse_block_statement();
	if (!body)
	{
		error("expected catch body");
		return catch_node;
	}

	catch_node->body = body;

	return catch_node;
}

std::shared_ptr<x::statement> x::parser::parse_finally_statement()
{
	if (!match(x::keyword_t::finally_))
	{
		return nullptr;
	}

	auto finally_node = std::make_shared<x::finally_statement>(prev().line(), prev().column());

	auto body = parse_block_statement();
	if (!body)
	{
		error("expected finally body");
		return finally_node;
	}

	finally_node->body = body;

	return finally_node;
}

bool x::parser::at_default_label() const
{
	return _current + 1 < _tokens.size() &&
		(_tokens[_current + 1].is(x::operator_t::colon_) || _tokens[_current + 1].is(x::operator_t::leftbrace_)) &&
		_tokens[_current].is_identifier() && _tokens[_current].value() == "default";
}

std::shared_ptr<x::case_statement> x::parser::parse_case_statement()
{
	const bool is_default = at_default_label();
	if (is_default)
		get();
	else if (!match(x::keyword_t::case_))
	{
		return nullptr;
	}

	auto case_node = std::make_shared<x::case_statement>(prev().line(), prev().column());

	if (!is_default)
	{
		do
		{
			auto value = parse_expression();
			if (!value)
			{
				error("expected case expression");
				return case_node;
			}
			case_node->values.push_back(std::move(value));
		} while (match(x::operator_t::comma_));
	}

	if (check(x::operator_t::leftbrace_))
	{
		case_node->body = std::static_pointer_cast<block_statement>(parse_block_statement());
		return case_node;
	}

	if (!match(x::operator_t::colon_))
	{
		error("expected ':' or '{' after switch label");
		return case_node;
	}

	case_node->body = std::make_shared<block_statement>(prev().line(), prev().column());
	while (!is_at_end() && !check(x::operator_t::rightbrace_) && !check(x::keyword_t::case_) && !at_default_label())
	{
		auto statement = parse_statement();
		if (!statement)
		{
			error("expected statement in switch branch");
			break;
		}
		case_node->body->statements.push_back(std::move(statement));
	}

	return case_node;
}

std::shared_ptr<x::statement> x::parser::parse_break_statement()
{
	if (!match(x::keyword_t::break_))
	{
		return nullptr;
	}

	auto break_node = std::make_shared<x::break_statement>(prev().line(), prev().column());
	if (match(x::token_t::identifier))
		break_node->label = prev().value();

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after 'break' statement");
		return break_node;
	}

	return break_node;
}

std::shared_ptr<x::statement> x::parser::parse_continue_statement()
{
	if (!match(x::keyword_t::continue_))
	{
		return nullptr;
	}

	auto continue_node = std::make_shared<x::continue_statement>(prev().line(), prev().column());
	if (match(x::token_t::identifier))
		continue_node->label = prev().value();

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after 'continue' statement");
		return continue_node;
	}

	return continue_node;
}

std::shared_ptr<x::statement> x::parser::parse_return_statement()
{
	if (!match(x::keyword_t::return_))
	{
		return nullptr;
	}

	auto return_node = std::make_shared<x::return_statement>(prev().line(), prev().column());

	if (!check(x::operator_t::semicolon_))
	{
		do
		{
			auto return_expression = parse_expression();
			if (!return_expression)
			{
				error("expected return expression");
				break;
			}
			return_node->expressions.push_back(return_expression);
		} while (match(x::operator_t::comma_));
	}

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after return statement");
		return return_node;
	}

	return return_node;
}

std::shared_ptr<x::statement> x::parser::parse_yield_statement()
{
	if (!match(x::keyword_t::yield_))
	{
		return nullptr;
	}

	auto yield_node = std::make_shared<x::yield_statement>(prev().line(), prev().column());
	if (match(x::operator_t::semicolon_))
		return yield_node;

	auto expression = parse_expression();
	if (!expression)
	{
		error("expected expression after 'yield'");
		return yield_node;
	}

	yield_node->expression = expression;

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' after yield statement");
		return yield_node;
	}

	return yield_node;
}

std::shared_ptr<x::statement> x::parser::parse_defer_statement()
{
	if (!match(x::keyword_t::defer_))
	{
		return nullptr;
	}

	auto defer_node = std::make_shared<x::defer_statement>(prev().line(), prev().column());

	auto body = parse_block_statement();
	if (!body)
	{
		error("expected block statement after 'defer'");
		return defer_node;
	}

	defer_node->body = body;

	return defer_node;
}

std::shared_ptr<x::statement> x::parser::parse_tuple_statement()
{
	if (!match(x::keyword_t::tuple_))
	{
		return nullptr;
	}

	auto tuple_node = std::make_shared<x::tuple_statement>(prev().line(), prev().column());

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after 'tuple'");
		return tuple_node;
	}

	do
	{
		auto element = parse_expression();
		if (!element)
		{
			error("expected tuple element expression");
			break;
		}
		tuple_node->elements.push_back(element);
	} while (match(x::operator_t::comma_));

	if (!match(x::operator_t::rightparent_))
	{
		error("expected ')' at the end of tuple element list");
		return tuple_node;
	}

	if (!match(x::operator_t::assign_))
	{
		error("expected '=' after tuple element list");
		return tuple_node;
	}

	auto initializer = parse_expression();
	if (!initializer)
	{
		error("expected tuple initializer expression");
		return tuple_node;
	}

	tuple_node->initializer = initializer;

	if (!match(x::operator_t::semicolon_))
	{
		error("expected ';' at the end of tuple statement");
		return tuple_node;
	}

	return tuple_node;
}

std::shared_ptr<x::expression> x::parser::parse_expression()
{
	return parse_assignment();
}

std::shared_ptr<x::expression> x::parser::parse_assignment()
{
	const nesting_guard nesting(*this);
	auto expr = parse_ternary();
	if (!expr)
		return nullptr;

	if (match(x::operator_t::assign_) ||
		match(x::operator_t::addassign_) ||
		match(x::operator_t::subassign_) ||
		match(x::operator_t::mulassign_) ||
		match(x::operator_t::divassign_) ||
		match(x::operator_t::modassign_) ||
		match(x::operator_t::andassign_) ||
		match(x::operator_t::orassign_) ||
		match(x::operator_t::xorassign_) ||
		match(x::operator_t::sleftassign_) ||
		match(x::operator_t::srightassign_))
	{
		auto assignment = std::make_shared<x::assignment_expression>(expr->line(), expr->column());
		assignment->target = expr;
		assignment->op = prev().get_operator();
		assignment->value = parse_assignment();
		if (!assignment->value)
			error("expected a value after assignment operator");
		return assignment;
	}

	return expr;
}

std::shared_ptr<x::expression> x::parser::parse_ternary()
{
	const nesting_guard nesting(*this);
	auto expr = parse_logical_or();
	if (!expr)
		return nullptr;

	if (match(x::operator_t::question_))
	{
		auto ternary = std::make_shared<x::ternary_expression>(expr->line(), expr->column());
		ternary->condition = expr;
		ternary->true_expr = parse_expression();
		if (!ternary->true_expr)
			error("expected an expression after '?'");

		if (!match(x::operator_t::colon_))
		{
			error("expected ':' in ternary expression");
			return ternary;
		}

		ternary->false_expr = parse_ternary();
		if (!ternary->false_expr)
			error("expected an expression after ':'");
		return ternary;
	}

	return expr;
}

std::shared_ptr<x::expression> x::parser::parse_logical_or()
{
	auto left = parse_logical_and();
	if (!left)
		return nullptr;

	while (match(x::operator_t::or_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_logical_and();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_logical_and()
{
	auto left = parse_bitwise_or();
	if (!left)
		return nullptr;

	while (match(x::operator_t::and_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_bitwise_or();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_bitwise_or()
{
	auto left = parse_bitwise_xor();
	if (!left)
		return nullptr;

	while (match(x::operator_t::bitor_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_bitwise_xor();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_bitwise_xor()
{
	auto left = parse_bitwise_and();
	if (!left)
		return nullptr;

	while (match(x::operator_t::bitxor_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_bitwise_and();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_bitwise_and()
{
	auto left = parse_equality();
	if (!left)
		return nullptr;

	while (match(x::operator_t::bitand_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_equality();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_equality()
{
	auto left = parse_relational();
	if (!left)
		return nullptr;

	while (match(x::operator_t::equal_) || match(x::operator_t::notequal_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_relational();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_relational()
{
	auto left = parse_shift();
	if (!left)
		return nullptr;

	while (true)
	{
		const auto next = peek();
		const bool type_test = next.is_identifier() && next.value() == "is";
		if (type_test || next.is(x::keyword_t::as_))
		{
			get();
			auto cast = std::make_shared<x::cast_expression>(next.line(), next.column());
			cast->mode = type_test ? x::cast_mode::test_ : x::cast_mode::nullable_;
			cast->operand = left;
			cast->target_type = parse_type_node();
			if (!cast->target_type)
			{
				error("expected a type after 'is' or 'as'");
				return nullptr;
			}
			left = cast;
			continue;
		}
		if (!(match(x::operator_t::less_) || match(x::operator_t::lessequal_) ||
			  match(x::operator_t::gre_) || match(x::operator_t::greequal_)))
			break;

		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_shift();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_shift()
{
	auto left = parse_additive();
	if (!left)
		return nullptr;

	while (true)
	{
		x::operator_t op;
		if (match(x::operator_t::sleft_) || match(x::operator_t::sright_))
			op = prev().get_operator();
		else
		{
			const auto first = peek();
			if (_current + 1 >= _tokens.size() ||
				(!first.is(x::operator_t::less_) && !first.is(x::operator_t::gre_)))
				break;
			const auto &second = _tokens[_current + 1];
			if (!second.is(first.get_operator()) || second.line() != first.line() ||
				second.column() != first.column() + 1)
				break;
			op = first.is(x::operator_t::less_) ? x::operator_t::sleft_ : x::operator_t::sright_;
			_current += 2;
		}
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = op;
		binary->right = parse_additive();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_additive()
{
	auto left = parse_multiplicative();
	if (!left)
		return nullptr;

	while (match(x::operator_t::add_) || match(x::operator_t::sub_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_multiplicative();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_multiplicative()
{
	auto left = parse_unary();
	if (!left)
		return nullptr;

	while (match(x::operator_t::mul_) ||
		   match(x::operator_t::div_) ||
		   match(x::operator_t::mod_))
	{
		auto binary = std::make_shared<x::binary_expression>(left->line(), left->column());
		binary->left = left;
		binary->op = prev().get_operator();
		binary->right = parse_unary();
		if (!binary->right)
		{
			error("expected an operand after binary operator");
			return nullptr;
		}
		left = binary;
	}

	return left;
}

std::shared_ptr<x::expression> x::parser::parse_unary()
{
	const nesting_guard nesting(*this);
	const bool awaiting = match(x::keyword_t::await_);
	if (awaiting || match(x::operator_t::not_) ||
		match(x::operator_t::bitnot_) ||
		match(x::operator_t::add_) ||
		match(x::operator_t::sub_) ||
		match(x::operator_t::inc_) ||
		match(x::operator_t::dec_))
	{
		auto unary = std::make_shared<x::unary_expression>(prev().line(), prev().column());
		unary->op = awaiting ? x::operator_t::await_ : prev().get_operator();
		unary->operand = parse_unary();
		if (!unary->operand)
			error(awaiting ? "expected a task after 'await'" : "expected an operand after unary operator");
		return unary;
	}

	return parse_postfix();
}

std::shared_ptr<x::expression> x::parser::parse_postfix()
{
	auto expr = parse_primary();

	while (expr)
	{
		const bool template_call = starts_template_call();
		if (template_call || check(x::operator_t::leftparent_))
		{
			auto call = std::make_shared<x::call_expression>(expr->line(), expr->column());
			call->callee = expr;
			if (template_call)
			{
				get();
				do
				{
					auto argument = parse_type_node();
					if (!argument)
					{
						error("expected a template type argument");
						return call;
					}
					call->type_arguments.push_back(std::move(argument));
				} while (match(x::operator_t::comma_));
				if (!match(x::operator_t::gre_))
				{
					error("expected '>' after template type arguments");
					return call;
				}
			}
			call->arguments = parse_arguments();
			expr = call;
		}
		else if (match(x::operator_t::leftbracket_))
		{
			auto index = std::make_shared<x::index_expression>(expr->line(), expr->column());
			index->object = expr;
			index->index = parse_expression();

			if (!match(x::operator_t::rightbracket_))
			{
				error("expected ']' after index expression");
				return index;
			}

			expr = index;
		}
		else if (match(x::operator_t::dot_))
		{
			auto member = std::make_shared<x::member_expression>(expr->line(), expr->column());
			member->object = expr;

			if (!match(x::token_t::identifier))
			{
				error("expected member identifier after '.'");
				return expr;
			}

			member->member = prev().value();
			member->name_line = prev().line();
			member->name_column = prev().column();
			expr = member;
		}
		else if (match(x::operator_t::inc_) || match(x::operator_t::dec_))
		{
			auto unary = std::make_shared<x::unary_expression>(expr->line(), expr->column());
			unary->op = prev().get_operator();
			unary->is_prefix = false;
			unary->operand = expr;
			expr = unary;
		}
		else
		{
			break;
		}
	}

	return expr;
}

bool x::parser::starts_template_call() const
{
	if (!check(x::operator_t::less_) || _current == 0)
		return false;
	const auto &name = _tokens[_current - 1];
	if (!name.is_identifier() || name.line() != peek().line())
		return false;
	const auto text = name.value();
	const auto width = std::count_if(text.begin(), text.end(),
		[](unsigned char byte) { return (byte & 0xc0) != 0x80; });
	if (name.column() + width != peek().column())
		return false;

	std::size_t depth = 1;
	for (std::size_t i = _current + 1; i + 1 < _tokens.size(); ++i)
	{
		const auto &token = _tokens[i];
		if (token.is(x::operator_t::less_))
		{
			if (++depth > 128)
				return false;
		}
		else if (token.is(x::operator_t::gre_))
		{
			if (--depth == 0)
				return _tokens[i + 1].is(x::operator_t::leftparent_);
		}
		else if (token.is(x::operator_t::semicolon_) || token.is(x::operator_t::leftbrace_) ||
			token.is(x::operator_t::rightbrace_))
			return false;
	}
	return false;
}

std::shared_ptr<x::expression> x::parser::parse_interpolation(const token &source)
{
	auto result = std::make_shared<interpolation_expression>(source.line(), source.column());
	for (const auto &part : source.interpolation_parts())
	{
		if (!part.text.empty())
		{
			auto text = std::make_shared<string_literal>(source.line(), source.column());
			text->value = part.text;
			result->parts.push_back(std::move(text));
		}
		if (!part.expression.empty())
		{
			parser nested;
			nested._tokens = part.expression;
			nested._nesting = _nesting;
			auto value = nested.parse_expression();
			if (!value)
				nested.error("expected an expression in string interpolation");
			else if (!nested.is_at_end())
				nested.error("expected '}' after interpolation expression");
			if (nested._has_error)
				_has_error = true;
			else
				result->parts.push_back(std::move(value));
		}
	}
	return result;
}

std::optional<x::match_pattern> x::parser::parse_match_pattern()
{
	const nesting_guard nesting(*this);
	match_pattern pattern;
	if (match(keyword_t::var_))
	{
		if (!match(token_t::identifier))
		{
			error("expected a name after 'var' in a pattern");
			return {};
		}
		pattern.binding = prev().value();
	}
	else if (check(token_t::identifier) && peek().value() == "_")
		get();
	else if (match(operator_t::leftparent_))
	{
		auto first = parse_match_pattern();
		if (!first)
			return {};
		if (match(operator_t::rightparent_))
			return first;
		pattern.elements.push_back(std::move(*first));
		while (match(operator_t::comma_))
		{
			auto element = parse_match_pattern();
			if (!element)
				return {};
			pattern.elements.push_back(std::move(*element));
		}
		if (pattern.elements.size() < 2 || !match(operator_t::rightparent_))
		{
			error("expected ',' between tuple patterns or ')' after the final pattern");
			return {};
		}
	}
	else
	{
		pattern.value = parse_expression();
		if (!pattern.value)
		{
			error("expected a match pattern");
			return {};
		}
		if (match(operator_t::range_) || match(operator_t::range_inclusive_))
		{
			pattern.range_inclusive = prev().is(operator_t::range_inclusive_);
			pattern.range_end = parse_expression();
			if (!pattern.range_end)
			{
				error("expected an upper bound in the range pattern");
				return {};
			}
		}
	}
	return pattern;
}

std::shared_ptr<x::expression> x::parser::parse_match_expression()
{
	const auto start = prev();
	auto result = std::make_shared<match_expression>(start.line(), start.column());
	if (!match(operator_t::leftparent_))
	{
		error("expected '(' after 'match'");
		return result;
	}
	result->subject = parse_expression();
	if (!result->subject || !match(operator_t::rightparent_) || !match(operator_t::leftbrace_))
	{
		error("expected a match subject followed by ')' and '{'");
		return result;
	}
	while (!check(operator_t::rightbrace_))
	{
		auto pattern = parse_match_pattern();
		if (!pattern)
			return result;
		match_expression::arm arm{std::move(*pattern)};
		if (match(keyword_t::if_))
		{
			arm.guard = parse_expression();
			if (!arm.guard)
			{
				error("expected an expression after 'if' in the match arm");
				return result;
			}
		}
		if (!match(operator_t::match_arrow_))
		{
			error("expected '=>' after the match pattern");
			return result;
		}
		arm.result = parse_expression();
		if (!arm.result)
		{
			error("expected a result expression after '=>'");
			return result;
		}
		result->arms.push_back(std::move(arm));
		if (!match(operator_t::comma_))
			break;
	}
	if (!match(operator_t::rightbrace_))
		error("expected '}' after match arms");
	return result;
}

std::shared_ptr<x::expression> x::parser::parse_primary()
{
	if (peek().is_integer())
	{
		auto tk = get();
		auto literal = std::make_shared<x::integer_literal>(tk.line(), tk.column());
		const auto value = tk.value();
		const auto result = std::from_chars(value.data(), value.data() + value.size(), literal->value);
		if (result.ec == std::errc{})
			return literal;
		auto wide = std::make_shared<x::unsigned_literal>(tk.line(), tk.column());
		if (std::from_chars(value.data(), value.data() + value.size(), wide->value).ec != std::errc{})
		{
			error("integer literal is out of range");
			return nullptr;
		}
		return wide;
	}
	else if (peek().is_unsigned())
	{
		auto tk = get();
		auto literal = std::make_shared<x::unsigned_literal>(tk.line(), tk.column());
		literal->value = std::stoull(tk.value());
		return literal;
	}
	else if (peek().is_floating())
	{
		auto tk = get();
		auto literal = std::make_shared<x::floating_literal>(tk.line(), tk.column());
		const auto value = tk.value();
		const auto result = std::from_chars(value.data(), value.data() + value.size(), literal->value);
		if (result.ec != std::errc{} || result.ptr != value.data() + value.size())
		{
			error("floating-point literal is out of range");
			return nullptr;
		}
		return literal;
	}
	else if (peek().is_string())
	{
		auto tk = get();
		auto literal = std::make_shared<x::string_literal>(tk.line(), tk.column());
		literal->value = tk.value();
		return literal;
	}
	else if (check(token_t::interpolated_string))
	{
		return parse_interpolation(get());
	}
	else if (match(keyword_t::match_))
	{
		return parse_match_expression();
	}
	else if (match(x::keyword_t::null_))
	{
		return std::make_shared<x::null_expression>(prev().line(), prev().column());
	}
	else if (match(x::keyword_t::true_))
	{
		return std::make_shared<x::true_expression>(prev().line(), prev().column());
	}
	else if (match(x::keyword_t::false_))
	{
		return std::make_shared<x::false_expression>(prev().line(), prev().column());
	}
	else if (match(x::keyword_t::this_))
	{
		return std::make_shared<x::this_expression>(prev().line(), prev().column());
	}
	else if (match(x::keyword_t::base_))
	{
		return std::make_shared<x::base_expression>(prev().line(), prev().column());
	}
	else if (match(x::operator_t::leftbracket_))
	{
		auto array = std::make_shared<x::array_expression>(prev().line(), prev().column());

		while (!check(x::operator_t::rightbracket_))
		{
			auto element = parse_expression();
			if (!element)
			{
				error("expected expression in array initializer");
				return array;
			}
			array->elements.push_back(std::move(element));
			if (!match(x::operator_t::comma_))
				break;
		}

		if (!match(x::operator_t::rightbracket_))
		{
			error("expected ']' at the end of array initializer");
			return array;
		}

		return array;
	}
	else if (match(x::operator_t::leftparent_))
	{
		const auto start = prev();
		auto expr = parse_expression();
		if (expr && match(x::operator_t::comma_))
		{
			auto tuple = std::make_shared<x::tuple_expression>(start.line(), start.column());
			tuple->elements.push_back(std::move(expr));
			do
			{
				auto element = parse_expression();
				if (!element)
				{
					error("expected expression in tuple");
					break;
				}
				tuple->elements.push_back(std::move(element));
			} while (match(x::operator_t::comma_));
			expr = std::move(tuple);
		}

		if (!match(x::operator_t::rightparent_))
		{
			error("expected ')' after expression");
			return expr;
		}

		return expr;
	}
	else if (match(x::operator_t::leftbrace_))
	{
		auto object_expr = std::make_shared<x::object_expression>(prev().line(), prev().column());

		while (!check(x::operator_t::rightbrace_) && !is_at_end())
		{
			if (!check(x::token_t::identifier))
			{
				error("expected identifier in initializer");
				break;
			}

			auto member_name = get().value();

			if (!match(x::operator_t::colon_))
			{
				error("expected ':' after member name in initializer");
				break;
			}

			auto expr = parse_expression();
			if (!expr)
			{
				error("expected expression in initializer");
				break;
			}

			object_expr->members.push_back({member_name, expr});

			if (!match(x::operator_t::comma_))
			{
				break;
			}
		}

		if (!match(x::operator_t::rightbrace_))
		{
			error("expected '}' at the end of object initializer");
			return object_expr;
		}

		return object_expr;
	}
	else if (match(x::keyword_t::new_))
	{
		auto new_expr = std::make_shared<x::new_expression>(prev().line(), prev().column());

		new_expr->type = parse_type_node();
		if (!new_expr->type)
		{
			error("expected type in 'new' expression");
			return new_expr;
		}

		if (check(x::operator_t::leftparent_))
		{
			new_expr->arguments = parse_arguments();
		}

		return new_expr;
	}
	else if (match(x::keyword_t::cast_))
	{
		auto cast = std::make_shared<x::cast_expression>(prev().line(), prev().column());

		if (!match(x::operator_t::less_))
		{
			error("expected '<' after 'cast'");
			return cast;
		}

		cast->target_type = parse_type_node();
		if (!cast->target_type)
		{
			error("expected target type in cast expression");
			return cast;
		}

		if (!match(x::operator_t::gre_))
		{
			error("expected '>' after target type in cast expression");
			return cast;
		}

		if (!match(x::operator_t::leftparent_))
		{
			error("expected '(' after cast type");
			return cast;
		}

		cast->operand = parse_expression();
		if (!cast->operand)
		{
			error("expected an expression in cast");
			return cast;
		}

		if (!match(x::operator_t::rightparent_))
		{
			error("expected ')' after cast operand");
			return cast;
		}

		return cast;
	}
	else if (match(x::token_t::identifier))
	{
		auto identifier = std::make_shared<x::identifier_expression>(prev().line(), prev().column());
		identifier->name = prev().value();
		return identifier;
	}
	else if (check(x::keyword_t::func_))
	{
		return parse_closure();
	}

	return nullptr;
}

std::shared_ptr<x::expression> x::parser::parse_closure()
{
	if (!match(x::keyword_t::func_))
	{
		return nullptr;
	}

	auto closure_node = std::make_shared<x::closure_expression>(prev().line(), prev().column());

	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' after 'func' in closure declaration");
		return closure_node;
	}

	if (match(x::operator_t::leftbracket_))
	{
		while (!check(x::operator_t::rightbracket_) && !is_at_end())
		{
			if (!match(x::token_t::identifier))
			{
				error("expected identifier in closure capture list");
				break;
			}

			const auto captured = prev();
			closure_node->capture_list.push_back({captured.value(), captured.line(), captured.column()});

			if (!match(x::operator_t::comma_))
			{
				break;
			}
		}

		if (!match(x::operator_t::rightbracket_))
		{
			error("expected ']' at the end of closure capture list");
			return closure_node;
		}
		if (!check(x::operator_t::rightparent_))
			match(x::operator_t::comma_);
	}

	closure_node->parameters = parse_parameters();

	if (match(x::operator_t::sub_) && match(x::operator_t::gre_))
	{
		auto return_type = parse_tuple_type();
		if (!return_type)
		{
			error("expected return type after '->' in closure declaration");
			return closure_node;
		}
		closure_node->return_type = return_type;
	}
	else
	{
		closure_node->return_type = std::make_shared<x::base_type>(x::basetype_t::void_, peek().line(), peek().column());
	}

	if (check(x::operator_t::leftbrace_))
	{
		auto body = parse_block_statement();
		if (!body)
		{
			error("expected closure body after '{' in closure declaration");
			return closure_node;
		}
		closure_node->body = body;
	}
	else
	{
		error("expected closure body in closure declaration");
		return closure_node;
	}

	return closure_node;
}

x::access_modifier_t x::parser::parse_access_modifier()
{
	if (match(x::keyword_t::public_))
	{
		return access_modifier_t::public_;
	}
	else if (match(x::keyword_t::private_))
	{
		return access_modifier_t::private_;
	}
	else if (match(x::keyword_t::protected_))
	{
		return access_modifier_t::protected_;
	}

	return access_modifier_t::private_;
}

std::shared_ptr<x::attribute_node> x::parser::parse_attribute()
{
	if (match(x::operator_t::leftbracket_))
	{
		if (check(x::token_t::identifier))
		{
			const auto name = get();
			auto attribute_node = std::make_shared<x::attribute_node>(name.line(), name.column());
			attribute_node->name = name.value();

			if (match(x::operator_t::assign_))
			{
				attribute_node->argument = parse_expression();
			}

			if (!match(x::operator_t::rightbracket_))
			{
				error("expected ']' at the end of attribute");
				return attribute_node;
			}

			return attribute_node;
		}
	}

	return nullptr;
}

std::vector<std::shared_ptr<x::attribute_node>> x::parser::parse_attributes()
{
	std::vector<std::shared_ptr<x::attribute_node>> attributes;

	while (true)
	{
		auto attribute = parse_attribute();
		if (attribute)
		{
			attributes.push_back(attribute);
		}
		else
		{
			break;
		}
	}

	return attributes;
}

std::vector<std::shared_ptr<x::expression>> x::parser::parse_arguments()
{
	if (!match(x::operator_t::leftparent_))
	{
		error("expected '(' at the start of argument list");
		return {};
	}

	std::vector<std::shared_ptr<x::expression>> arguments;

	if (!check(x::operator_t::rightparent_))
	{
		do
		{
			auto argument = parse_expression();
			if (argument)
			{
				arguments.push_back(argument);
			}
			else
			{
				error("expected argument expression");
				break;
			}
		} while (match(x::operator_t::comma_));
	}

	if (!match(x::operator_t::rightparent_))
	{
		error("expected ')' at the end of argument list");
		return arguments;
	}

	return arguments;
}

std::shared_ptr<x::parameter_node> x::parser::parse_parameter()
{
	if (!match(x::token_t::identifier))
	{
		error("expected parameter name");
		return nullptr;
	}

	const auto name = prev();

	if (!match(x::operator_t::colon_))
	{
		error("expected ':' after parameter name");
		return nullptr;
	}

	auto type_node = parse_type_node();
	if (!type_node)
	{
		error("expected parameter type");
		return nullptr;
	}

	auto parameter_node = std::make_shared<x::parameter_node>(prev().line(), prev().column());
	parameter_node->name = name.value();
	parameter_node->name_line = name.line();
	parameter_node->name_column = name.column();
	parameter_node->type = type_node;
	return parameter_node;
}

std::vector<std::shared_ptr<x::parameter_node>> x::parser::parse_parameters()
{
	std::vector<std::shared_ptr<x::parameter_node>> parameters;

	if (!check(x::operator_t::rightparent_))
	{
		do
		{
			auto parameter = parse_parameter();
			if (parameter)
			{
				parameters.push_back(parameter);
			}
			else
			{
				error("expected parameter in parameter list");
				break;
			}
		} while (match(x::operator_t::comma_));
	}

	if (!match(x::operator_t::rightparent_))
	{
		error("expected ')' at the end of parameter list");
		return parameters;
	}

	return parameters;
}

x::token x::parser::get()
{
	if (is_at_end())
	{
		return x::token();
	}

	return _tokens[_current++];
}

x::token x::parser::prev() const
{
	if (_current == 0)
	{
		return x::token();
	}

	return _tokens[_current - 1];
}

x::token x::parser::peek() const
{
	if (_current >= _tokens.size())
	{
		return x::token();
	}

	return _tokens[_current];
}

bool x::parser::match(x::token_t type)
{
	if (check(type))
	{
		get();
		return true;
	}
	return false;
}

bool x::parser::match(x::keyword_t keyword)
{
	if (check(keyword))
	{
		get();
		return true;
	}
	return false;
}

bool x::parser::match(x::operator_t op)
{
	if (check(op))
	{
		get();
		return true;
	}
	return false;
}

bool x::parser::check(x::token_t type) const
{
	if (is_at_end())
	{
		return false;
	}

	return peek().type() == type;
}

bool x::parser::check(x::keyword_t keyword) const
{
	if (is_at_end())
	{
		return false;
	}

	return peek().is(keyword);
}

bool x::parser::check(x::operator_t op) const
{
	if (is_at_end())
	{
		return false;
	}

	return peek().is(op);
}

bool x::parser::is_at_end() const
{
	return _current >= _tokens.size() || _tokens[_current].is(x::token_t::end_of_file);
}

void x::parser::error(const std::string &message)
{
	_has_error = true;
	const auto &token = _tokens[_current < _tokens.size() ? _current : _tokens.size() - 1];
	if (_report)
		_report(token, message);
	else
		x::logger::log_error("parse", message, {std::string(token.path()), token.line(), token.column()});
}
