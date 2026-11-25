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
	return stats.minor_collections == 3 && stats.full_collections == 3 && stats.young_nodes == 1 && stats.old_nodes == 0 &&
		stats.reclaimed_nodes == 3 && stats.relocated_nodes == 6 && stats.relocated_bytes >= sample.size() &&
		stats.mark_slices == 6 && stats.max_pause_nanoseconds >= stats.last_pause_nanoseconds ? 0 : 6;
}
