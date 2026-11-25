#include <cstdint>
#include <cstring>
#include <string_view>

#include "runtime/gc.h"

namespace
{
	struct payload
	{
		int value;
		x::gc_ref<payload> child;

		void trace(const x::gc_visitor &visit) const { visit(child.node()); }
	};

	struct text_payload
	{
		std::string_view text;
		text_payload(std::span<std::byte> bytes, std::string_view source) noexcept
			: text(reinterpret_cast<const char *>(bytes.data()), bytes.size())
		{
			std::memcpy(bytes.data(), source.data(), source.size());
		}
		text_payload(std::span<std::byte> bytes, text_payload &&old) noexcept : text_payload(bytes, old.text) {}
		void trace(const x::gc_visitor &) const {}
	};

	std::uintptr_t address(x::gc_ref<payload> value)
	{
		return reinterpret_cast<std::uintptr_t>(value.operator->());
	}

	int check_incremental_marking()
	{
		std::size_t live = 0;
		x::gc_heap heap;
		const auto root = heap.make_movable<payload>(live, 1, payload{42, {}});
		const auto leaf = heap.make_movable<payload>(live, 1, payload{43, {}});
		const auto branch = heap.make_movable<payload>(live, 1, payload{44, leaf});
		const auto replacement = heap.make_movable<payload>(live, 1, payload{45, {}});
		const auto new_root = heap.make_movable<payload>(live, 1, payload{46, {}});
		heap.make_movable<payload>(live, 1, payload{0, {}});
		root->child = branch;
		x::gc_ref<payload> exposed;
		const auto roots = [&](const x::gc_visitor &visit) { visit(root.node()); visit(exposed.node()); };
		const auto original_address = address(root);
		if (heap.collect_slice(roots, 1) || !heap.collecting() || address(root) != original_address)
			return 7;
		const auto newborn = heap.make_movable<payload>(live, 1, payload{47, {}});
		root->child = replacement;
		heap.write_barrier(*root.node(), replacement.node());
		replacement->child = newborn;
		heap.write_barrier(*replacement.node(), newborn.node());
		exposed = new_root; // Stack and global references are rescanned even without a barrier.
		while (!heap.collect_slice(roots, 1)) {}
		if (live != 6 || root->child->child != newborn || exposed->value != 46 || heap.collecting() ||
			address(root) == original_address || heap.statistics().mark_slices < 5)
			return 8;
		heap.collect(roots, false);
		if (heap.statistics().old_nodes != 4)
			return 9;

		const auto delayed = heap.make_movable<payload>(live, 1, payload{48, {}});
		const auto temporary = heap.make_movable<payload>(live, 1, payload{49, delayed});
		const auto remembered = heap.make_movable<payload>(live, 1, payload{50, {}});
		exposed = temporary;
		if (heap.collect_slice(roots, 1))
			return 10;
		root->child = remembered;
		heap.write_barrier(*root.node(), remembered.node());
		while (!heap.collect_slice(roots, 1)) {}
		if (root->child != remembered || root->child->value != 50)
			return 11;

		const auto none = [](const x::gc_visitor &) {};
		exposed = heap.make_movable<payload>(live, 1, payload{51, temporary});
		if (heap.collect_slice(roots, 1))
			return 12;
		heap.collect(none, true);
		return live == 0 && !heap.collecting() ? 0 : 13;
	}

	int check_incremental_compaction()
	{
		std::size_t live = 0;
		x::gc_heap heap;
		const auto first = heap.make_movable<payload>(live, 1, payload{42, {}});
		const auto second = heap.make_movable<payload>(live, 1, payload{43, {}});
		first->child = second;
		const auto roots = [&](const x::gc_visitor &visit) { visit(first.node()); };
		heap.collect(roots, false);
		const auto first_before = address(first);
		const auto second_before = address(second);
		const auto initial = heap.statistics();
		heap.make_movable<payload>(live, 1, payload{0, {}});
		for (int step = 0; step < 10 && heap.statistics().compaction_slices == initial.compaction_slices; ++step)
			if (heap.collect_slice(roots, 1)) return 14;
		const auto partial = heap.statistics();
		if (!heap.collecting() || partial.compaction_slices != initial.compaction_slices + 1 ||
			partial.relocated_nodes != initial.relocated_nodes + 1 || partial.young_nodes + partial.old_nodes != 3 ||
			address(first) == first_before || address(second) != second_before || first->child->value != 43) return 15;
		const auto newborn = heap.make_movable<payload>(live, 1, payload{44, {}});
		first->child = newborn;
		heap.write_barrier(*first.node(), newborn.node());
		while (!heap.collect_slice(roots, 1)) {}
		if (live != 3 || first->child != newborn || newborn->value != 44 || heap.statistics().old_nodes != 2) return 16;
		heap.collect(roots, false);
		if (live != 3 || first->child != newborn || newborn->value != 44) return 17;
		heap.collect(roots, true);
		return live == 2 && first->child == newborn && first->value == 42 ? 0 : 18;
	}
}

int main()
{
	std::size_t live = 0;
	x::gc_heap heap;
	const auto root = heap.make_movable<payload>(live, 1, payload{42, {}});
	const auto alias = root;
	const auto roots = [&](const x::gc_visitor &visit) { visit(root.node()); };
	heap.make_movable<payload>(live, 1, payload{0, {}});
	const auto first = address(root);
	heap.collect(roots, false);
	if (live != 1 || root != alias || address(alias) == first || alias->value != 42)
		return 1;
	heap.collect(roots, false);
	const auto old = address(root);
	const auto child = heap.make_movable<payload>(live, 1, payload{17, {}});
	root->child = child;
	const auto nursery = address(child);
	heap.write_barrier(*root.node(), child.node());
	heap.collect(roots, false);
	if (live != 2 || address(root) != old || root->child != child || address(child) == nursery || child->value != 17)
		return 2;
	child->child = root;
	heap.collect(roots, true);
	if (live != 2 || address(root) == old || root->child->child != alias)
		return 3;
	heap.collect([](const x::gc_visitor &) {}, true);
	if (live != 0)
		return 4;

	constexpr std::string_view sample = "movable bytes";
	const auto text = heap.make_movable_with_tail<text_payload>(live, sample.size(), sample.size(), sample);
	const auto before = reinterpret_cast<std::uintptr_t>(text->text.data());
	heap.collect([&](const x::gc_visitor &visit) { visit(text.node()); }, true);
	if (live != sample.size() || text->text != sample || reinterpret_cast<std::uintptr_t>(text->text.data()) == before)
		return 5;
	const auto stats = heap.statistics();
	if (stats.minor_collections != 3 || stats.full_collections != 3 || stats.young_nodes != 1 || stats.old_nodes != 0 ||
		stats.reclaimed_nodes != 3 || stats.relocated_nodes != 6 || stats.relocated_bytes < sample.size() ||
		stats.mark_slices != 6 || stats.max_pause_nanoseconds < stats.last_pause_nanoseconds)
		return 6;
	if (const auto marking = check_incremental_marking()) return marking;
	return check_incremental_compaction();
}
