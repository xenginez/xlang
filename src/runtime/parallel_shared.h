#pragma once

#include <atomic>

#include "parallel_workers.h"

namespace x
{
	class parallel_mailbox
	{
	public:
		struct completion
		{
			std::uint64_t id;
			worker_payload payload;
			bool failed = false;
		};

		void post(completion result);
		std::deque<completion> take_completed();
		void wait(std::optional<std::chrono::steady_clock::time_point> deadline);

	private:
		std::mutex _mutex;
		std::condition_variable _changed;
		std::deque<completion> _completed;
	};

	class parallel_channel
	{
	public:
		explicit parallel_channel(std::int32_t capacity);
		void send(const std::shared_ptr<parallel_mailbox> &owner, std::uint64_t id, worker_payload message);
		void receive(const std::shared_ptr<parallel_mailbox> &owner, std::uint64_t id);
		void close();
		bool cancel(const parallel_mailbox *owner, std::uint64_t id);

	private:
		struct request
		{
			std::shared_ptr<parallel_mailbox> owner;
			std::uint64_t id;
			worker_payload message;
		};

		std::mutex _mutex;
		std::size_t _capacity;
		bool _closed = false;
		std::deque<worker_payload> _messages;
		std::deque<request> _senders;
		std::deque<request> _receivers;
	};

	class parallel_atomic
	{
	public:
		explicit parallel_atomic(std::int64_t initial) : _value(initial) {}
		std::int64_t load() const { return _value.load(); }
		void store(std::int64_t value) { _value.store(value); }
		bool compare_exchange(std::int64_t expected, std::int64_t desired)
		{
			return _value.compare_exchange_strong(expected, desired);
		}
		std::int64_t add(std::int64_t amount);

	private:
		std::atomic<std::int64_t> _value;
	};
}
