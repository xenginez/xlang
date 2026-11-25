#pragma once

#include <cstddef>
#include <compare>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace x
{
	class gc_node;
	using gc_visitor = std::function<void(gc_node *)>;
	using gc_roots = std::function<void(const gc_visitor &)>;

	class gc_space
	{
	public:
		static constexpr std::size_t aligned_size(std::size_t bytes)
		{
			constexpr auto alignment = alignof(std::max_align_t);
			return (bytes + alignment - 1) / alignment * alignment;
		}

		void reserve(std::size_t bytes);
		void *take(std::size_t bytes) noexcept;

	private:
		struct block
		{
			std::unique_ptr<std::byte[]> data;
			std::size_t remaining;
			std::size_t used = 0;
		};
		std::vector<block> _blocks;
	};

	class gc_node
	{
	public:
		gc_node(std::size_t &used, std::size_t cost);
		virtual ~gc_node();
		gc_node(const gc_node &) = delete;
		gc_node &operator=(const gc_node &) = delete;
		virtual void trace(const gc_visitor &) const {}

	private:
		friend class gc_heap;
		virtual std::size_t relocation_size() const noexcept { return 0; }
		virtual void relocate(gc_space &) noexcept {}
		std::size_t &_used;
		std::size_t _cost;
		bool _marked = false;
		bool _old = false;
		bool _remembered = false;
		unsigned _survivals = 0;
	};

	template<class T>
	class gc_movable_node final : public gc_node
	{
	public:
		template<class... Args>
		gc_movable_node(std::size_t &used, std::size_t cost, gc_space &space, std::size_t tail_bytes, Args &&...args)
			: gc_node(used, cost), _tail_bytes(tail_bytes)
		{
			static_assert(alignof(T) <= alignof(std::max_align_t));
			space.reserve(relocation_size());
			auto *memory = static_cast<std::byte *>(space.take(relocation_size()));
			if constexpr (has_tail)
				_value = std::construct_at(reinterpret_cast<T *>(memory), tail(memory), std::forward<Args>(args)...);
			else
				_value = std::construct_at(reinterpret_cast<T *>(memory), std::forward<Args>(args)...);
		}
		~gc_movable_node() override { std::destroy_at(_value); }
		void trace(const gc_visitor &visit) const override { _value->trace(visit); }
		T *get() const { return _value; }

	private:
		friend class gc_heap;
		static constexpr bool has_tail = std::is_nothrow_constructible_v<T, std::span<std::byte>, T &&>;
		std::size_t relocation_size() const noexcept override { return gc_space::aligned_size(sizeof(T) + _tail_bytes); }
		std::span<std::byte> tail(std::byte *memory) const noexcept { return {memory + sizeof(T), _tail_bytes}; }
		void relocate(gc_space &space) noexcept override
		{
			auto *memory = static_cast<std::byte *>(space.take(relocation_size()));
			auto *target = reinterpret_cast<T *>(memory);
			if constexpr (has_tail)
				std::construct_at(target, tail(memory), std::move(*_value));
			else
			{
				static_assert(std::is_nothrow_move_constructible_v<T>);
				std::construct_at(target, std::move(*_value));
			}
			std::destroy_at(_value);
			_value = target;
		}
		T *_value;
		std::size_t _tail_bytes;
	};

	// A reference keeps object identity when the collector relocates its payload.
	template<class T>
	class gc_ref
	{
	public:
		gc_ref() = default;
		explicit gc_ref(std::nullptr_t) {}
		explicit operator bool() const { return _node != nullptr; }
		T *operator->() const { return _node->get(); }
		T &operator*() const { return *_node->get(); }
		gc_node *node() const { return _node; }
		auto operator<=>(const gc_ref &) const = default;

	private:
		friend class gc_heap;
		explicit gc_ref(gc_movable_node<T> *node) : _node(node) {}
		gc_movable_node<T> *_node = nullptr;
	};

	template<class T, class Data>
	struct gc_movable_update
	{
		gc_ref<T> target;
		std::size_t cost;
		std::size_t tail_bytes;
		Data data;
	};

	struct gc_statistics
	{
		std::uint64_t minor_collections = 0;
		std::uint64_t full_collections = 0;
		std::uint64_t young_nodes = 0;
		std::uint64_t old_nodes = 0;
		std::uint64_t reclaimed_nodes = 0;
		std::uint64_t relocated_nodes = 0;
		std::uint64_t relocated_bytes = 0;
		std::uint64_t mark_slices = 0;
		std::uint64_t compaction_slices = 0;
		std::uint64_t last_pause_nanoseconds = 0;
		std::uint64_t max_pause_nanoseconds = 0;
	};

	class gc_heap
	{
	public:
		void add(std::unique_ptr<gc_node> node);
		template<class T, class... Args>
		gc_ref<T> make_movable(std::size_t &used, std::size_t cost, Args &&...args)
		{
			return make_movable_with_tail<T>(used, cost, 0, std::forward<Args>(args)...);
		}
		template<class T, class... Args>
		gc_ref<T> make_movable_with_tail(std::size_t &used, std::size_t cost, std::size_t tail_bytes, Args &&...args)
		{
			auto node = std::make_unique<gc_movable_node<T>>(used, cost, _young_space, tail_bytes, std::forward<Args>(args)...);
			const gc_ref<T> result(node.get());
			add(std::move(node));
			return result;
		}
		template<class T, class Visitor>
		void visit_movable(Visitor visit)
		{
			const auto visit_generation = [&](const auto &generation) {
				for (const auto &node : generation)
					if (auto *object = dynamic_cast<gc_movable_node<T> *>(node.get()))
						visit(gc_ref<T>(object));
			};
			visit_generation(_young);
			visit_generation(_old);
			if (_compacting)
			{
				visit_generation(_compacting->young);
				visit_generation(_compacting->old);
			}
		}

		template<class T, class Data>
		void update_movable(std::span<const gc_movable_update<T, Data>> updates)
		{
			static_assert(std::is_nothrow_constructible_v<T, std::span<std::byte>, const Data &>);
			std::size_t young_bytes = 0, old_bytes = 0;
			for (const auto &update : updates)
			{
				auto &bytes = update.target._node->_old ? old_bytes : young_bytes;
				bytes += gc_space::aligned_size(sizeof(T) + update.tail_bytes);
			}
			_young_space.reserve(young_bytes);
			_old_space.reserve(old_bytes);
			_remembered.reserve(_remembered.size() + updates.size());
			for (const auto &update : updates)
			{
				auto &node = *update.target._node;
				auto &space = node._old ? _old_space : _young_space;
				node._tail_bytes = update.tail_bytes;
				auto *memory = static_cast<std::byte *>(space.take(node.relocation_size()));
				auto *result = std::construct_at(reinterpret_cast<T *>(memory), node.tail(memory), update.data);
				std::destroy_at(node._value);
				node._value = result;
				node._used = node._used - node._cost + update.cost;
				node._cost = update.cost;
				if (node._old)
					remember_young_edges(node);
			}
		}
		void write_barrier(gc_node &owner, gc_node *child);
		void collect(const gc_roots &roots, bool force_full);
		bool collecting() const { return _marking.has_value() || _compacting.has_value(); }
		bool collect_slice(const gc_roots &roots, std::size_t budget);
		gc_statistics statistics() const
		{
			auto result = _statistics;
			result.young_nodes = _young.size();
			result.old_nodes = _old.size();
			if (_compacting)
			{
				result.young_nodes += _compacting->young.size() - _compacting->next_young;
				result.old_nodes += _compacting->old.size() - _compacting->next_old;
			}
			return result;
		}

	private:
		void remember_young_edges(gc_node &owner);
		void mark(gc_node *node);
		bool collect_slice(const gc_roots &roots, std::size_t budget, bool force_full);
		void begin_compaction(bool full);
		bool compact_slice(std::size_t budget);
		struct marking_state
		{
			bool full;
			std::size_t remembered_offset = 0;
			std::vector<gc_node *> pending;
		};
		struct compaction_state
		{
			bool full = false;
			gc_space young_space, old_space;
			std::vector<std::unique_ptr<gc_node>> young, old;
			std::size_t next_young = 0, next_old = 0;
		};

		gc_space _young_space;
		gc_space _old_space;
		std::vector<std::unique_ptr<gc_node>> _young;
		std::vector<std::unique_ptr<gc_node>> _old;
		std::vector<gc_node *> _remembered;
		unsigned _minor_collections = 0;
		gc_statistics _statistics;
		std::optional<marking_state> _marking;
		std::optional<compaction_state> _compacting;
	};
}
