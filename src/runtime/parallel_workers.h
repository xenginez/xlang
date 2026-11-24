#pragma once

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

	struct worker_aggregate;
	struct worker_null {};
	class parallel_channel;
	class parallel_atomic;
	using parallel_channel_ref = std::shared_ptr<parallel_channel>;
	using parallel_atomic_ref = std::shared_ptr<parallel_atomic>;
	using worker_aggregate_ref = std::shared_ptr<const worker_aggregate>;
	using worker_value = std::variant<std::monostate, std::int32_t, bool, std::string, enum_value,
		worker_aggregate_ref, wide_integer, floating_value, worker_null, parallel_channel_ref, parallel_atomic_ref>;

	struct worker_aggregate
	{
		enum class kind { array, tuple, closure };
		kind storage;
		std::uint32_t type_index;
		std::uint32_t target_index;
		std::vector<worker_value> elements;
	};

	struct worker_result
	{
		worker_value payload;
		bool failed = false;
		std::string output;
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

		parallel_workers();
		~parallel_workers();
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

		std::mutex _mutex;
		std::condition_variable_any _changed;
		std::vector<std::deque<request>> _queues;
		std::size_t _queued = 0;
		std::map<std::uint64_t, std::stop_source> _running;
		std::deque<completion> _completed;
		std::uint64_t _next_id = 0;
		std::vector<std::jthread> _threads;
	};
}
