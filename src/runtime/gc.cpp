#include "gc.h"

#include <algorithm>

x::gc_node::gc_node(std::size_t &used, std::size_t cost) : _used(used), _cost(cost)
{
	_used += _cost;
}

x::gc_node::~gc_node()
{
	_used -= _cost;
}

void x::gc_heap::add(std::unique_ptr<gc_node> node)
{
	_young.push_back(std::move(node));
}

void x::gc_heap::write_barrier(gc_node &owner, gc_node *child)
{
	if (owner._old && child && !child->_old && !owner._remembered)
	{
		_remembered.push_back(&owner);
		owner._remembered = true;
	}
}

void x::gc_heap::remember_young_edges(gc_node &owner)
{
	owner.trace([&](gc_node *child) { write_barrier(owner, child); });
}

void x::gc_heap::collect(const std::function<void(const gc_visitor &)> &roots, bool force_full)
{
	const bool full = force_full || _minor_collections >= 8;
	std::vector<gc_node *> pending;
	const gc_visitor mark = [&](gc_node *node) {
		if (node && !node->_marked && (full || !node->_old))
		{
			node->_marked = true;
			pending.push_back(node);
		}
	};
	roots(mark);
	if (!full)
		for (const auto *owner : _remembered)
			owner->trace(mark);
	while (!pending.empty())
	{
		const auto *current = pending.back();
		pending.pop_back();
		current->trace(mark);
	}

	if (full)
	{
		_remembered.clear();
		std::erase_if(_old, [](const auto &node) { return !node->_marked; });
		for (const auto &node : _old)
		{
			node->_marked = false;
			node->_remembered = false;
		}
		_minor_collections = 0;
	}
	else
		++_minor_collections;

	const auto previously_old = _old.size();
	std::size_t kept = 0;
	for (std::size_t i = 0; i < _young.size(); ++i)
	{
		auto &node = _young[i];
		if (!node->_marked)
			continue;
		node->_marked = false;
		if (++node->_survivals >= 2)
		{
			node->_old = true;
			_old.push_back(std::move(node));
		}
		else
		{
			if (kept != i)
				_young[kept] = std::move(node);
			++kept;
		}
	}
	_young.resize(kept);

	for (std::size_t i = full ? 0 : previously_old; i < _old.size(); ++i)
		remember_young_edges(*_old[i]);
}
