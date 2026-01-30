#include "constant_evaluater.h"

#include <exception>
#include <stdexcept>

namespace
{
#define CAST_BIN_OP(TYPE, LT, OP, RT, CT)                                       \
	x::constant_value operator()(const LT &left, const RT &right) const         \
	{                                                                           \
		x::constant_value result;                                               \
		result.type = TYPE;                                                     \
		result.value = (bool)(static_cast<CT>(left) OP static_cast<CT>(right)); \
		return result;                                                          \
	}

#define BIN_OP(TYPE, LT, OP, RT)                                        \
	x::constant_value operator()(const LT &left, const RT &right) const \
	{                                                                   \
		x::constant_value result;                                       \
		result.type = TYPE;                                             \
		result.value = left OP right;                                   \
		return result;                                                  \
	}

#define UN_OP(T, OP)                                     \
	x::constant_value operator()(const T &operand) const \
	{                                                    \
		x::constant_value result;                        \
		result.type = value.type;                        \
		result.value = OP operand;                       \
		return result;                                   \
	}

	struct constant_add_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, +, int64_t);
		BIN_OP(rightval.type, int64_t, +, uint64_t);
		BIN_OP(rightval.type, int64_t, +, double);

		BIN_OP(leftval.type, uint64_t, +, int64_t);
		BIN_OP(leftval.type, uint64_t, +, uint64_t);
		BIN_OP(rightval.type, uint64_t, +, double);

		BIN_OP(leftval.type, double, +, int64_t);
		BIN_OP(leftval.type, double, +, uint64_t);
		BIN_OP(leftval.type, double, +, double);

		BIN_OP(leftval.type, std::string, +, std::string);
	};
	struct constant_sub_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, -, int64_t);
		BIN_OP(rightval.type, int64_t, -, uint64_t);
		BIN_OP(rightval.type, int64_t, -, double);

		BIN_OP(leftval.type, uint64_t, -, int64_t);
		BIN_OP(leftval.type, uint64_t, -, uint64_t);
		BIN_OP(rightval.type, uint64_t, -, double);

		BIN_OP(leftval.type, double, -, int64_t);
		BIN_OP(leftval.type, double, -, uint64_t);
		BIN_OP(leftval.type, double, -, double);
	};
	struct constant_mul_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, *, int64_t);
		BIN_OP(rightval.type, int64_t, *, uint64_t);
		BIN_OP(rightval.type, int64_t, *, double);

		BIN_OP(leftval.type, uint64_t, *, int64_t);
		BIN_OP(leftval.type, uint64_t, *, uint64_t);
		BIN_OP(rightval.type, uint64_t, *, double);

		BIN_OP(leftval.type, double, *, int64_t);
		BIN_OP(leftval.type, double, *, uint64_t);
		BIN_OP(leftval.type, double, *, double);
	};
	struct constant_div_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, /, int64_t);
		BIN_OP(rightval.type, int64_t, /, uint64_t);
		BIN_OP(rightval.type, int64_t, /, double);

		BIN_OP(leftval.type, uint64_t, /, int64_t);
		BIN_OP(leftval.type, uint64_t, /, uint64_t);
		BIN_OP(rightval.type, uint64_t, /, double);

		BIN_OP(leftval.type, double, /, int64_t);
		BIN_OP(leftval.type, double, /, uint64_t);
		BIN_OP(leftval.type, double, /, double);
	};
	struct constant_mod_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, %, int64_t);
		BIN_OP(rightval.type, int64_t, %, uint64_t);

		BIN_OP(leftval.type, uint64_t, %, int64_t);
		BIN_OP(leftval.type, uint64_t, %, uint64_t);
	};
	struct constant_and_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, &&, int64_t);
		BIN_OP(rightval.type, int64_t, &&, uint64_t);

		BIN_OP(leftval.type, uint64_t, &&, int64_t);
		BIN_OP(leftval.type, uint64_t, &&, uint64_t);
	};
	struct constant_or_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, ||, int64_t);
		BIN_OP(rightval.type, int64_t, ||, uint64_t);

		BIN_OP(leftval.type, uint64_t, ||, int64_t);
		BIN_OP(leftval.type, uint64_t, ||, uint64_t);
	};
	struct constant_bitand_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, &, int64_t);
		BIN_OP(rightval.type, int64_t, &, uint64_t);

		BIN_OP(leftval.type, uint64_t, &, int64_t);
		BIN_OP(leftval.type, uint64_t, &, uint64_t);
	};
	struct constant_bitor_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, |, int64_t);
		BIN_OP(rightval.type, int64_t, |, uint64_t);

		BIN_OP(leftval.type, uint64_t, |, int64_t);
		BIN_OP(leftval.type, uint64_t, |, uint64_t);
	};
	struct constant_bitxor_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, ^, int64_t);
		BIN_OP(rightval.type, int64_t, ^, uint64_t);

		BIN_OP(leftval.type, uint64_t, ^, int64_t);
		BIN_OP(leftval.type, uint64_t, ^, uint64_t);
	};
	struct constant_sleft_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, <<, int64_t);
		BIN_OP(leftval.type, int64_t, <<, uint64_t);
		BIN_OP(leftval.type, uint64_t, <<, int64_t);
		BIN_OP(leftval.type, uint64_t, <<, uint64_t);
	};
	struct constant_sright_op
	{
		x::constant_value leftval;
		x::constant_value rightval;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(leftval.type, int64_t, >>, int64_t);
		BIN_OP(leftval.type, int64_t, >>, uint64_t);
		BIN_OP(leftval.type, uint64_t, >>, int64_t);
		BIN_OP(leftval.type, uint64_t, >>, uint64_t);
	};

	struct constant_neg_op
	{
		x::constant_value value;

		template <typename T>
		x::constant_value operator()(const T &val) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		UN_OP(int64_t, -);
	};
	struct constant_not_op
	{
		x::constant_value value;

		template <typename T>
		x::constant_value operator()(const T &val) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		UN_OP(bool, !);
		UN_OP(int64_t, !);
		UN_OP(uint64_t, !);
	};
	struct constant_inc_op
	{
		x::constant_value value;

		template <typename T>
		x::constant_value operator()(const T &val) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		x::constant_value operator()(const int64_t &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand + 1;
			return result;
		}
		x::constant_value operator()(const uint64_t &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand + 1;
			return result;
		}
		x::constant_value operator()(const double &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand + 1;
			return result;
		}
	};
	struct constant_dec_op
	{
		x::constant_value value;

		template <typename T>
		x::constant_value operator()(const T &val) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}
		x::constant_value operator()(const int64_t &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand - 1;
			return result;
		}
		x::constant_value operator()(const uint64_t &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand - 1;
			return result;
		}
		x::constant_value operator()(const double &operand) const
		{
			x::constant_value result;
			result.type = value.type;
			result.value = operand - 1;
			return result;
		}
	};
	struct constant_bitnot_op
	{
		x::constant_value value;

		template <typename T>
		x::constant_value operator()(const T &val) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		UN_OP(int64_t, ~);
		UN_OP(uint64_t, ~);
	};

	struct constant_gre_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, >, int64_t);
		CAST_BIN_OP(type, int64_t, >, uint64_t, double);
		BIN_OP(type, int64_t, >, double);
		CAST_BIN_OP(type, uint64_t, >, int64_t, double);
		BIN_OP(type, uint64_t, >, uint64_t);
		BIN_OP(type, uint64_t, >, double);
		BIN_OP(type, double, >, int64_t);
		BIN_OP(type, double, >, uint64_t);
		BIN_OP(type, double, >, double);
	};
	struct constant_less_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, <, int64_t);
		CAST_BIN_OP(type, int64_t, <, uint64_t, double);
		BIN_OP(type, int64_t, <, double);
		CAST_BIN_OP(type, uint64_t, <, int64_t, double);
		BIN_OP(type, uint64_t, <, uint64_t);
		BIN_OP(type, uint64_t, <, double);
		BIN_OP(type, double, <, int64_t);
		BIN_OP(type, double, <, uint64_t);
		BIN_OP(type, double, <, double);
	};
	struct constant_equal_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, ==, int64_t);
		BIN_OP(type, int64_t, ==, uint64_t);
		BIN_OP(type, int64_t, ==, double);
		BIN_OP(type, uint64_t, ==, int64_t);
		BIN_OP(type, uint64_t, ==, uint64_t);
		BIN_OP(type, uint64_t, ==, double);
		BIN_OP(type, double, ==, int64_t);
		BIN_OP(type, double, ==, uint64_t);
		BIN_OP(type, double, ==, double);
	};
	struct constant_notequal_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, !=, int64_t);
		BIN_OP(type, int64_t, !=, uint64_t);
		BIN_OP(type, int64_t, !=, double);
		BIN_OP(type, uint64_t, !=, int64_t);
		BIN_OP(type, uint64_t, !=, uint64_t);
		BIN_OP(type, uint64_t, !=, double);
		BIN_OP(type, double, !=, int64_t);
		BIN_OP(type, double, !=, uint64_t);
		BIN_OP(type, double, !=, double);
	};
	struct constant_greequal_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, >=, int64_t);
		CAST_BIN_OP(type, int64_t, >=, uint64_t, double);
		BIN_OP(type, int64_t, >=, double);
		CAST_BIN_OP(type, uint64_t, >=, int64_t, double);
		BIN_OP(type, uint64_t, >=, uint64_t);
		BIN_OP(type, uint64_t, >=, double);
		BIN_OP(type, double, >=, int64_t);
		BIN_OP(type, double, >=, uint64_t);
		BIN_OP(type, double, >=, double);
	};
	struct constant_lessequal_op
	{
		std::shared_ptr<x::type_info> type;

		template <typename LT, typename RT>
		x::constant_value operator()(const LT &left, const RT &right) const
		{
			throw std::runtime_error("unsupported constant add operation");
		}

		BIN_OP(type, int64_t, <=, int64_t);
		CAST_BIN_OP(type, int64_t, <=, uint64_t, double);
		BIN_OP(type, int64_t, <=, double);
		CAST_BIN_OP(type, uint64_t, <=, int64_t, double);
		BIN_OP(type, uint64_t, <=, uint64_t);
		BIN_OP(type, uint64_t, <=, double);
		BIN_OP(type, double, <=, int64_t);
		BIN_OP(type, double, <=, uint64_t);
		BIN_OP(type, double, <=, double);
	};

#undef CAST_BIN_OP
#undef BIN_OP
#undef UN_OP

	template <typename Op>
	x::constant_value make_op(const x::constant_value &value)
	{
		Op op;
		op.value = value;
		return std::visit(op, value.value);
	}

	template <typename Op>
	x::constant_value make_op(const x::constant_value &left, const x::constant_value &right)
	{
		Op op;
		op.leftval = left;
		op.rightval = right;
		return std::visit(op, left.value, right.value);
	}

	template <typename Op>
	x::constant_value make_op(const std::shared_ptr<x::type_info> &type, const x::constant_value &left, const x::constant_value &right)
	{
		Op op;
		op.type = type;
		return std::visit(op, left.value, right.value);
	}
}

std::optional<x::constant_value> x::constant_evaluater::evaluate(const std::shared_ptr<x::expression> &node, const std::shared_ptr<x::symbol_table> &symbol_table)
{
	_table = symbol_table;

	if (!_values.empty())
		_values.clear();

	node->accept(*this);

	if (_values.empty())
		return std::nullopt;

	return _values.back();
}

void x::constant_evaluater::visit(binary_expression &node)
{
	if (node.left)
		node.left->accept(*this);

	if (node.right)
		node.right->accept(*this);

	if (_values.size() >= 2)
	{
		x::constant_value right = pop();

		x::constant_value left = pop();

		push(apply_binary_op(node.op, left, right));
	}
}

void x::constant_evaluater::visit(unary_expression &node)
{
	if (node.operand)
		node.operand->accept(*this);

	if (!_values.empty())
	{
		push(apply_unary_op(node.op, pop()));
	}
}

void x::constant_evaluater::visit(ternary_expression &node)
{
	if (node.condition)
		node.condition->accept(*this);

	if (!_values.empty())
	{
		x::constant_value condition = pop();

		bool is_true = false;
		if (std::holds_alternative<bool>(condition.value))
		{
			is_true = std::get<bool>(condition.value);
		}
		else if (std::holds_alternative<int64_t>(condition.value))
		{
			is_true = std::get<int64_t>(condition.value) != 0;
		}
		else if (std::holds_alternative<uint64_t>(condition.value))
		{
			is_true = std::get<uint64_t>(condition.value) != 0;
		}
		else if (std::holds_alternative<double>(condition.value))
		{
			is_true = std::get<double>(condition.value) != 0.0;
		}

		if (is_true && node.true_expr)
		{
			node.true_expr->accept(*this);
		}
		else if (!is_true && node.false_expr)
		{
			node.false_expr->accept(*this);
		}
	}
}

void x::constant_evaluater::visit(member_expression &node)
{
	if (node.object)
	{
		auto obj_symbol = _table->lookup_symbol_cache(node.object);
		if (obj_symbol && obj_symbol->kind == x::symbol_kind_t::enum_)
		{
			if (obj_symbol->defined_scope)
			{
				auto member = obj_symbol->defined_scope->lookup(node.member, false);
				if (member)
				{
					auto enumvalue = std::static_pointer_cast<x::enumvalue_node>(member->declaration);
					if (enumvalue)
					{
						x::constant_evaluater eval;
						auto value = eval.evaluate(enumvalue->value, _table);
						if (value.has_value())
						{
							push(*value);
						}
					}
				}
			}
		}
	}
}

void x::constant_evaluater::visit(identifier_expression &node)
{
	auto symbol = _table->lookup_symbol(node.name);
	if (symbol)
	{
		if (symbol->kind == x::symbol_kind_t::value_)
		{
			auto enumvalue = std::static_pointer_cast<x::enumvalue_node>(symbol->declaration);
			if (enumvalue)
			{
				x::constant_evaluater eval;
				auto value = eval.evaluate(enumvalue->value, _table);
				if (value.has_value())
				{
					push(*value);
				}
			}
		}
		else if (symbol->kind == x::symbol_kind_t::local_)
		{
			auto variable = std::static_pointer_cast<x::local_statement>(symbol->declaration);
			if (variable)
			{
				auto var_type = _table->lookup_type_cache(variable->type);
				if (var_type)
				{
					if ((std::get<x::type_info::qualified_info>(var_type->info).qualifier & (x::qualified_t::const_ | x::qualified_t::static_)) != 0)
					{
						x::constant_evaluater eval;
						auto value = eval.evaluate(variable->initializer, _table);
						if (value.has_value())
						{
							push(*value);
						}
					}
				}
			}
		}
		else if (symbol->kind == x::symbol_kind_t::variable_)
		{
			auto variable = std::static_pointer_cast<x::variable_declaration>(symbol->declaration);
			if (variable)
			{
				auto var_type = _table->lookup_type_cache(variable->type);
				if (var_type)
				{
					if ((std::get<x::type_info::qualified_info>(var_type->info).qualifier & (x::qualified_t::const_ | x::qualified_t::static_)) != 0)
					{
						x::constant_evaluater eval;
						auto value = eval.evaluate(variable->initializer, _table);
						if (value.has_value())
						{
							push(*value);
						}
					}
				}
			}
		}
	}
}

void x::constant_evaluater::visit(cast_expression &node)
{
	if (node.operand)
		node.operand->accept(*this);

	if (!_values.empty())
	{
		x::constant_value value = pop();

		auto target_type = _table->lookup_type_cache(node.target_type);
		if (target_type)
		{
			x::constant_value converted;
			converted.type = target_type;

			if (target_type->name == "int64" || target_type->name == "int32" ||
				target_type->name == "int16" || target_type->name == "int8")
			{
				if (std::holds_alternative<int64_t>(value.value))
					converted.value = std::get<int64_t>(value.value);
				else if (std::holds_alternative<uint64_t>(value.value))
					converted.value = static_cast<int64_t>(std::get<uint64_t>(value.value));
				else if (std::holds_alternative<double>(value.value))
					converted.value = static_cast<int64_t>(std::get<double>(value.value));
				else if (std::holds_alternative<bool>(value.value))
					converted.value = std::get<bool>(value.value) ? int64_t(1) : int64_t(0);
				else
					converted.value = int64_t(0);
			}
			else if (target_type->name == "uint64" || target_type->name == "uint32" ||
					 target_type->name == "uint16" || target_type->name == "uint8")
			{
				if (std::holds_alternative<uint64_t>(value.value))
					converted.value = std::get<uint64_t>(value.value);
				else if (std::holds_alternative<int64_t>(value.value))
					converted.value = static_cast<uint64_t>(std::get<int64_t>(value.value));
				else if (std::holds_alternative<double>(value.value))
					converted.value = static_cast<uint64_t>(std::get<double>(value.value));
				else if (std::holds_alternative<bool>(value.value))
					converted.value = std::get<bool>(value.value) ? uint64_t(1) : uint64_t(0);
				else
					converted.value = uint64_t(0);
			}
			else if (target_type->name == "float64" || target_type->name == "float32" ||
					 target_type->name == "float16")
			{
				if (std::holds_alternative<double>(value.value))
					converted.value = std::get<double>(value.value);
				else if (std::holds_alternative<int64_t>(value.value))
					converted.value = static_cast<double>(std::get<int64_t>(value.value));
				else if (std::holds_alternative<uint64_t>(value.value))
					converted.value = static_cast<double>(std::get<uint64_t>(value.value));
				else if (std::holds_alternative<bool>(value.value))
					converted.value = std::get<bool>(value.value) ? 1.0 : 0.0;
				else
					converted.value = 0.0;
			}
			else if (target_type->name == "bool")
			{
				if (std::holds_alternative<bool>(value.value))
					converted.value = std::get<bool>(value.value);
				else if (std::holds_alternative<int64_t>(value.value))
					converted.value = std::get<int64_t>(value.value) != 0;
				else if (std::holds_alternative<uint64_t>(value.value))
					converted.value = std::get<uint64_t>(value.value) != 0;
				else if (std::holds_alternative<double>(value.value))
					converted.value = std::get<double>(value.value) != 0.0;
				else
					converted.value = false;
			}
			else
			{
				converted = value;
			}

			push(converted);
		}
		else
		{
			push(value);
		}
	}
}

void x::constant_evaluater::visit(true_expression &node)
{
	x::constant_value value;
	value.value = true;
	value.type = _table->lookup_type("bool");
	push(value);
}

void x::constant_evaluater::visit(false_expression &node)
{
	x::constant_value value;
	value.value = false;
	value.type = _table->lookup_type("bool");
	push(value);
}

void x::constant_evaluater::visit(integer_literal &node)
{
	x::constant_value value;
	value.value = node.value;
	value.type = _table->lookup_type("int64");
	push(value);
}

void x::constant_evaluater::visit(unsigned_literal &node)
{
	x::constant_value value;
	value.value = node.value;
	value.type = _table->lookup_type("uint64");
	push(value);
}

void x::constant_evaluater::visit(floating_literal &node)
{
	x::constant_value value;
	value.value = node.value;
	value.type = _table->lookup_type("float64");
	push(value);
}

void x::constant_evaluater::visit(string_literal &node)
{
	x::constant_value value;
	value.value = node.value;
	value.type = _table->lookup_type("string");
	push(value);
}

void x::constant_evaluater::push(const x::constant_value &value)
{
	_values.push_back(value);
}

x::constant_value x::constant_evaluater::pop()
{
	if (_values.empty())
		return x::constant_value();

	x::constant_value value = _values.back();
	_values.pop_back();
	return value;
}

x::constant_value x::constant_evaluater::apply_unary_op(x::operator_t op, const x::constant_value &operand) const
{
	switch (op)
	{
	case x::operator_t::sub_:
		return make_op<constant_neg_op>(operand);
	case x::operator_t::inc_:
		return make_op<constant_inc_op>(operand);
	case x::operator_t::dec_:
		return make_op<constant_dec_op>(operand);
	case x::operator_t::not_:
		return make_op<constant_not_op>(operand);
	case x::operator_t::bitnot_:
		return make_op<constant_bitnot_op>(operand);
	}

	throw std::runtime_error("unsupported unary operator in constant evaluation");
}

x::constant_value x::constant_evaluater::apply_binary_op(x::operator_t op, const x::constant_value &left, const x::constant_value &right) const
{
	switch (op)
	{
	case x::operator_t::add_:
		return make_op<constant_add_op>(left, right);
	case x::operator_t::sub_:
		return make_op<constant_sub_op>(left, right);
	case x::operator_t::mul_:
		return make_op<constant_mul_op>(left, right);
	case x::operator_t::div_:
		return make_op<constant_div_op>(left, right);
	case x::operator_t::mod_:
		return make_op<constant_mod_op>(left, right);
	case x::operator_t::and_:
		return make_op<constant_and_op>(left, right);
	case x::operator_t::or_:
		return make_op<constant_or_op>(left, right);
	case x::operator_t::bitand_:
		return make_op<constant_bitand_op>(left, right);
	case x::operator_t::bitor_:
		return make_op<constant_bitor_op>(left, right);
	case x::operator_t::bitxor_:
		return make_op<constant_bitxor_op>(left, right);
	case x::operator_t::sleft_:
		return make_op<constant_sleft_op>(left, right);
	case x::operator_t::sright_:
		return make_op<constant_sright_op>(left, right);
	case x::operator_t::gre_:
		return make_op<constant_gre_op>(_table->lookup_type("bool"), left, right);
	case x::operator_t::less_:
		return make_op<constant_less_op>(_table->lookup_type("bool"), left, right);
	case x::operator_t::equal_:
		return make_op<constant_equal_op>(_table->lookup_type("bool"), left, right);
	case x::operator_t::notequal_:
		return make_op<constant_notequal_op>(_table->lookup_type("bool"), left, right);
	case x::operator_t::greequal_:
		return make_op<constant_greequal_op>(_table->lookup_type("bool"), left, right);
	case x::operator_t::lessequal_:
		return make_op<constant_lessequal_op>(_table->lookup_type("bool"), left, right);
	}

	throw std::runtime_error("unsupported binary operator in constant evaluation");
}
