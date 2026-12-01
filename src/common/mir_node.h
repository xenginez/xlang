/*!
 * \file	mir_node.h
 *
 * \author	ZhengYuanQing
 * \date	2026/02/28
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <map>
#include <memory>
#include <vector>
#include <string>
#include <variant>
#include <utility>

#include "global.h"

namespace x
{
	class mir_visitor;

	class mir_node;
	class mir_type;
	class mir_module;
	class mir_function;
	class mir_basic_block;
	class mir_instruction;
	class mir_operand;

	struct mir_field
	{
		std::string name;
		std::weak_ptr<mir_type> type;
		bool is_mutable;
		access_modifier_t access = access_modifier_t::private_;
	};

	struct mir_interface_binding
	{
		std::shared_ptr<mir_type> type;
		std::vector<mir_function *> methods;
	};

	// MIR type system
	class mir_type : public std::enable_shared_from_this<mir_type>
	{
	public:
		mir_type(x::basetype_t base_type);
		mir_type(std::string_view name, x::type_kind_t kind);
		~mir_type() = default;

	public:
		size_t size() const;
		bool is_base() const;
		bool is_void() const;
		bool is_bool() const;
		bool is_signed() const;
		bool is_unsigned() const;
		bool is_floating() const;
		bool is_integer() const;
		bool is_reference() const;

	public:
		std::string name;
		std::string display_name;
		x::type_kind_t kind;
		x::basetype_t base_type = x::basetype_t::void_;
		bool is_abstract = false;
		bool is_final = false;
		std::vector<std::int32_t> enum_values;
		std::map<std::string, std::int32_t> enum_members;
		std::string imported_enum_module;
		std::string enum_symbol;
		bool enum_exported = false;

		// for array type
		size_t dimensions = 0;
		std::shared_ptr<mir_type> element_type;

		// for tuple type
		std::vector<std::shared_ptr<mir_type>> element_types;

		// for function type
		std::shared_ptr<mir_type> return_type;
		std::vector<std::shared_ptr<mir_type>> param_types;

		// for class/struct type
		std::shared_ptr<mir_type> base_class;
		std::vector<std::shared_ptr<mir_type>> interfaces;
		std::vector<mir_field> fields;
		std::vector<mir_function *> virtual_methods;
		std::vector<mir_function *> class_methods;
		std::vector<mir_function *> interface_methods;
		std::vector<std::shared_ptr<mir_type>> interface_bases;
		std::string imported_object_module;
		std::string object_symbol;
		bool object_exported = false;
		std::vector<mir_interface_binding> interface_bindings;
		std::string imported_struct_module;
		std::string struct_symbol;
		bool struct_exported = false;
	};

	// MIR operand - represents values in MIR
	class mir_operand : public std::enable_shared_from_this<mir_operand>
	{
	public:
		mir_operand(x::mirnode_t kind);
		~mir_operand() = default;

	public:
		virtual void accept(mir_visitor &visitor) = 0;

	public:
		x::mirnode_t kind() const { return _kind; }
		std::shared_ptr<mir_type> type() const { return _type; }
		void set_type(std::shared_ptr<mir_type> type) { _type = type; }

	protected:
		x::mirnode_t _kind;
		std::shared_ptr<mir_type> _type;
	};

	// Constant operand
	class mir_const_operand : public mir_operand
	{
	public:
		mir_const_operand();
		void accept(mir_visitor &visitor) override;

	public:
		std::variant<std::monostate, bool, int64_t, uint64_t, double, std::string> value;
	};

	// Local variable operand
	class mir_local_operand : public mir_operand
	{
	public:
		mir_local_operand(uint32_t index = 0);
		void accept(mir_visitor &visitor) override;

	public:
		uint32_t index;
		std::string name;
	};

	// Parameter operand
	class mir_param_operand : public mir_operand
	{
	public:
		mir_param_operand(uint32_t index = 0);
		void accept(mir_visitor &visitor) override;

	public:
		uint32_t index;
		std::string name;
	};

	// Global variable operand
	class mir_global_operand : public mir_operand
	{
	public:
		mir_global_operand();
		void accept(mir_visitor &visitor) override;

	public:
		std::string name;
		std::string fullname;
		std::string imported_module;
		std::string imported_symbol;
		std::uint32_t index = 0;
		bool is_mutable = true;
		bool is_thread = false;
	};

	// Field operand
	class mir_field_operand : public mir_operand
	{
	public:
		mir_field_operand();
		void accept(mir_visitor &visitor) override;

	public:
		uint32_t index;
		std::string name;
		std::shared_ptr<mir_operand> object;
	};

	// Temporary operand (SSA value)
	class mir_temp_operand : public mir_operand
	{
	public:
		mir_temp_operand(uint32_t id = 0);
		void accept(mir_visitor &visitor) override;

	public:
		uint32_t id;
		mir_instruction *def = nullptr;
	};

	// Label operand (basic block reference)
	class mir_label_operand : public mir_operand
	{
	public:
		mir_label_operand();
		void accept(mir_visitor &visitor) override;

	public:
		mir_basic_block *block = nullptr;
	};

	// Function reference operand
	class mir_function_operand : public mir_operand
	{
	public:
		mir_function_operand();
		void accept(mir_visitor &visitor) override;

	public:
		mir_function *function = nullptr;
		std::string fullname;
	};

	// MIR base node
	class mir_node : public std::enable_shared_from_this<mir_node>
	{
	public:
		mir_node(x::mirnode_t type);
		virtual ~mir_node() = default;

	public:
		virtual void accept(mir_visitor &visitor) = 0;

	public:
		x::mirnode_t kind() const { return _type; }
		size_t line() const { return _line; }
		size_t column() const { return _column; }
		void set_location(size_t line, size_t column)
		{
			_line = line;
			_column = column;
		}

	protected:
		size_t _line = 0;
		size_t _column = 0;
		x::mirnode_t _type;
	};

	// MIR instruction
	class mir_instruction : public mir_node
	{
	public:
		mir_instruction(x::mirnode_t opcode);
		void accept(mir_visitor &visitor) override;

	public:
		x::mirnode_t opcode() const { return _type; }
		mir_basic_block *parent() const { return _parent; }
		void set_parent(mir_basic_block *block) { _parent = block; }

	public:
		bool is_terminator() const;
		bool is_branch() const;
		bool is_call() const;
		bool has_side_effects() const;

	public:
		std::shared_ptr<mir_operand> result;
		std::vector<std::shared_ptr<mir_operand>> operands;
		std::shared_ptr<mir_type> result_type;
		std::shared_ptr<mir_type> type_operand;

		// for phi instruction
		std::vector<std::pair<mir_basic_block *, std::shared_ptr<mir_operand>>> phi_values;

	private:
		mir_basic_block *_parent = nullptr;
	};

	// MIR basic block
	class mir_basic_block : public mir_node
	{
	public:
		mir_basic_block(std::string_view name = "");
		void accept(mir_visitor &visitor) override;

	public:
		mir_function *parent() const { return _parent; }
		void set_parent(mir_function *func) { _parent = func; }
		const std::string &name() const { return _name; }

	public:
		void add_instruction(std::shared_ptr<mir_instruction> inst);
		void insert_instruction(size_t index, std::shared_ptr<mir_instruction> inst);
		void remove_instruction(mir_instruction *inst);
		mir_instruction *terminator() const;

	public:
		void add_predecessor(mir_basic_block *block);
		void add_successor(mir_basic_block *block);
		const std::vector<mir_basic_block *> &predecessors() const { return _predecessors; }
		const std::vector<mir_basic_block *> &successors() const { return _successors; }

	public:
		uint32_t id = 0;
		std::vector<std::shared_ptr<mir_instruction>> instructions;

	private:
		std::string _name;
		mir_function *_parent = nullptr;
		std::vector<mir_basic_block *> _predecessors;
		std::vector<mir_basic_block *> _successors;
	};

	// MIR function
	class mir_function : public mir_node
	{
	public:
		mir_function(std::string_view name = "");
		void accept(mir_visitor &visitor) override;

	public:
		mir_module *parent() const { return _parent; }
		void set_parent(mir_module *mod) { _parent = mod; }
		const std::string &name() const { return _name; }
		const std::string &fullname() const { return _fullname; }
		void set_fullname(std::string_view fullname) { _fullname = fullname; }

	public:
		mir_basic_block *entry_block() const;
		mir_basic_block *create_basic_block(std::string_view name = "");
		void add_basic_block(std::shared_ptr<mir_basic_block> block);
		void remove_basic_block(mir_basic_block *block);

	public:
		std::shared_ptr<mir_local_operand> create_local(std::string_view name, std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_temp_operand> create_temp(std::shared_ptr<mir_type> type);
		uint32_t next_temp_id() { return _next_temp_id++; }
		uint32_t next_block_id() { return _next_block_id++; }

	public:
		std::string source_path;
		std::string debug_name;
		bool is_external = false;
		bool is_imported_member = false;
		bool is_constructor = false;
		qualified_t qualifiers = qualified_t::none_;
		bool is_async = false;
		bool foreign_static = false;
		std::uint32_t foreign_fixed_arguments = 0;
		bool foreign_threaded = false;
		std::string foreign_library;
		std::string foreign_symbol;
		std::string imported_module;
		std::string imported_symbol;
		bool is_abstract = false;
		bool is_native = false;
		bool is_virtual = false;
		bool is_static = false;
		x::access_modifier_t access = x::access_modifier_t::public_;
		x::qualified_t qualified = x::qualified_t::none_;

		std::shared_ptr<mir_type> return_type;
		std::vector<std::shared_ptr<mir_param_operand>> parameters;
		std::vector<std::shared_ptr<mir_local_operand>> locals;
		std::vector<std::shared_ptr<mir_basic_block>> blocks;

	private:
		std::string _name;
		std::string _fullname;
		mir_module *_parent = nullptr;
		uint32_t _next_temp_id = 0;
		uint32_t _next_block_id = 0;
	};

	// MIR module
	class mir_module : public mir_node
	{
	public:
		mir_module(std::string_view name = "");
		void accept(mir_visitor &visitor) override;

	public:
		const std::string &name() const { return _name; }

	public:
		void add_function(std::shared_ptr<mir_function> func);
		void add_type(std::shared_ptr<mir_type> type);

		mir_function *find_function(std::string_view fullname) const;
		std::shared_ptr<mir_type> find_type(std::string_view name) const;

	public:
		// Built-in types
		std::shared_ptr<mir_type> type_void;
		std::shared_ptr<mir_type> type_bool;
		std::shared_ptr<mir_type> type_byte;
		std::shared_ptr<mir_type> type_int8;
		std::shared_ptr<mir_type> type_int16;
		std::shared_ptr<mir_type> type_int32;
		std::shared_ptr<mir_type> type_int64;
		std::shared_ptr<mir_type> type_uint8;
		std::shared_ptr<mir_type> type_uint16;
		std::shared_ptr<mir_type> type_uint32;
		std::shared_ptr<mir_type> type_uint64;
		std::shared_ptr<mir_type> type_float16;
		std::shared_ptr<mir_type> type_float32;
		std::shared_ptr<mir_type> type_float64;
		std::shared_ptr<mir_type> type_string;
		std::shared_ptr<mir_type> type_object;

		std::vector<std::shared_ptr<mir_function>> functions;
		mir_function *entry = nullptr;
		mir_function *initializer = nullptr;
		std::vector<std::pair<std::string, mir_function *>> function_exports;
		std::vector<std::pair<std::string, std::uint32_t>> global_exports;
		std::vector<std::pair<std::string, std::shared_ptr<mir_type>>> type_alias_exports;
		std::vector<std::string> module_imports;
		std::map<std::string, std::shared_ptr<mir_type>> types;
		std::vector<std::shared_ptr<mir_global_operand>> globals;

	private:
		void init_builtin_types();

	private:
		std::string _name;
	};

	// MIR visitor interface
	class mir_visitor
	{
	public:
		virtual ~mir_visitor() = default;

	public:
		virtual void visit(mir_module &node) = 0;
		virtual void visit(mir_function &node) = 0;
		virtual void visit(mir_basic_block &node) = 0;
		virtual void visit(mir_instruction &node) = 0;
		virtual void visit(mir_const_operand &node) = 0;
		virtual void visit(mir_local_operand &node) = 0;
		virtual void visit(mir_param_operand &node) = 0;
		virtual void visit(mir_global_operand &node) = 0;
		virtual void visit(mir_field_operand &node) = 0;
		virtual void visit(mir_temp_operand &node) = 0;
		virtual void visit(mir_label_operand &node) = 0;
		virtual void visit(mir_function_operand &node) = 0;
	};

	// MIR instruction builder helper
	class mir_builder
	{
	public:
		mir_builder(mir_function *func);

	public:
		void set_insert_point(mir_basic_block *block);
		mir_basic_block *current_block() const { return _current_block; }
		std::pair<std::size_t, std::size_t> exchange_location(std::size_t line, std::size_t column);

	public:
		// Terminators
		std::shared_ptr<mir_instruction> create_ret();
		std::shared_ptr<mir_instruction> create_ret(std::shared_ptr<mir_operand> value);
		std::shared_ptr<mir_instruction> create_jmp(mir_basic_block *target);
		std::shared_ptr<mir_instruction> create_jz(std::shared_ptr<mir_operand> cond, mir_basic_block *true_block, mir_basic_block *false_block);
		std::shared_ptr<mir_instruction> create_jnz(std::shared_ptr<mir_operand> cond, mir_basic_block *true_block, mir_basic_block *false_block);

		// Memory operations
		std::shared_ptr<mir_instruction> create_alloca(std::shared_ptr<mir_type> type, std::string_view name = "");
		std::shared_ptr<mir_instruction> create_load(std::shared_ptr<mir_operand> ptr);
		std::shared_ptr<mir_instruction> create_store(std::shared_ptr<mir_operand> ptr, std::shared_ptr<mir_operand> value);

		// Arithmetic operations
		std::shared_ptr<mir_instruction> create_add(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_sub(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_mul(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_div(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_mod(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_neg(std::shared_ptr<mir_operand> operand);

		// Bitwise operations
		std::shared_ptr<mir_instruction> create_and(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_or(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_xor(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_not(std::shared_ptr<mir_operand> operand);
		std::shared_ptr<mir_instruction> create_shl(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_shr(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);

		// Comparison operations
		std::shared_ptr<mir_instruction> create_cmp(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_eq(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_ne(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_lt(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_le(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_gt(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);
		std::shared_ptr<mir_instruction> create_ge(std::shared_ptr<mir_operand> lhs, std::shared_ptr<mir_operand> rhs);

		// Type conversions
		std::shared_ptr<mir_instruction> create_conv(std::shared_ptr<mir_operand> value, std::shared_ptr<mir_type> target_type);
		std::shared_ptr<mir_instruction> create_cast(std::shared_ptr<mir_operand> value,
			std::shared_ptr<mir_type> target_type, cast_mode mode = cast_mode::checked_, bool dynamic = false);
		std::shared_ptr<mir_operand> create_typeof(std::shared_ptr<mir_operand> value);
		std::shared_ptr<mir_operand> create_stringify(std::shared_ptr<mir_operand> value);
		std::shared_ptr<mir_operand> create_coroutine(mirnode_t operation, mir_function *target, std::shared_ptr<mir_type> type,
			const std::vector<std::shared_ptr<mir_operand>> &arguments);
		std::shared_ptr<mir_operand> create_await(std::shared_ptr<mir_operand> task);
		void create_yield(std::shared_ptr<mir_operand> value = {}, mir_basic_block *on_close = nullptr);
		std::shared_ptr<mir_operand> create_generator_operation(mirnode_t operation, std::shared_ptr<mir_operand> generator);
		std::shared_ptr<mir_operand> create_dynamic_field_load(std::shared_ptr<mir_operand> object, std::string_view name);
		void create_dynamic_field_store(std::shared_ptr<mir_operand> object, std::string_view name,
			std::shared_ptr<mir_operand> value);

		// Function calls
		std::shared_ptr<mir_instruction> create_call(mir_function *callee, const std::vector<std::shared_ptr<mir_operand>> &args);
		std::shared_ptr<mir_instruction> create_callvirt(std::shared_ptr<mir_operand> object, mir_function *callee, const std::vector<std::shared_ptr<mir_operand>> &args);
		std::shared_ptr<mir_instruction> create_callnative(std::string_view name, const std::vector<std::shared_ptr<mir_operand>> &args, std::shared_ptr<mir_type> return_type);

		// Object operations
		std::shared_ptr<mir_instruction> create_newobj(std::shared_ptr<mir_type> type, const std::vector<std::shared_ptr<mir_operand>> &args);
		std::shared_ptr<mir_instruction> create_ldfield(std::shared_ptr<mir_operand> object, uint32_t field_index);
		std::shared_ptr<mir_instruction> create_stfield(std::shared_ptr<mir_operand> object, uint32_t field_index, std::shared_ptr<mir_operand> value);

		// Array operations
		std::shared_ptr<mir_instruction> create_newarr(std::shared_ptr<mir_type> array_type, std::shared_ptr<mir_operand> size);
		std::shared_ptr<mir_instruction> create_ldelem(std::shared_ptr<mir_operand> array, std::shared_ptr<mir_operand> index);
		std::shared_ptr<mir_instruction> create_stelem(std::shared_ptr<mir_operand> array, std::shared_ptr<mir_operand> index, std::shared_ptr<mir_operand> value);
		std::shared_ptr<mir_instruction> create_arrlen(std::shared_ptr<mir_operand> array);

		// SSA operations
		std::shared_ptr<mir_instruction> create_phi(std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_instruction> create_select(std::shared_ptr<mir_operand> cond, std::shared_ptr<mir_operand> true_val, std::shared_ptr<mir_operand> false_val);

		// Exception operations
		std::shared_ptr<mir_instruction> create_throw(std::shared_ptr<mir_operand> exception);
		std::shared_ptr<mir_instruction> create_rethrow();
		void create_exception_control(mirnode_t opcode, mir_basic_block *target = nullptr);
		std::shared_ptr<mir_operand> create_caught_exception();
		std::shared_ptr<mir_operand> create_exception_matches(std::shared_ptr<mir_operand> value, std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_operand> create_tuple(std::shared_ptr<mir_type> type,
			std::vector<std::shared_ptr<mir_operand>> elements);
		std::shared_ptr<mir_operand> create_tuple_element(std::shared_ptr<mir_operand> tuple, std::size_t index);
		std::shared_ptr<mir_operand> create_closure(mir_function *target, std::shared_ptr<mir_type> signature,
			const std::vector<std::shared_ptr<mir_operand>> &captures);
		std::shared_ptr<mir_operand> create_indirect_call(std::shared_ptr<mir_operand> callee,
			const std::vector<std::shared_ptr<mir_operand>> &arguments);

	public:
		// Operand creation helpers
		std::shared_ptr<mir_const_operand> create_const_bool(bool value);
		std::shared_ptr<mir_const_operand> create_const_int(int64_t value, std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_const_operand> create_const_uint(uint64_t value, std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_const_operand> create_const_float(double value, std::shared_ptr<mir_type> type);
		std::shared_ptr<mir_const_operand> create_const_string(std::string_view value);
		std::shared_ptr<mir_label_operand> create_label(mir_basic_block *block);
		std::shared_ptr<mir_function_operand> create_function_ref(mir_function *func);

	private:
		std::shared_ptr<mir_instruction> insert_instruction(std::shared_ptr<mir_instruction> inst);
		std::shared_ptr<mir_temp_operand> create_result(std::shared_ptr<mir_instruction> inst, std::shared_ptr<mir_type> type);

	private:
		mir_function *_function;
		mir_basic_block *_current_block = nullptr;
		std::pair<std::size_t, std::size_t> _location{};
	};

}
