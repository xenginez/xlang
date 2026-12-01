#include "mir_node.h"

#include <algorithm>

// mir_type implementation
x::mir_type::mir_type(x::basetype_t base_type)
	: kind(x::type_kind_t::base_), base_type(base_type)
{
	switch (base_type)
	{
	case x::basetype_t::void_:
		name = "void";
		break;
	case x::basetype_t::bool_:
		name = "bool";
		break;
	case x::basetype_t::byte_:
		name = "byte";
		break;
	case x::basetype_t::int8_:
		name = "int8";
		break;
	case x::basetype_t::int16_:
		name = "int16";
		break;
	case x::basetype_t::int32_:
		name = "int32";
		break;
	case x::basetype_t::int64_:
		name = "int64";
		break;
	case x::basetype_t::uint8_:
		name = "uint8";
		break;
	case x::basetype_t::uint16_:
		name = "uint16";
		break;
	case x::basetype_t::uint32_:
		name = "uint32";
		break;
	case x::basetype_t::uint64_:
		name = "uint64";
		break;
	case x::basetype_t::float16_:
		name = "float16";
		break;
	case x::basetype_t::float32_:
		name = "float32";
		break;
	case x::basetype_t::float64_:
		name = "float64";
		break;
	case x::basetype_t::string_:
		name = "string";
		break;
	case x::basetype_t::object_:
		name = "object";
		break;
	case x::basetype_t::cptr_:
		name = "cptr";
		break;
	}
}

x::mir_type::mir_type(std::string_view name, x::type_kind_t kind)
	: name(name), kind(kind)
{
}

size_t x::mir_type::size() const
{
	if (kind == x::type_kind_t::base_)
	{
		switch (base_type)
		{
		case x::basetype_t::void_:
			return 0;
		case x::basetype_t::bool_:
			return 1;
		case x::basetype_t::byte_:
			return 1;
		case x::basetype_t::int8_:
			return 1;
		case x::basetype_t::int16_:
			return 2;
		case x::basetype_t::int32_:
			return 4;
		case x::basetype_t::int64_:
			return 8;
		case x::basetype_t::uint8_:
			return 1;
		case x::basetype_t::uint16_:
			return 2;
		case x::basetype_t::uint32_:
			return 4;
		case x::basetype_t::uint64_:
			return 8;
		case x::basetype_t::float16_:
			return 2;
		case x::basetype_t::float32_:
			return 4;
		case x::basetype_t::float64_:
			return 8;
		case x::basetype_t::string_:
			return 8; // pointer size
		case x::basetype_t::object_:
			return 8; // pointer size
		case x::basetype_t::cptr_:
			return sizeof(void *);
		}
	}
	else if (kind == x::type_kind_t::array_)
	{
		return 8; // array reference
	}
	else if (kind == x::type_kind_t::tuple_ || kind == x::type_kind_t::struct_)
	{
		size_t total = 0;
		for (const auto &elem : element_types)
		{
			total += elem->size();
		}
		return total;
	}
	else if (kind == x::type_kind_t::class_ || kind == x::type_kind_t::interface_)
	{
		return 8; // object reference
	}
	return 8; // default pointer size
}

bool x::mir_type::is_base() const
{
	return kind == x::type_kind_t::base_;
}

bool x::mir_type::is_void() const
{
	return kind == x::type_kind_t::base_ && base_type == x::basetype_t::void_;
}

bool x::mir_type::is_bool() const
{
	return kind == x::type_kind_t::base_ && base_type == x::basetype_t::bool_;
}

bool x::mir_type::is_signed() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::int8_:
	case x::basetype_t::int16_:
	case x::basetype_t::int32_:
	case x::basetype_t::int64_:
		return true;
	default:
		return false;
	}
}

bool x::mir_type::is_unsigned() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::byte_:
	case x::basetype_t::uint8_:
	case x::basetype_t::uint16_:
	case x::basetype_t::uint32_:
	case x::basetype_t::uint64_:
		return true;
	default:
		return false;
	}
}

bool x::mir_type::is_floating() const
{
	if (kind != x::type_kind_t::base_)
		return false;
	switch (base_type)
	{
	case x::basetype_t::float16_:
	case x::basetype_t::float32_:
	case x::basetype_t::float64_:
		return true;
	default:
		return false;
	}
}

bool x::mir_type::is_integer() const
{
	return is_signed() || is_unsigned();
}

bool x::mir_type::is_reference() const
{
	if (kind == x::type_kind_t::class_ ||
		kind == x::type_kind_t::interface_ ||
		kind == x::type_kind_t::array_)
	{
		return true;
	}
	if (kind == x::type_kind_t::base_)
	{
		return base_type == x::basetype_t::string_ || base_type == x::basetype_t::object_;
	}
	return false;
}

// mir_operand implementation
x::mir_operand::mir_operand(x::mirnode_t kind)
	: _kind(kind)
{
}

// mir_const_operand implementation
x::mir_const_operand::mir_const_operand()
	: mir_operand(x::mirnode_t::operand_const)
{
}

void x::mir_const_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_local_operand implementation
x::mir_local_operand::mir_local_operand(uint32_t index)
	: mir_operand(x::mirnode_t::operand_local), index(index)
{
}

void x::mir_local_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_param_operand implementation
x::mir_param_operand::mir_param_operand(uint32_t index)
	: mir_operand(x::mirnode_t::operand_param), index(index)
{
}

void x::mir_param_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_global_operand implementation
x::mir_global_operand::mir_global_operand()
	: mir_operand(x::mirnode_t::operand_global)
{
}

void x::mir_global_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_field_operand implementation
x::mir_field_operand::mir_field_operand()
	: mir_operand(x::mirnode_t::operand_field), index(0)
{
}

void x::mir_field_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_temp_operand implementation
x::mir_temp_operand::mir_temp_operand(uint32_t id)
	: mir_operand(x::mirnode_t::operand_temp), id(id)
{
}

void x::mir_temp_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_label_operand implementation
x::mir_label_operand::mir_label_operand()
	: mir_operand(x::mirnode_t::operand_label)
{
}

void x::mir_label_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_function_operand implementation
x::mir_function_operand::mir_function_operand()
	: mir_operand(x::mirnode_t::operand_function)
{
}

void x::mir_function_operand::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

// mir_node implementation
x::mir_node::mir_node(x::mirnode_t type)
	: _type(type)
{
}

// mir_instruction implementation
x::mir_instruction::mir_instruction(x::mirnode_t opcode)
	: mir_node(opcode)
{
}

void x::mir_instruction::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

bool x::mir_instruction::is_terminator() const
{
	switch (_type)
	{
	case x::mirnode_t::inst_ret:
	case x::mirnode_t::inst_jmp:
	case x::mirnode_t::inst_jz:
	case x::mirnode_t::inst_jnz:
	case x::mirnode_t::inst_throw:
	case x::mirnode_t::inst_rethrow:
	case x::mirnode_t::inst_ret_cleanup:
		return true;
	default:
		return false;
	}
}

bool x::mir_instruction::is_branch() const
{
	switch (_type)
	{
	case x::mirnode_t::inst_jmp:
	case x::mirnode_t::inst_jz:
	case x::mirnode_t::inst_jnz:
		return true;
	default:
		return false;
	}
}

bool x::mir_instruction::is_call() const
{
	switch (_type)
	{
	case x::mirnode_t::inst_call:
	case x::mirnode_t::inst_callvirt:
	case x::mirnode_t::inst_callnative:
		return true;
	default:
		return false;
	}
}

bool x::mir_instruction::has_side_effects() const
{
	switch (_type)
	{
	case x::mirnode_t::inst_store:
	case x::mirnode_t::inst_call:
	case x::mirnode_t::inst_callvirt:
	case x::mirnode_t::inst_callnative:
	case x::mirnode_t::inst_stelem:
	case x::mirnode_t::inst_stfield:
	case x::mirnode_t::inst_newobj:
	case x::mirnode_t::inst_newarr:
	case x::mirnode_t::inst_new_generator:
	case x::mirnode_t::inst_next_generator:
	case x::mirnode_t::inst_close_generator:
	case x::mirnode_t::inst_yield_generator:
	case x::mirnode_t::inst_throw:
	case x::mirnode_t::inst_rethrow:
		return true;
	default:
		return false;
	}
}

// mir_basic_block implementation
x::mir_basic_block::mir_basic_block(std::string_view name)
	: mir_node(x::mirnode_t::basic_block), _name(name)
{
}

void x::mir_basic_block::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

void x::mir_basic_block::add_instruction(std::shared_ptr<x::mir_instruction> inst)
{
	inst->set_parent(this);
	instructions.push_back(std::move(inst));
}

void x::mir_basic_block::insert_instruction(size_t index, std::shared_ptr<x::mir_instruction> inst)
{
	inst->set_parent(this);
	if (index >= instructions.size())
	{
		instructions.push_back(std::move(inst));
	}
	else
	{
		instructions.insert(instructions.begin() + index, std::move(inst));
	}
}

void x::mir_basic_block::remove_instruction(mir_instruction *inst)
{
	auto it = std::find_if(instructions.begin(), instructions.end(),
						   [inst](const std::shared_ptr<x::mir_instruction> &i)
						   { return i.get() == inst; });
	if (it != instructions.end())
	{
		(*it)->set_parent(nullptr);
		instructions.erase(it);
	}
}

x::mir_instruction *x::mir_basic_block::terminator() const
{
	if (instructions.empty())
		return nullptr;
	auto *last = instructions.back().get();
	return last->is_terminator() ? last : nullptr;
}

void x::mir_basic_block::add_predecessor(mir_basic_block *block)
{
	if (std::find(_predecessors.begin(), _predecessors.end(), block) == _predecessors.end())
	{
		_predecessors.push_back(block);
	}
}

void x::mir_basic_block::add_successor(mir_basic_block *block)
{
	if (std::find(_successors.begin(), _successors.end(), block) == _successors.end())
	{
		_successors.push_back(block);
	}
}

// mir_function implementation
x::mir_function::mir_function(std::string_view name)
	: mir_node(x::mirnode_t::function), _name(name), _fullname(name)
{
}

void x::mir_function::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

x::mir_basic_block *x::mir_function::entry_block() const
{
	return blocks.empty() ? nullptr : blocks.front().get();
}

x::mir_basic_block *x::mir_function::create_basic_block(std::string_view name)
{
	const auto id = next_block_id();
	std::string block_name = name.empty() ? "bb" + std::to_string(id) : std::string(name);
	auto block = std::make_shared<mir_basic_block>(block_name);
	block->id = id;
	block->set_parent(this);
	blocks.push_back(block);
	return block.get();
}

void x::mir_function::add_basic_block(std::shared_ptr<x::mir_basic_block> block)
{
	block->id = next_block_id();
	block->set_parent(this);
	blocks.push_back(std::move(block));
}

void x::mir_function::remove_basic_block(mir_basic_block *block)
{
	auto it = std::find_if(blocks.begin(), blocks.end(),
						   [block](const std::shared_ptr<x::mir_basic_block> &b)
						   { return b.get() == block; });
	if (it != blocks.end())
	{
		(*it)->set_parent(nullptr);
		blocks.erase(it);
	}
}

std::shared_ptr<x::mir_local_operand> x::mir_function::create_local(std::string_view name, std::shared_ptr<x::mir_type> type)
{
	auto local = std::make_shared<x::mir_local_operand>(static_cast<uint32_t>(locals.size()));
	local->name = name;
	local->set_type(type);
	locals.push_back(local);
	return local;
}

std::shared_ptr<x::mir_temp_operand> x::mir_function::create_temp(std::shared_ptr<x::mir_type> type)
{
	auto temp = std::make_shared<x::mir_temp_operand>(next_temp_id());
	temp->set_type(type);
	return temp;
}

// mir_module implementation
x::mir_module::mir_module(std::string_view name)
	: mir_node(x::mirnode_t::module), _name(name)
{
	init_builtin_types();
}

void x::mir_module::accept(mir_visitor &visitor)
{
	visitor.visit(*this);
}

void x::mir_module::init_builtin_types()
{
	type_void = std::make_shared<mir_type>(x::basetype_t::void_);
	type_bool = std::make_shared<mir_type>(x::basetype_t::bool_);
	type_byte = std::make_shared<mir_type>(x::basetype_t::byte_);
	type_int8 = std::make_shared<mir_type>(x::basetype_t::int8_);
	type_int16 = std::make_shared<mir_type>(x::basetype_t::int16_);
	type_int32 = std::make_shared<mir_type>(x::basetype_t::int32_);
	type_int64 = std::make_shared<mir_type>(x::basetype_t::int64_);
	type_uint8 = std::make_shared<mir_type>(x::basetype_t::uint8_);
	type_uint16 = std::make_shared<mir_type>(x::basetype_t::uint16_);
	type_uint32 = std::make_shared<mir_type>(x::basetype_t::uint32_);
	type_uint64 = std::make_shared<mir_type>(x::basetype_t::uint64_);
	type_float16 = std::make_shared<mir_type>(x::basetype_t::float16_);
	type_float32 = std::make_shared<mir_type>(x::basetype_t::float32_);
	type_float64 = std::make_shared<mir_type>(x::basetype_t::float64_);
	type_string = std::make_shared<mir_type>(x::basetype_t::string_);
	type_object = std::make_shared<mir_type>(x::basetype_t::object_);

	types["void"] = type_void;
	types["bool"] = type_bool;
	types["byte"] = type_byte;
	types["int8"] = type_int8;
	types["int16"] = type_int16;
	types["int32"] = type_int32;
	types["int64"] = type_int64;
	types["uint8"] = type_uint8;
	types["uint16"] = type_uint16;
	types["uint32"] = type_uint32;
	types["uint64"] = type_uint64;
	types["float16"] = type_float16;
	types["float32"] = type_float32;
	types["float64"] = type_float64;
	types["string"] = type_string;
	types["object"] = type_object;
	types["cptr"] = std::make_shared<mir_type>(x::basetype_t::cptr_);
}

void x::mir_module::add_function(std::shared_ptr<x::mir_function> func)
{
	func->set_parent(this);
	functions.push_back(std::move(func));
}

void x::mir_module::add_type(std::shared_ptr<x::mir_type> type)
{
	types[type->name] = type;
}

x::mir_function *x::mir_module::find_function(std::string_view fullname) const
{
	for (const auto &func : functions)
	{
		if (func->fullname() == fullname)
		{
			return func.get();
		}
	}
	return nullptr;
}

std::shared_ptr<x::mir_type> x::mir_module::find_type(std::string_view name) const
{
	auto it = types.find(std::string(name));
	return it != types.end() ? it->second : nullptr;
}

// mir_builder implementation
x::mir_builder::mir_builder(x::mir_function *func)
	: _function(func)
{
}

void x::mir_builder::set_insert_point(x::mir_basic_block *block)
{
	_current_block = block;
}

std::pair<std::size_t, std::size_t> x::mir_builder::exchange_location(std::size_t line, std::size_t column)
{
	return std::exchange(_location, {line, column});
}

std::shared_ptr<x::mir_instruction> x::mir_builder::insert_instruction(std::shared_ptr<x::mir_instruction> inst)
{
	if (_current_block)
	{
		inst->set_location(_location.first, _location.second);
		_current_block->add_instruction(inst);
	}
	return inst;
}

std::shared_ptr<x::mir_temp_operand> x::mir_builder::create_result(std::shared_ptr<x::mir_instruction> inst, std::shared_ptr<x::mir_type> type)
{
	auto temp = _function->create_temp(type);
	temp->def = inst.get();
	inst->result = temp;
	inst->result_type = type;
	return temp;
}

// Terminators
std::shared_ptr<x::mir_instruction> x::mir_builder::create_ret()
{
	auto inst = std::make_shared<x::mir_instruction>(x::mirnode_t::inst_ret);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_ret(std::shared_ptr<x::mir_operand> value)
{
	auto inst = std::make_shared<x::mir_instruction>(x::mirnode_t::inst_ret);
	inst->operands.push_back(value);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_jmp(x::mir_basic_block *target)
{
	auto inst = std::make_shared<x::mir_instruction>(x::mirnode_t::inst_jmp);
	inst->operands.push_back(create_label(target));
	if (_current_block)
	{
		_current_block->add_successor(target);
		target->add_predecessor(_current_block);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_jz(std::shared_ptr<x::mir_operand> cond, x::mir_basic_block *true_block, x::mir_basic_block *false_block)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_jz);
	inst->operands.push_back(cond);
	inst->operands.push_back(create_label(true_block));
	inst->operands.push_back(create_label(false_block));
	if (_current_block)
	{
		_current_block->add_successor(true_block);
		_current_block->add_successor(false_block);
		true_block->add_predecessor(_current_block);
		false_block->add_predecessor(_current_block);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_jnz(std::shared_ptr<x::mir_operand> cond, mir_basic_block *true_block, mir_basic_block *false_block)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_jnz);
	inst->operands.push_back(cond);
	inst->operands.push_back(create_label(true_block));
	inst->operands.push_back(create_label(false_block));
	if (_current_block)
	{
		_current_block->add_successor(true_block);
		_current_block->add_successor(false_block);
		true_block->add_predecessor(_current_block);
		false_block->add_predecessor(_current_block);
	}
	return insert_instruction(inst);
}

// Memory operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_alloca(std::shared_ptr<x::mir_type> type, std::string_view name)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_alloca);
	inst->result_type = type;
	auto local = _function->create_local(name, type);
	inst->result = local;
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_load(std::shared_ptr<x::mir_operand> ptr)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_load);
	inst->operands.push_back(ptr);
	create_result(inst, ptr->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_store(std::shared_ptr<x::mir_operand> ptr, std::shared_ptr<x::mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_store);
	inst->operands.push_back(ptr);
	inst->operands.push_back(value);
	return insert_instruction(inst);
}

// Arithmetic operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_add(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_add);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_sub(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_sub);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_mul(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_mul);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_div(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_div);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_mod(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_mod);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_neg(std::shared_ptr<x::mir_operand> operand)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_neg);
	inst->operands.push_back(operand);
	create_result(inst, operand->type());
	return insert_instruction(inst);
}

// Bitwise operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_and(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_and);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_or(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_or);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_xor(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_xor);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_not(std::shared_ptr<x::mir_operand> operand)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_not);
	inst->operands.push_back(operand);
	create_result(inst, operand->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_shl(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_shl);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_shr(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_shr);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	create_result(inst, lhs->type());
	return insert_instruction(inst);
}

// Comparison operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_cmp(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_cmp);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	// cmp returns int32 (-1, 0, 1)
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_int32);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_eq(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_eq);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_ne(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_ne);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_lt(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_lt);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_le(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_le);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_gt(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_gt);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_ge(std::shared_ptr<x::mir_operand> lhs, std::shared_ptr<x::mir_operand> rhs)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_ge);
	inst->operands.push_back(lhs);
	inst->operands.push_back(rhs);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_bool);
	}
	return insert_instruction(inst);
}

// Type conversions
std::shared_ptr<x::mir_instruction> x::mir_builder::create_conv(std::shared_ptr<x::mir_operand> value, std::shared_ptr<x::mir_type> target_type)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_conv);
	inst->operands.push_back(value);
	create_result(inst, target_type);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_cast(std::shared_ptr<x::mir_operand> value,
	std::shared_ptr<x::mir_type> target_type, x::cast_mode mode, bool dynamic)
{
	auto operation = dynamic ? mirnode_t::inst_dynamic_cast : mirnode_t::inst_cast;
	if (mode == x::cast_mode::test_)
		operation = dynamic ? mirnode_t::inst_dynamic_is : mirnode_t::inst_type_test;
	else if (mode == x::cast_mode::nullable_)
		operation = dynamic ? mirnode_t::inst_dynamic_as : mirnode_t::inst_trycast;
	auto inst = std::make_shared<mir_instruction>(operation);
	inst->operands.push_back(value);
	inst->type_operand = target_type;
	create_result(inst, mode == x::cast_mode::test_ ? _function->parent()->type_bool : target_type);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_typeof(std::shared_ptr<mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_typeof);
	inst->operands.push_back(std::move(value));
	create_result(inst, _function->parent()->type_string);
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_stringify(std::shared_ptr<mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_stringify);
	inst->operands.push_back(std::move(value));
	create_result(inst, _function->parent()->type_string);
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_coroutine(mirnode_t operation, mir_function *target, std::shared_ptr<mir_type> type,
	const std::vector<std::shared_ptr<mir_operand>> &arguments)
{
	auto inst = std::make_shared<mir_instruction>(operation);
	inst->operands.push_back(create_function_ref(target));
	inst->operands.insert(inst->operands.end(), arguments.begin(), arguments.end());
	create_result(inst, std::move(type));
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_await(std::shared_ptr<mir_operand> task)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_await_task);
	const auto &result = task->type()->return_type;
	if (!result->is_void())
		create_result(inst, result);
	inst->operands.push_back(std::move(task));
	return insert_instruction(inst)->result;
}

void x::mir_builder::create_yield(std::shared_ptr<mir_operand> value, mir_basic_block *on_close)
{
	auto inst = std::make_shared<mir_instruction>(value ? mirnode_t::inst_yield_generator : mirnode_t::inst_yield_task);
	if (value)
	{
		inst->operands.push_back(std::move(value));
		inst->operands.push_back(create_label(on_close));
		_current_block->add_successor(on_close);
		on_close->add_predecessor(_current_block);
	}
	insert_instruction(std::move(inst));
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_generator_operation(mirnode_t operation, std::shared_ptr<mir_operand> generator)
{
	auto inst = std::make_shared<mir_instruction>(operation);
	if (operation == mirnode_t::inst_next_generator)
		create_result(inst, _function->parent()->type_bool);
	else if (operation == mirnode_t::inst_generator_current)
		create_result(inst, generator->type()->return_type);
	inst->operands.push_back(std::move(generator));
	return insert_instruction(std::move(inst))->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_dynamic_field_load(
	std::shared_ptr<mir_operand> object, std::string_view name)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_ld_dynamic_field);
	inst->operands = {std::move(object), create_const_string(name)};
	create_result(inst, _function->parent()->type_object);
	return insert_instruction(inst)->result;
}

void x::mir_builder::create_dynamic_field_store(std::shared_ptr<mir_operand> object,
	std::string_view name, std::shared_ptr<mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_st_dynamic_field);
	inst->operands = {std::move(object), create_const_string(name), std::move(value)};
	insert_instruction(inst);
}

// Function calls
std::shared_ptr<x::mir_instruction> x::mir_builder::create_call(x::mir_function *callee, const std::vector<std::shared_ptr<x::mir_operand>> &args)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_call);
	inst->operands.push_back(create_function_ref(callee));
	for (const auto &arg : args)
	{
		inst->operands.push_back(arg);
	}
	if (callee->return_type && !callee->return_type->is_void())
	{
		create_result(inst, callee->return_type);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_callvirt(std::shared_ptr<x::mir_operand> object, x::mir_function *callee, const std::vector<std::shared_ptr<x::mir_operand>> &args)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_callvirt);
	inst->operands.push_back(object);
	inst->operands.push_back(create_function_ref(callee));
	for (const auto &arg : args)
	{
		inst->operands.push_back(arg);
	}
	if (callee->return_type && !callee->return_type->is_void())
	{
		create_result(inst, callee->return_type);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_callnative(std::string_view name, const std::vector<std::shared_ptr<x::mir_operand>> &args, std::shared_ptr<x::mir_type> return_type)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_callnative);
	auto func_ref = std::make_shared<mir_function_operand>();
	func_ref->fullname = name;
	inst->operands.push_back(func_ref);
	for (const auto &arg : args)
	{
		inst->operands.push_back(arg);
	}
	if (return_type && !return_type->is_void())
	{
		create_result(inst, return_type);
	}
	return insert_instruction(inst);
}

// Object operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_newobj(std::shared_ptr<x::mir_type> type, const std::vector<std::shared_ptr<x::mir_operand>> &args)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_newobj);
	for (const auto &arg : args)
	{
		inst->operands.push_back(arg);
	}
	create_result(inst, type);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_ldfield(std::shared_ptr<x::mir_operand> object, uint32_t field_index)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_ldfield);
	inst->operands.push_back(object);
	auto idx = std::make_shared<mir_const_operand>();
	idx->value = static_cast<int64_t>(field_index);
	inst->operands.push_back(idx);

	// Get field type from object type
	auto obj_type = object->type();
	if (obj_type && field_index < obj_type->fields.size())
	{
		create_result(inst, obj_type->fields[field_index].type.lock());
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_stfield(std::shared_ptr<x::mir_operand> object, uint32_t field_index, std::shared_ptr<x::mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_stfield);
	inst->operands.push_back(object);
	auto idx = std::make_shared<mir_const_operand>();
	idx->value = static_cast<int64_t>(field_index);
	inst->operands.push_back(idx);
	inst->operands.push_back(value);
	return insert_instruction(inst);
}

// Array operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_newarr(std::shared_ptr<x::mir_type> array_type, std::shared_ptr<x::mir_operand> size)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_newarr);
	inst->operands.push_back(size);

	create_result(inst, std::move(array_type));
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_ldelem(std::shared_ptr<x::mir_operand> array, std::shared_ptr<x::mir_operand> index)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_ldelem);
	inst->operands.push_back(array);
	inst->operands.push_back(index);
	auto arr_type = array->type();
	if (arr_type && arr_type->element_type)
	{
		create_result(inst, arr_type->element_type);
	}
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_stelem(std::shared_ptr<x::mir_operand> array, std::shared_ptr<x::mir_operand> index, std::shared_ptr<x::mir_operand> value)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_stelem);
	inst->operands.push_back(array);
	inst->operands.push_back(index);
	inst->operands.push_back(value);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_arrlen(std::shared_ptr<x::mir_operand> array)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_arrlen);
	inst->operands.push_back(array);
	if (_function && _function->parent())
	{
		create_result(inst, _function->parent()->type_int32);
	}
	return insert_instruction(inst);
}

// SSA operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_phi(std::shared_ptr<x::mir_type> type)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_phi);
	create_result(inst, type);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_select(std::shared_ptr<x::mir_operand> cond, std::shared_ptr<x::mir_operand> true_val, std::shared_ptr<x::mir_operand> false_val)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_select);
	inst->operands.push_back(cond);
	inst->operands.push_back(true_val);
	inst->operands.push_back(false_val);
	create_result(inst, true_val->type());
	return insert_instruction(inst);
}

// Exception operations
std::shared_ptr<x::mir_instruction> x::mir_builder::create_throw(std::shared_ptr<x::mir_operand> exception)
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_throw);
	inst->operands.push_back(exception);
	return insert_instruction(inst);
}

std::shared_ptr<x::mir_instruction> x::mir_builder::create_rethrow()
{
	auto inst = std::make_shared<mir_instruction>(x::mirnode_t::inst_rethrow);
	return insert_instruction(inst);
}

void x::mir_builder::create_exception_control(mirnode_t opcode, mir_basic_block *target)
{
	auto inst = std::make_shared<mir_instruction>(opcode);
	if (target)
		inst->operands.push_back(create_label(target));
	insert_instruction(inst);
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_caught_exception()
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_caught_exception);
	create_result(inst, _function->parent()->type_object);
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_exception_matches(
	std::shared_ptr<x::mir_operand> value, std::shared_ptr<x::mir_type> type)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_exception_matches);
	inst->operands.push_back(std::move(value));
	inst->type_operand = std::move(type);
	create_result(inst, _function->parent()->type_bool);
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_tuple(std::shared_ptr<mir_type> type,
	std::vector<std::shared_ptr<mir_operand>> elements)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_newtuple);
	inst->operands = std::move(elements);
	create_result(inst, std::move(type));
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_tuple_element(std::shared_ptr<mir_operand> tuple, std::size_t index)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_ldtuple);
	create_result(inst, tuple->type()->element_types.at(index));
	inst->operands.push_back(std::move(tuple));
	inst->operands.push_back(create_const_int(index, _function->parent()->type_int32));
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_closure(mir_function *target, std::shared_ptr<mir_type> signature,
	const std::vector<std::shared_ptr<mir_operand>> &captures)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_newclosure);
	inst->operands.push_back(create_function_ref(target));
	inst->operands.insert(inst->operands.end(), captures.begin(), captures.end());
	create_result(inst, std::move(signature));
	return insert_instruction(inst)->result;
}

std::shared_ptr<x::mir_operand> x::mir_builder::create_indirect_call(std::shared_ptr<mir_operand> callee,
	const std::vector<std::shared_ptr<mir_operand>> &arguments)
{
	auto inst = std::make_shared<mir_instruction>(mirnode_t::inst_call_indirect);
	const auto &result = callee->type()->return_type;
	inst->operands.push_back(std::move(callee));
	inst->operands.insert(inst->operands.end(), arguments.begin(), arguments.end());
	if (!result->is_void())
		create_result(inst, result);
	return insert_instruction(inst)->result;
}

// Operand creation helpers
std::shared_ptr<x::mir_const_operand> x::mir_builder::create_const_bool(bool value)
{
	auto op = std::make_shared<mir_const_operand>();
	op->value = value;
	if (_function && _function->parent())
	{
		op->set_type(_function->parent()->type_bool);
	}
	return op;
}

std::shared_ptr<x::mir_const_operand> x::mir_builder::create_const_int(int64_t value, std::shared_ptr<x::mir_type> type)
{
	auto op = std::make_shared<mir_const_operand>();
	op->value = value;
	op->set_type(type);
	return op;
}

std::shared_ptr<x::mir_const_operand> x::mir_builder::create_const_uint(uint64_t value, std::shared_ptr<x::mir_type> type)
{
	auto op = std::make_shared<mir_const_operand>();
	op->value = value;
	op->set_type(type);
	return op;
}

std::shared_ptr<x::mir_const_operand> x::mir_builder::create_const_float(double value, std::shared_ptr<x::mir_type> type)
{
	auto op = std::make_shared<mir_const_operand>();
	op->value = value;
	op->set_type(type);
	return op;
}

std::shared_ptr<x::mir_const_operand> x::mir_builder::create_const_string(std::string_view value)
{
	auto op = std::make_shared<mir_const_operand>();
	op->value = std::string(value);
	if (_function && _function->parent())
	{
		op->set_type(_function->parent()->type_string);
	}
	return op;
}

std::shared_ptr<x::mir_label_operand> x::mir_builder::create_label(x::mir_basic_block *block)
{
	auto op = std::make_shared<mir_label_operand>();
	op->block = block;
	return op;
}

std::shared_ptr<x::mir_function_operand> x::mir_builder::create_function_ref(x::mir_function *func)
{
	auto op = std::make_shared<mir_function_operand>();
	op->function = func;
	op->fullname = func->fullname();
	return op;
}
