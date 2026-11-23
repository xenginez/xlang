#include "escape_analysis.h"

#include <algorithm>
#include <limits>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include "common/mir_node.h"

namespace
{
	using namespace x;
	using op = mirnode_t;
	using operand = std::shared_ptr<mir_operand>;

	struct operand_use
	{
		const mir_instruction *instruction;
		std::size_t argument;
		std::size_t position;
	};

	using use_table = std::unordered_map<const mir_operand *, std::vector<operand_use>>;

	use_table collect_uses(const mir_function &function)
	{
		use_table uses;
		for (const auto &block : function.blocks)
			for (std::size_t position = 0; position < block->instructions.size(); ++position)
			{
				const auto &instruction = block->instructions[position];
				for (std::size_t i = 0; i < instruction->operands.size(); ++i)
					uses[instruction->operands[i].get()].push_back({instruction.get(), i, position});
				for (const auto &[predecessor, value] : instruction->phi_values)
					uses[value.get()].push_back({instruction.get(), std::numeric_limits<std::size_t>::max(), position});
			}
		return uses;
	}

	std::span<const operand_use> uses_of(const use_table &uses, const operand &value)
	{
		const auto entry = uses.find(value.get());
		if (entry != uses.end())
			return entry->second;
		return {};
	}

	struct aggregate_elimination
	{
		std::vector<const mir_instruction *> removed;
		std::vector<std::pair<const mir_operand *, operand>> replacements;

		bool project(const use_table &uses, const mir_instruction &creation, const operand_use &usage)
		{
			const auto &read = *usage.instruction;
			if (read.opcode() != op::inst_ldtuple || usage.argument != 0 || read.parent() != creation.parent())
				return false;
			const auto *index = dynamic_cast<const mir_const_operand *>(read.operands[1].get());
			const auto *field = index ? std::get_if<std::int64_t>(&index->value) : nullptr;
			if (!field || *field < 0 || static_cast<std::uint64_t>(*field) >= creation.operands.size())
				return false;
			const auto &value = creation.operands[static_cast<std::size_t>(*field)];
			if (value->type() != read.result_type || !std::ranges::all_of(uses_of(uses, read.result), [&](const auto &use) {
				return use.instruction->parent() == read.parent() && use.position > usage.position &&
					use.argument != std::numeric_limits<std::size_t>::max();
			}))
				return false;
			removed.push_back(&read);
			replacements.emplace_back(read.result.get(), value);
			return true;
		}

		bool track_local(const use_table &uses, const mir_instruction &creation, const operand_use &usage)
		{
			const auto &store = *usage.instruction;
			if (store.opcode() != op::inst_store || usage.argument != 1 || store.parent() != creation.parent())
				return false;
			const auto &slot = store.operands.front();
			if (slot->kind() != op::operand_local || slot->type() != creation.result_type)
				return false;
			for (const auto &use : uses_of(uses, slot))
			{
				if (use.instruction == &store && use.argument == 0)
					continue;
				const auto &load = *use.instruction;
				// A single store must reach every load, including across loop iterations.
				if (load.opcode() != op::inst_load || use.argument != 0 ||
					load.parent() != store.parent() || use.position <= usage.position)
					return false;
				for (const auto &read : uses_of(uses, load.result))
					if (!project(uses, creation, read))
						return false;
				removed.push_back(&load);
			}
			removed.push_back(&store);
			return true;
		}
	};

	void optimize_function(mir_function &function)
	{
		if (std::ranges::none_of(function.blocks, [](const auto &block) {
			return std::ranges::any_of(block->instructions, [](const auto &instruction) {
				return instruction->opcode() == op::inst_newtuple;
			});
		}))
			return;
		const auto uses = collect_uses(function);
		std::unordered_set<const mir_instruction *> removed;
		std::unordered_map<const mir_operand *, operand> replacements;
		for (const auto &block : function.blocks)
			for (const auto &creation : block->instructions)
			{
				if (creation->opcode() != op::inst_newtuple)
					continue;
				aggregate_elimination edit;
				const auto usage = uses_of(uses, creation->result);
				if (!std::ranges::all_of(usage, [&](const operand_use &use) {
					return edit.project(uses, *creation, use) || edit.track_local(uses, *creation, use);
				}))
					continue;
				removed.insert(creation.get());
				removed.insert(edit.removed.begin(), edit.removed.end());
				replacements.insert(edit.replacements.begin(), edit.replacements.end());
			}
		if (removed.empty())
			return;

		const auto replace = [&](operand &value) {
			for (auto found = replacements.find(value.get()); found != replacements.end(); found = replacements.find(value.get()))
				value = found->second;
		};
		for (const auto &block : function.blocks)
		{
			for (const auto &instruction : block->instructions)
				if (!removed.contains(instruction.get()))
				{
					for (auto &argument : instruction->operands)
						replace(argument);
					for (auto &[predecessor, value] : instruction->phi_values)
						replace(value);
				}
			std::erase_if(block->instructions, [&](const auto &instruction) {
				if (!removed.contains(instruction.get()))
					return false;
				instruction->set_parent(nullptr);
				return true;
			});
		}
	}
}

void x::eliminate_nonescaping_aggregates(mir_module &module)
{
	for (const auto &function : module.functions)
		optimize_function(*function);
}
