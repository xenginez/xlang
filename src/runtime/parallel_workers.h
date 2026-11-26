#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "common/global.h"

namespace x
{
	struct enum_value
	{
		std::uint32_t type_index;
		std::int32_t number;
		bool operator==(const enum_value &) const = default;
	};

	struct wide_integer
	{
		basetype_t type;
		std::uint64_t bits;
		bool operator==(const wide_integer &) const = default;
	};

	struct floating_value
	{
		basetype_t type;
		double number;
		bool operator==(const floating_value &) const = default;
	};

	struct worker_null {};
	struct worker_aggregate_ref { std::size_t index; };
	class parallel_channel;
	class parallel_atomic;
	using parallel_channel_ref = std::shared_ptr<parallel_channel>;
	using parallel_atomic_ref = std::shared_ptr<parallel_atomic>;
	using worker_value = std::variant<std::monostate, std::int32_t, bool, std::string, enum_value,
		worker_aggregate_ref, wide_integer, floating_value, worker_null, parallel_channel_ref, parallel_atomic_ref>;

	struct worker_aggregate
	{
		enum class kind { array, tuple, closure, object };
		kind storage;
		std::uint32_t type_index;
		std::uint32_t target_index = 0;
		std::vector<worker_value> elements;
		std::shared_ptr<const std::vector<std::string>> object_fields;
	};

	struct worker_payload
	{
		worker_value root;
		std::vector<worker_aggregate> aggregates;
	};

	struct worker_result
	{
		worker_payload payload;
		bool failed = false;
		std::string output;
	};

	class parallel_worker_budget
	{
	public:
		bool try_acquire() noexcept
		{
			auto active = _active.load(std::memory_order_relaxed);
			while (active < 32)
				if (_active.compare_exchange_weak(active, active + 1, std::memory_order_relaxed))
					return true;
			return false;
		}

		void release() noexcept { _active.fetch_sub(1, std::memory_order_relaxed); }

	private:
		std::atomic<std::size_t> _active{0};
	};

	class parallel_workers
	{
	public:
		using job = std::function<worker_result(std::stop_token)>;

		struct completion
		{
			std::uint64_t id;
			worker_result result;
		};

		explicit parallel_workers(std::shared_ptr<parallel_worker_budget> inherited = {}, unsigned maximum_threads = 8);
		~parallel_workers();
		const std::shared_ptr<parallel_worker_budget> &budget() const { return _budget; }
		std::uint64_t submit(job run);
		bool cancel(std::uint64_t id);
		std::deque<completion> take_completed();
		void wait(std::optional<std::chrono::steady_clock::time_point> deadline);

	private:
		struct request
		{
			std::uint64_t id;
			job run;
		};

		void work(std::stop_token stop, std::size_t worker);
		void run_request(request item, std::stop_token stop);
		void reap_nested_threads();

		std::shared_ptr<parallel_worker_budget> _budget;
		bool _nested;

		std::mutex _mutex;
		std::condition_variable_any _changed;
		std::vector<std::deque<request>> _queues;
		std::size_t _queued = 0;
		std::map<std::uint64_t, std::stop_source> _running;
		std::deque<completion> _completed;
		std::uint64_t _next_id = 0;
		std::map<std::uint64_t, std::jthread> _nested_threads;
		std::vector<std::jthread> _threads;
	};
}
