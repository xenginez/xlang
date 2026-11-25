#include "gc.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <limits>

void x::gc_space::reserve(std::size_t bytes)
{
	if (bytes == 0 || (!_blocks.empty() && bytes <= _blocks.back().remaining))
		return;
	const auto capacity = std::max(bytes, std::size_t{64 * 1024});
	_blocks.push_back({std::unique_ptr<std::byte[]>(new std::byte[capacity]), capacity});
}

void *x::gc_space::take(std::size_t bytes) noexcept
{
	auto &block = _blocks.back();
	assert(bytes <= block.remaining);
	auto *result = block.data.get() + block.used;
	block.used += bytes;
	block.remaining -= bytes;
	return result;
}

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
	auto *added = node.get();
	_young.push_back(std::move(node));
	if (_marking)
		mark(added);
}

void x::gc_heap::write_barrier(gc_node &owner, gc_node *child)
{
	if (owner._old && child && !child->_old && !owner._remembered)
	{
		_remembered.push_back(&owner);
		owner._remembered = true;
	}
	if (_marking && (owner._marked || (owner._old && !_marking->full)))
		mark(child);
}

void x::gc_heap::remember_young_edges(gc_node &owner)
{
	owner.trace([&](gc_node *child) { write_barrier(owner, child); });
}

void x::gc_heap::mark(gc_node *node)
{
	if (node && !node->_marked && (_marking->full || !node->_old))
	{
		_marking->pending.push_back(node);
		node->_marked = true;
	}
}

void x::gc_heap::collect(const gc_roots &roots, bool force_full)
{
	while (!collect_slice(roots, std::numeric_limits<std::size_t>::max(), force_full)) {}
}

bool x::gc_heap::collect_slice(const gc_roots &roots, std::size_t budget)
{
	return collect_slice(roots, budget, false);
}

bool x::gc_heap::collect_slice(const gc_roots &roots, std::size_t budget, bool force_full)
{
	const auto started = std::chrono::steady_clock::now();
	if (force_full && _marking && !_marking->full)
	{
		for (const auto &node : _young)
			node->_marked = false;
		_marking.reset();
	}
	if (!_marking)
		_marking.emplace(marking_state{force_full || _minor_collections >= 8});
	auto &marking = *_marking;
	const gc_visitor record = [&](gc_node *node) { mark(node); };
	// The mutator can change stack and global roots between slices.
	roots(record);
	for (std::size_t remaining = std::max(std::size_t{1}, budget); remaining > 0; --remaining)
	{
		if (!marking.full && marking.remembered_offset < _remembered.size())
			_remembered[marking.remembered_offset++]->trace(record);
		else if (!marking.pending.empty())
		{
			const auto *current = marking.pending.back();
			marking.pending.pop_back();
			current->trace(record);
		}
		else
			break;
	}
	const bool finished = marking.pending.empty() && (marking.full || marking.remembered_offset == _remembered.size());
	if (finished)
	{
		const bool full = marking.full;
		_marking.reset();
		try { compact(full); }
		catch (...)
		{
			for (const auto *generation : {&_young, &_old})
				for (const auto &node : *generation)
					node->_marked = false;
			throw;
		}
	}
	++_statistics.mark_slices;
	const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started);
	_statistics.last_pause_nanoseconds = static_cast<std::uint64_t>(elapsed.count());
	_statistics.max_pause_nanoseconds = std::max(_statistics.max_pause_nanoseconds, _statistics.last_pause_nanoseconds);
	return finished;
}

void x::gc_heap::compact(bool full)
{
	const auto count = _young.size() + _old.size();
	std::size_t young_bytes = 0;
	std::size_t old_bytes = 0;
	std::size_t promotions = 0;
	std::size_t relocations = 0;
	for (const auto &node : _young)
		if (node->_marked)
		{
			relocations += node->relocation_size() != 0;
			if (node->_survivals == 0)
				young_bytes += node->relocation_size();
			else
			{
				old_bytes += node->relocation_size();
				++promotions;
			}
		}
	if (full)
		for (const auto &node : _old)
			if (node->_marked)
			{
				old_bytes += node->relocation_size();
				relocations += node->relocation_size() != 0;
			}
	gc_space compacted_young;
	gc_space compacted_old;
	auto &old_target = full ? compacted_old : _old_space;
	// Reserve destinations before moving any survivor. Anchors stay in place during compaction.
	compacted_young.reserve(young_bytes);
	old_target.reserve(old_bytes);
	if (_old.size() + promotions > _old.capacity())
		_old.reserve(std::max(_old.size() + promotions, _old.capacity() + _old.capacity() / 2));
	if (full)
		_remembered.reserve(_old.size() + promotions);
	else
		_remembered.reserve(_remembered.size() + promotions);

	if (full)
	{
		_remembered.clear();
		std::erase_if(_old, [](const auto &node) { return !node->_marked; });
		for (const auto &node : _old)
		{
			node->relocate(old_target);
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
			node->relocate(old_target);
			node->_old = true;
			_old.push_back(std::move(node));
		}
		else
		{
			node->relocate(compacted_young);
			if (kept != i)
				_young[kept] = std::move(node);
			++kept;
		}
	}
	_young.resize(kept);
	_young_space = std::move(compacted_young);
	if (full)
		_old_space = std::move(compacted_old);

	for (std::size_t i = full ? 0 : previously_old; i < _old.size(); ++i)
		remember_young_edges(*_old[i]);
	if (full)
		++_statistics.full_collections;
	else
		++_statistics.minor_collections;
	_statistics.reclaimed_nodes += count - _young.size() - _old.size();
	_statistics.relocated_nodes += relocations;
	_statistics.relocated_bytes += young_bytes + old_bytes;
}
