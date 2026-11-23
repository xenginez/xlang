#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace x
{
	class gc_node;
	using gc_visitor = std::function<void(gc_node *)>;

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
		std::size_t &_used;
		std::size_t _cost;
		bool _marked = false;
		bool _old = false;
		bool _remembered = false;
		unsigned _survivals = 0;
	};

	class gc_heap
	{
	public:
		void add(std::unique_ptr<gc_node> node);
		void write_barrier(gc_node &owner, gc_node *child);
		void collect(const std::function<void(const gc_visitor &)> &roots, bool force_full);

	private:
		void remember_young_edges(gc_node &owner);

		std::vector<std::unique_ptr<gc_node>> _young;
		std::vector<std::unique_ptr<gc_node>> _old;
		std::vector<gc_node *> _remembered;
		unsigned _minor_collections = 0;
	};
}
