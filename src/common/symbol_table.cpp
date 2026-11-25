#include "symbol_table.h"

#include <format>

#include "logger.h"

namespace
{
	static std::map<std::string, int> type_rank = {
		{"bool", 1},
		{"int8", 2},
		{"uint8", 2},
		{"int16", 3},
		{"uint16", 3},
		{"int32", 4},
		{"uint32", 4},
		{"int64", 5},
		{"uint64", 5},
		{"float16", 6},
		{"float32", 7},
		{"float64", 8},
	};
}

x::type_info::type_info(std::string_view name, x::type_kind_t kind)
	: name(name), kind(kind)
{
}

x::scope_info::scope_info(scope_info *parent, std::string_view name, std::string_view path)
	: _parent(parent), _name(name), _path(path)
{
}

x::scope_info *x::scope_info::parent() const
{
	return _parent;
}

std::string_view x::scope_info::name() const
{
	return _name;
}

std::string_view x::scope_info::path() const
{
	if (!_path.empty())
	{
		return _path;
	}

	if (_parent != nullptr)
	{
		return _parent->path();
	}

	return std::string_view();
}

std::string x::scope_info::fullname() const
{
	if (_parent != nullptr)
	{
		if (_name.empty())
		{
			return _parent->fullname();
		}
		else
		{
			auto parent_fullname = _parent->fullname();
			if (!parent_fullname.empty())
				return std::format("{}.{}", parent_fullname, _name);
		}
	}

	return _name;
}

std::string x::scope_info::fullname(std::string_view name) const
{
	if (_parent != nullptr)
	{
		auto parent_fullname = _parent->fullname();
		if (!parent_fullname.empty())
			return std::format("{}.{}.{}", parent_fullname, _name, name);
	}

	if (!_name.empty())
		return std::format("{}.{}", _name, name);

	return std::string(name);
}

const std::vector<std::shared_ptr<x::symbol_info>> &x::scope_info::symbols() const
{
	return _symbols;
}

bool x::scope_info::insert(std::shared_ptr<x::symbol_info> symbol)
{
	if (lookup(symbol->name) != nullptr)
	{
		return false;
	}

	_symbols.push_back(symbol);

	return true;
}

std::shared_ptr<x::symbol_info> x::scope_info::lookup(std::string_view name, bool recursive) const
{
	auto it = std::find_if(_symbols.begin(), _symbols.end(),
						   [&name](const std::shared_ptr<x::symbol_info> &sym)
						   { return sym->name == name; });
	if (it != _symbols.end())
	{
		return *it;
	}
	else if (recursive && _parent != nullptr)
	{
		return _parent->lookup(name, true);
	}
	return nullptr;
}

std::vector<std::shared_ptr<x::symbol_info>> x::scope_info::lookup_all(std::string_view name, bool recursive) const
{
	std::vector<std::shared_ptr<x::symbol_info>> results;
	for (const auto &sym : _symbols)
	{
		if (sym->name == name)
		{
			results.push_back(sym);
		}
	}
	if (recursive && _parent != nullptr)
	{
		auto parent_results = _parent->lookup_all(name, true);
		results.insert(results.end(), parent_results.begin(), parent_results.end());
	}
	return results;
}

x::symbol_info::symbol_info(std::string_view name, x::symbol_kind_t kind)
	: name(name), kind(kind), type(nullptr), declaration(nullptr),
	  access_modifier(x::access_modifier_t::private_), qualified(x::qualified_t::none_),
	  line(0), column(0)
{
}

x::symbol_table::symbol_table()
	: _global_scope(std::make_unique<scope_info>(nullptr))
{
	_scope_stack.push(_global_scope.get());

	builtin_types();
}

x::scope_info *x::symbol_table::enter_scope(std::string_view name, std::string_view path)
{
	auto fullname = current_scope()->fullname(name);

	auto it = _scopes.find(std::string(name));
	if (it != _scopes.end())
	{
		_scope_stack.push(it->second.get());
		return current_scope();
	}
	it = _scopes.find(current_scope()->fullname(name));
	if (it != _scopes.end())
	{
		_scope_stack.push(it->second.get());
		return current_scope();
	}

	auto new_scope = std::make_shared<scope_info>(current_scope(), name, path);
	_scopes[fullname] = new_scope;
	_scope_stack.push(new_scope.get());

	return current_scope();
}

void x::symbol_table::exit_scope()
{
	_scope_stack.pop();
}

x::scope_info *x::symbol_table::find_scope(std::string_view name) const
{
	auto fullname = current_scope()->fullname(name);

	auto it = _scopes.find(std::string(name));
	if (it != _scopes.end())
	{
		return it->second.get();
	}

	it = _scopes.find(fullname);
	if (it != _scopes.end())
	{
		return it->second.get();
	}

	return nullptr;
}

x::scope_info *x::symbol_table::global_scope() const
{
	return _global_scope.get();
}

x::scope_info *x::symbol_table::current_scope() const
{
	return _scope_stack.top();
}

bool x::symbol_table::insert_type(std::shared_ptr<x::type_info> type)
{
	auto result = _types.emplace(type->name, type);
	return result.second;
}

bool x::symbol_table::insert_symbol(std::shared_ptr<x::symbol_info> symbol)
{
	return current_scope()->insert(symbol);
}

std::shared_ptr<x::type_info> x::symbol_table::lookup_type(std::string_view name)
{
	auto it = _types.find(name);
	if (it != _types.end())
	{
		return it->second;
	}
	return nullptr;
}

std::shared_ptr<x::symbol_info> x::symbol_table::lookup_symbol(std::string_view name, bool recursive) const
{
	return current_scope()->lookup(name, recursive);
}

std::vector<std::shared_ptr<x::symbol_info>> x::symbol_table::lookup_symbol_all(std::string_view name, bool recursive) const
{
	return current_scope()->lookup_all(name, recursive);
}

void x::symbol_table::insert_type_cache(const std::shared_ptr<x::ast_node> &node, const std::shared_ptr<x::type_info> &type)
{
	_type_caches[node] = type;
}

void x::symbol_table::insert_symbol_cache(const std::shared_ptr<x::ast_node> &node, const std::shared_ptr<x::symbol_info> &sym)
{
	_symbol_caches[node] = sym;
}

std::shared_ptr<x::type_info> x::symbol_table::lookup_type_cache(const std::shared_ptr<x::ast_node> &node)
{
	auto it = _type_caches.find(node);
	if (it != _type_caches.end())
	{
		return it->second;
	}
	return nullptr;
}

std::shared_ptr<x::symbol_info> x::symbol_table::lookup_symbol_cache(const std::shared_ptr<x::ast_node> &node)
{
	auto it = _symbol_caches.find(node);
	if (it != _symbol_caches.end())
	{
		return it->second;
	}
	return nullptr;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_enum(const std::shared_ptr<x::enum_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::enum_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	auto enum_type = std::make_shared<x::type_info>(sym->fullname, x::type_kind_t::enum_);
	enum_type->type = ast_node;
	enum_type->size = 4;
	_types[enum_type->name] = enum_type;

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_using(const std::shared_ptr<x::using_node> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::using_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = x::access_modifier_t::public_;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);
	sym->parent_scope = current_scope();

	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_class(const std::shared_ptr<x::class_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::class_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_variable(const std::shared_ptr<x::variable_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::variable_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);
	sym->parent_scope = current_scope();

	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_function(const std::shared_ptr<x::function_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::function_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_operator(const std::shared_ptr<x::operator_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::operator_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_template(const std::shared_ptr<x::template_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::template_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_interface(const std::shared_ptr<x::interface_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::interface_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_namespace(const std::shared_ptr<x::namespace_declaration> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::namespace_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = ast_node->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_local(const std::shared_ptr<x::local_statement> &ast_node)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::local_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = x::access_modifier_t::private_;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);
	sym->parent_scope = current_scope();

	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_closure(const std::shared_ptr<x::closure_expression> &ast_node)
{
	auto uuid = anonymous_name("closure", ast_node);
	auto sym = std::make_shared<x::symbol_info>(uuid, x::symbol_kind_t::closure_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = x::access_modifier_t::private_;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(uuid);

	sym->parent_scope = current_scope();
	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_enumvalue(const std::shared_ptr<x::enumvalue_node> &ast_node, const std::shared_ptr<x::symbol_info> &enum_symbol)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::value_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = enum_symbol->access_modifier;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);
	sym->parent_scope = current_scope();

	insert_symbol(sym);

	return sym;
}

std::shared_ptr<x::symbol_info> x::symbol_table::create_parameter(const std::shared_ptr<x::parameter_node> &ast_node, const std::shared_ptr<x::symbol_info> &function_symbol)
{
	auto sym = std::make_shared<x::symbol_info>(ast_node->name, x::symbol_kind_t::variable_);
	sym->type = nullptr;
	sym->declaration = ast_node;
	sym->access_modifier = x::access_modifier_t::private_;
	sym->line = ast_node->line();
	sym->column = ast_node->column();
	sym->fullname = current_scope()->fullname(ast_node->name);
	sym->parent_scope = current_scope();

	insert_symbol(sym);

	return sym;
}

std::string x::symbol_table::anonymous_name(std::string_view prefix, const std::shared_ptr<x::ast_node> &block) const
{
	if (block)
	{
		return std::format("{}_{}_{}_{}", prefix, current_scope()->path(), block->line(), block->column());
	}
	return std::string();
}

bool x::symbol_table::is_same_type(const std::shared_ptr<x::type_info> &a, const std::shared_ptr<x::type_info> &b) const
{
	if (a == nullptr || b == nullptr)
		return false;

	return a == b;
}

bool x::symbol_table::can_implicit_convert(const std::shared_ptr<x::type_info> &from, const std::shared_ptr<x::type_info> &to) const
{
	if (is_same_type(from, to))
		return true;

	if (from->kind == x::type_kind_t::base_ && to->kind == x::type_kind_t::base_)
	{
		auto from_rank_it = type_rank.find(from->name);
		auto to_rank_it = type_rank.find(to->name);
		if (from_rank_it != type_rank.end() && to_rank_it != type_rank.end())
		{
			return from_rank_it->second <= to_rank_it->second;
		}
	}

	return false;
}

std::shared_ptr<x::symbol_info> x::symbol_table::select_template_specialization(std::shared_ptr<x::type_info> &specialization_type) const
{
	/// TODO: 暂不处理模板
	return nullptr;
}

void x::symbol_table::builtin_types()
{
#define BUILTIN_TYPE(NAME, SIZE)                                                     \
	auto NAME##_type = std::make_shared<x::type_info>(#NAME, x::type_kind_t::base_); \
	NAME##_type->size = SIZE;                                                        \
	NAME##_type->type = nullptr;                                                     \
	_types[#NAME] = NAME##_type;

	BUILTIN_TYPE(void, 0)
	BUILTIN_TYPE(bool, 1)
	BUILTIN_TYPE(byte, 1)
	BUILTIN_TYPE(int8, 1)
	BUILTIN_TYPE(int16, 2)
	BUILTIN_TYPE(int32, 4)
	BUILTIN_TYPE(int64, 8)
	BUILTIN_TYPE(uint8, 1)
	BUILTIN_TYPE(uint16, 2)
	BUILTIN_TYPE(uint32, 4)
	BUILTIN_TYPE(uint64, 8)
	BUILTIN_TYPE(float16, 2)
	BUILTIN_TYPE(float32, 4)
	BUILTIN_TYPE(float64, 8)
	BUILTIN_TYPE(string, sizeof(void *))
	BUILTIN_TYPE(object, sizeof(void *))
	BUILTIN_TYPE(cptr, sizeof(void *))

#undef BUILTIN_TYPE
}
