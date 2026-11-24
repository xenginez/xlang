#pragma once

#include <cstddef>
#include <compare>
#include <functional>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace x
{
	class gc_node;
	using gc_visitor = std::function<void(gc_node *)>;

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
		void write_barrier(gc_node &owner, gc_node *child);
		void collect(const std::function<void(const gc_visitor &)> &roots, bool force_full);

	private:
		void remember_young_edges(gc_node &owner);

		gc_space _young_space;
		gc_space _old_space;
		std::vector<std::unique_ptr<gc_node>> _young;
		std::vector<std::unique_ptr<gc_node>> _old;
		std::vector<gc_node *> _remembered;
		unsigned _minor_collections = 0;
	};
}
