/*!
 * \file	global.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/07
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <cstdint>
#include <type_traits>

namespace x
{
	static constexpr std::int32_t magic = 0x786c616e; // 'xlan'
	static constexpr const char *version = "0.1.1";

	enum class arch_t
	{
		none = 0,
		x64 = 1 << 0,
		arm64 = 1 << 1,
		mips64 = 1 << 2,
		risc64 = 1 << 3,
		all = x64 | arm64 | mips64 | risc64,
	};

	enum class token_t
	{
		unknown,
		identifier,
		number,
		string,
		operator_,
		keyword,
		comment,
		end_of_file,
		interpolated_string
	};

	enum class import_t
	{
		source_,
		module_,
		dynamic_,
		package_,
		static_,
	};

	enum class astnode_t
	{
		program,
		using_node,
		import_node,

		type_node,
		base_type,
		array_type,
		scope_type,
		tuple_type,
		function_type,
		template_type,
		qualified_type,
		identifier_type,

		attribute_node,
		enumvalue_node,
		parameter_node,

		enum_declaration,
		class_declaration,
		struct_declaration,
		variable_declaration,
		function_declaration,
		operator_declaration,
		template_declaration,
		interface_declaration,
		namespace_declaration,

		statement,
		block_statement,
		local_statement,
		if_statement,
		while_statement,
		do_while_statement,
		for_statement,
		foreach_statement,
		switch_statement,
		case_statement,
		break_statement,
		continue_statement,
		return_statement,
		throw_statement,
		try_statement,
		catch_statement,
		finally_statement,
		await_statement,
		yield_statement,
		defer_statement,
		tuple_statement,

		expression,
		binary_expression,
		unary_expression,
		assignment_expression,
		ternary_expression,
		call_expression,
		member_expression,
		index_expression,
		array_expression,
		tuple_expression,
		object_expression,
		closure_expression,
		identifier_expression,
		literal_expression,
		cast_expression,
		new_expression,
		this_expression,
		base_expression,
		null_expression,
		true_expression,
		false_expression,

		integer_literal,
		unsigned_literal,
		floating_literal,
		string_literal,
		interpolation_expression,
		match_expression,
	};

	enum class section_t
	{
		type_ = 1,	   // enum class interface namespace 类型
		import_ = 2,   // dynamic library xmodule library 导入
		function_ = 3, // 函数定义
		vtable_ = 4,   // 虚函数表
		global_ = 5,   // 全局变量
		member_ = 6,   // 类成员变量
		export_ = 7,   // 导出
		code_ = 8,	   // 代码段（函数体，与 function_section 一一对应）
		data_ = 9,	   // 数据段（全局变量初始值）
		string_ = 10,  // 字符串常量段
		custom_ = 11,  // 自定义段
		end_ = 0xFF,   // 结束
	};

	enum class keyword_t
	{
		as_,
		if_,
		else_,
		do_,
		while_,
		for_,
		foreach_,
		switch_,
		case_,
		break_,
		continue_,
		await_,
		yield_,
		defer_,
		tuple_,
		new_,
		this_,
		base_,
		cast_,
		throw_,
		try_,
		catch_,
		finally_,
		sizeof_,
		return_,
		null_,
		true_,
		false_,
		void_,
		bool_,
		byte_,
		int8_,
		int16_,
		int32_,
		int64_,
		uint8_,
		uint16_,
		uint32_,
		uint64_,
		float16_,
		float32_,
		float64_,
		string_,
		object_,
		var_,
		func_,
		enum_,
		class_,
		using_,
		import_,
		template_,
		interface_,
		namespace_,
		public_,
		private_,
		protected_,
		async_,
		const_,
		final_,
		static_,
		virtual_,
		override_,
		operator_,
		thread_local_,
		match_,
		struct_,
		cptr_,
	};

	enum class operator_t
	{
		add_,		   // addition operator '+'
		sub_,		   // subtraction operator '-'
		mul_,		   // multiplication operator '*'
		div_,		   // division operator '/'
		mod_,		   // modulo operator '%'
		and_,		   // logical and operator '&&'
		or_,		   // logical or operator '||'
		bitand_,	   // bitwise and operator '&'
		bitor_,		   // bitwise or operator '|'
		bitxor_,	   // bitwise xor operator '^'
		bitnot_,	   // bitwise not operator '~'
		inc_,		   // increment operator '++'
		dec_,		   // decrement operator '--'
		not_,		   // logical not operator '!'
		sleft_,		   // left shift operator '<<'
		sright_,	   // right shift operator '>>'
		gre_,		   // greater than operator '>'
		less_,		   // less than operator '<'
		equal_,		   // equality operator '=='
		notequal_,	   // inequality operator '!='
		greequal_,	   // greater than or equal to operator '>='
		lessequal_,	   // less than or equal to operator '<='
		cmp_,		   // spaceship operator '<=>'
		assign_,	   // assignment operator '='
		addassign_,	   // addition assignment operator '+='
		subassign_,	   // subtraction assignment operator '-='
		mulassign_,	   // multiplication assignment operator '*='
		divassign_,	   // division assignment operator '/='
		modassign_,	   // modulo assignment operator '%='
		sleftassign_,  // left shift assignment operator '<<='
		srightassign_, // right shift assignment operator '>>='
		andassign_,	   // bitwise and assignment operator '&='
		orassign_,	   // bitwise or assignment operator '|='
		xorassign_,	   // bitwise xor assignment operator '^='
		comma_,		   // comma operator ','
		colon_,		   // colon operator ':'
		semicolon_,	   // semicolon operator ';'
		question_,	   // question mark operator '?'
		dot_,		   // dot operator '.'
		range_,		   // half-open range '..'
		range_inclusive_, // closed range '..='
		match_arrow_, // match branch '=>'
		varargs_,	   // variadic arguments '...'
		leftparent_,   // left parenthesis '('
		rightparent_,  // right parenthesis ')'
		leftbracket_,  // left bracket '['
		rightbracket_, // right bracket ']'
		leftbrace_,	   // left brace '{'
		rightbrace_,   // right brace '}'
		await_,        // prefix await
	};

	enum class platform_t
	{
		none = 0,
		web = 1 << 0,
		ios = 1 << 1,
		linux = 1 << 2,
		macos = 1 << 3,
		windows = 1 << 4,
		android = 1 << 5,
		all = web | ios | linux | macos | windows | android,
	};

	enum class bytecode_t
	{
		// 控制流指令
		nop_,			// 空操作
		halt_,			// 停机
		ret_,			// 函数返回
		jmp_,			// 无条件跳转
		jz_,			// 为零跳转
		jnz_,			// 非零跳转
		call_,			// 函数调用
		callvirt_,		// 虚函数调用
		callnative_,	// 原生函数调用
		callinterface_, // 接口调用

		// 栈操作指令
		pop_,  // 弹出栈顶
		dup_,  // 复制栈顶
		dup2_, // 复制栈顶两个元素
		swap_, // 交换栈顶两个元素

		// 常量加载指令
		ldc_null_,	// 加载 null
		ldc_0_,		// 加载 0
		ldc_1_,		// 加载 1
		ldc_true_,	// 加载 true
		ldc_false_, // 加载 false
		ldc_i8_,	// 加载 int8 常量
		ldc_i16_,	// 加载 int16 常量
		ldc_i32_,	// 加载 int32 常量
		ldc_i64_,	// 加载 int64 常量
		ldc_u8_,	// 加载 uint8 常量
		ldc_u16_,	// 加载 uint16 常量
		ldc_u32_,	// 加载 uint32 常量
		ldc_u64_,	// 加载 uint64 常量
		ldc_f16_,	// 加载 float16 常量
		ldc_f32_,	// 加载 float32 常量
		ldc_f64_,	// 加载 float64 常量
		ldc_str_,	// 加载字符串常量

		// 局部变量操作
		ldloc_, // 加载局部变量
		stloc_, // 存储局部变量
		ldarg_, // 加载参数
		starg_, // 存储参数

		// 线程变量操作
		ldthread_, // 加载线程变量
		stthread_, // 存储线程变量

		// 全局变量操作
		ldglobal_, // 加载全局变量
		stglobal_, // 存储全局变量

		// 字段操作
		ldfield_, // 加载字段变量
		stfield_, // 存储字段变量

		// 数组操作
		newarr_, // 创建数组
		apparr_, // 追加数组
		sliarr_, // 切片数组
		arrlen_, // 数组长度
		ldelem_, // 加载数组元素
		stelem_, // 存储数组元素

		// 字符串操作

		// object操作

		// 算术运算指令
		add_i8_,  // int8 加法
		add_i16_, // int16 加法
		add_i32_, // int32 加法
		add_i64_, // int64 加法
		add_u8_,  // uint8 加法
		add_u16_, // uint16 加法
		add_u32_, // uint32 加法
		add_u64_, // uint64 加法
		add_f16_, // float16 加法
		add_f32_, // float32 加法
		add_f64_, // float64 加法
		sub_i8_,  // int8 减法
		sub_i16_, // int16 减法
		sub_i32_, // int32 减法
		sub_i64_, // int64 减法
		sub_u8_,  // uint8 减法
		sub_u16_, // uint16 减法
		sub_u32_, // uint32 减法
		sub_u64_, // uint64 减法
		sub_f16_, // float16 减法
		sub_f32_, // float32 减法
		sub_f64_, // float64 减法
		mul_i8_,  // int8 乘法
		mul_i16_, // int16 乘法
		mul_i32_, // int32 乘法
		mul_i64_, // int64 乘法
		mul_u8_,  // uint8 乘法
		mul_u16_, // uint16 乘法
		mul_u32_, // uint32 乘法
		mul_u64_, // uint64 乘法
		mul_f16_, // float16 乘法
		mul_f32_, // float32 乘法
		mul_f64_, // float64 乘法
		div_i8_,  // int8 除法
		div_i16_, // int16 除法
		div_i32_, // int32 除法
		div_i64_, // int64 除法
		div_u8_,  // uint8 除法
		div_u16_, // uint16 除法
		div_u32_, // uint32 除法
		div_u64_, // uint64 除法
		div_f16_, // float16 除法
		div_f32_, // float32 除法
		div_f64_, // float64 除法
		mod_i8_,  // int8 取模
		mod_i16_, // int16 取模
		mod_i32_, // int32 取模
		mod_i64_, // int64 取模
		mod_u8_,  // uint8 取模
		mod_u16_, // uint16 取模
		mod_u32_, // uint32 取模
		mod_u64_, // uint64 取模
		neg_i8_,  // int8 取负
		neg_i16_, // int16 取负
		neg_i32_, // int32 取负
		neg_i64_, // int64 取负
		neg_f16_, // float16 取负
		neg_f32_, // float32 取负
		neg_f64_, // float64 取负

		// 位运算指令
		and_,  // 按位与
		or_,   // 按位或
		xor_,  // 按位异或
		not_,  // 按位非
		shl_,  // 左移
		shr_,  // 算术右移
		ushr_, // 逻辑右移

		// 比较指令
		cmp_i8_,  // int8 比较
		cmp_i16_, // int16 比较
		cmp_i32_, // int32 比较
		cmp_i64_, // int64 比较
		cmp_u8_,  // uint8 比较
		cmp_u16_, // uint16 比较
		cmp_u32_, // uint32 比较
		cmp_u64_, // uint64 比较
		cmp_f16_, // float16 比较
		cmp_f32_, // float32 比较
		cmp_f64_, // float64 比较
		eq_,	  // 相等
		ne_,	  // 不相等
		lt_,	  // 小于
		le_,	  // 小于等于
		gt_,	  // 大于
		ge_,	  // 大于等于

		// 类型转换指令
		conv_i8_,  // 转换为 int8
		conv_i16_, // 转换为 int16
		conv_i32_, // 转换为 int32
		conv_i64_, // 转换为 int64
		conv_u8_,  // 转换为 uint8
		conv_u16_, // 转换为 uint16
		conv_u32_, // 转换为 uint32
		conv_u64_, // 转换为 uint64
		conv_f16_, // 转换为 float16
		conv_f32_, // 转换为 float32
		conv_f64_, // 转换为 float64
		cast_,	   // 类型强制转换

		// 对象操作指令
		newobj_,	  // 在堆上创建对象
		newstackobj_, // 在栈上创建对象
		isnull_,	  // 判断是否为null
		typeof_,	  // 获取类型信息
		sizeof_,	  // 获取大小信息

		// 异常处理指令
		throw_,	  // 抛出异常
		rethrow_, // 重新抛出异常

		isinst_,
		trycast_,
		concat_str_,
		enter_catch_,
		enter_cleanup_,
		leave_handler_,
		call_cleanup_,
		ret_cleanup_,
		exception_matches_,
		newtuple_,
		ldtuple_,
		newclosure_,
		call_indirect_,
		ldc_wide_integer_,
		wide_integer_binary_,
		wide_integer_unary_,
		convert_integer_,
		ldc_floating_,
		floating_binary_,
		floating_negate_,
		convert_floating_,
		dynamic_cast_,
		dynamic_is_,
		dynamic_as_,
		ld_dynamic_field_,
		st_dynamic_field_,
		spawn_task_,
		await_task_,
		yield_task_,
		sleep_task_,
		read_text_task_,
		write_text_task_,
		stringify_,
		new_generator_,
		next_generator_,
		generator_current_,
		close_generator_,
		yield_generator_,
		call_std_,
		await_typed_task_,
		new_async_generator_,
		spawn_method_,
	};

	enum class cast_mode
	{
		checked_,
		test_,
		nullable_,
		stringify_,
	};

	enum class basetype_t
	{
		void_,
		bool_,
		byte_,
		int8_,
		int16_,
		int32_,
		int64_,
		uint8_,
		uint16_,
		uint32_,
		uint64_,
		float16_,
		float32_,
		float64_,
		string_,
		object_,
		cptr_,
	};

	enum class qualified_t
	{
		none_ = 0,
		const_ = 1 << 0,
		final_ = 1 << 1,
		async_ = 1 << 2,
		static_ = 1 << 3,
		virtual_ = 1 << 4,
		override_ = 1 << 5,
		thread_local_ = 1 << 6,
		abstract_ = 1 << 7,
	};

	enum class type_kind_t
	{
		base_,
		enum_,
		using_,
		class_,
		array_,
		tuple_,
		function_,
		template_,
		qualified_,
		interface_,
		namespace_,
		placeholder_,
		specialization_,
		task_,
		struct_,
		generator_,
	};

	enum class symbol_kind_t
	{
		enum_,
		value_,
		using_,
		class_,
		block_,
		local_,
		closure_,
		variable_,
		function_,
		operator_,
		template_,
		interface_,
		namespace_,
	};

	enum class access_modifier_t
	{
		public_,
		private_,
		protected_,
	};

	enum class hirnode_t
	{
		// module & structure
		module,
		function,
		parameter,
		closure,

		// type declarations
		type_ref,
		enum_decl,
		class_decl,
		struct_decl,
		interface_decl,
		namespace_decl,

		// statements
		stmt_block,
		stmt_local,
		stmt_if,
		stmt_while,
		stmt_do_while,
		stmt_for,
		stmt_foreach,
		stmt_switch,
		stmt_case,
		stmt_break,
		stmt_continue,
		stmt_return,
		stmt_tuple,
		stmt_throw,
		stmt_try,
		stmt_catch,
		stmt_finally,
		stmt_await,
		stmt_yield,
		stmt_defer,
		stmt_expr,

		// expressions
		expr_literal,
		expr_identifier,
		expr_binary,
		expr_unary,
		expr_assign,
		expr_ternary,
		expr_call,
		expr_member,
		expr_index,
		expr_array,
		expr_object,
		expr_closure,
		expr_cast,
		expr_new,
		expr_this,
		expr_base,
		expr_null,
		expr_sizeof,
		expr_typeof,
		expr_match,
		expr_tuple,
	};

	enum class mirnode_t
	{
		// module & structure
		module,
		function,
		basic_block,

		// instructions
		inst_nop,
		inst_ret,
		inst_jmp,
		inst_jz,
		inst_jnz,
		inst_call,
		inst_callvirt,
		inst_callnative,

		inst_alloca,
		inst_load,
		inst_store,

		inst_add,
		inst_sub,
		inst_mul,
		inst_div,
		inst_mod,
		inst_neg,

		inst_and,
		inst_or,
		inst_xor,
		inst_not,
		inst_shl,
		inst_shr,
		inst_ushr,

		inst_cmp,
		inst_eq,
		inst_ne,
		inst_lt,
		inst_le,
		inst_gt,
		inst_ge,

		inst_conv,
		inst_cast,
		inst_type_test,
		inst_trycast,
		inst_dynamic_cast,
		inst_dynamic_is,
		inst_dynamic_as,
		inst_typeof,
		inst_stringify,
		inst_ld_dynamic_field,
		inst_st_dynamic_field,
		inst_spawn_task,
		inst_spawn_method,
		inst_await_task,
		inst_yield_task,
		inst_new_generator,
		inst_next_generator,
		inst_generator_current,
		inst_close_generator,
		inst_yield_generator,

		inst_newarr,
		inst_ldelem,
		inst_stelem,
		inst_arrlen,

		inst_newobj,
		inst_ldfield,
		inst_stfield,

		inst_phi,
		inst_select,

		inst_throw,
		inst_rethrow,
		inst_enter_catch,
		inst_enter_cleanup,
		inst_leave_handler,
		inst_call_cleanup,
		inst_ret_cleanup,
		inst_caught_exception,
		inst_exception_matches,
		inst_newtuple,
		inst_ldtuple,
		inst_newclosure,
		inst_call_indirect,

		// operands
		operand_const,
		operand_local,
		operand_param,
		operand_global,
		operand_field,
		operand_temp,
		operand_label,
		operand_function,
	};

	constexpr arch_t operator|(arch_t lhs, arch_t rhs)
	{
		using underlying = std::underlying_type_t<arch_t>;
		return static_cast<arch_t>(
			static_cast<underlying>(lhs) |
			static_cast<underlying>(rhs));
	}

	constexpr platform_t operator|(platform_t lhs, platform_t rhs)
	{
		using underlying = std::underlying_type_t<platform_t>;
		return static_cast<platform_t>(
			static_cast<underlying>(lhs) |
			static_cast<underlying>(rhs));
	}

	constexpr qualified_t operator|(qualified_t lhs, qualified_t rhs)
	{
		using underlying = std::underlying_type_t<qualified_t>;
		return static_cast<qualified_t>(
			static_cast<underlying>(lhs) |
			static_cast<underlying>(rhs));
	}

	constexpr std::uint32_t operator&(qualified_t lhs, qualified_t rhs)
	{
		using underlying = std::underlying_type_t<qualified_t>;
		return static_cast<std::uint32_t>(
			static_cast<underlying>(lhs) &
			static_cast<underlying>(rhs));
	}
}
