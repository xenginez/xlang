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
	const auto unlimited = std::numeric_limits<std::size_t>::max();
	if (force_full && _compacting)
		collect_slice(roots, unlimited, false);
	while (!collect_slice(roots, unlimited, force_full)) {}
}

bool x::gc_heap::collect_slice(const gc_roots &roots, std::size_t budget)
{
	return collect_slice(roots, budget, false);
}

bool x::gc_heap::collect_slice(const gc_roots &roots, std::size_t budget, bool force_full)
{
	const auto started = std::chrono::steady_clock::now();
	const auto finish_slice = [&](bool finished) {
		const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started);
		_statistics.last_pause_nanoseconds = static_cast<std::uint64_t>(elapsed.count());
		_statistics.max_pause_nanoseconds = std::max(_statistics.max_pause_nanoseconds, _statistics.last_pause_nanoseconds);
		return finished;
	};
	if (_compacting)
	{
		++_statistics.compaction_slices;
		return finish_slice(compact_slice(budget));
	}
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
		begin_compaction(full);
	}
	++_statistics.mark_slices;
	return finish_slice(false);
}

void x::gc_heap::begin_compaction(bool full)
{
	auto &state = _compacting.emplace();
	state.full = full;
	state.young = std::move(_young);
	state.young_space = std::move(_young_space);
	if (full)
	{
		state.old = std::move(_old);
		state.old_space = std::move(_old_space);
		_remembered.clear();
	}
}

bool x::gc_heap::compact_slice(std::size_t budget)
{
	auto &state = *_compacting;
	constexpr std::size_t slice_bytes = 256 * 1024;
	const bool unlimited = budget == std::numeric_limits<std::size_t>::max();
	std::size_t copied = 0;
	const auto reserve_entry = [](auto &entries) {
		if (entries.size() == entries.capacity())
			entries.reserve(entries.size() + std::max(std::size_t{16}, entries.size() / 2));
	};
	for (std::size_t processed = 0; processed < std::max(std::size_t{1}, budget); ++processed)
	{
		const bool old = state.next_old < state.old.size();
		if (!old && state.next_young == state.young.size()) break;
		auto &index = old ? state.next_old : state.next_young;
		auto &node = (old ? state.old : state.young)[index];
		if (!node->_marked)
		{
			node.reset();
			++index;
			++_statistics.reclaimed_nodes;
			continue;
		}

		const auto bytes = node->relocation_size();
		if (!unlimited && processed != 0 && bytes > slice_bytes - copied) break;
		const bool promote = !old && node->_survivals >= 1;
		const bool tenured = old || promote;
		auto &target = tenured ? _old : _young;
		auto &space = tenured ? _old_space : _young_space;
		space.reserve(bytes);
		reserve_entry(target);
		bool remembered = false;
		if (tenured)
		{
			// Rebuild remembered edges after observing the latest payload, including mutations between slices.
			node->trace([&](gc_node *child) { remembered |= child && child != node.get() && !child->_old; });
			if (remembered) reserve_entry(_remembered);
		}

		node->relocate(space);
		node->_marked = false;
		node->_remembered = remembered;
		if (!old) ++node->_survivals;
		node->_old = tenured;
		if (remembered) _remembered.push_back(node.get());
		target.push_back(std::move(node));
		++index;
		if (bytes != 0)
		{
			++_statistics.relocated_nodes;
			_statistics.relocated_bytes += bytes;
			copied += bytes;
			if (!unlimited && copied >= slice_bytes) break;
		}
	}
	if (state.next_old != state.old.size() || state.next_young != state.young.size()) return false;
	if (state.full)
	{
		_minor_collections = 0;
		++_statistics.full_collections;
	}
	else
	{
		++_minor_collections;
		++_statistics.minor_collections;
	}
	_compacting.reset();
	return true;
}
