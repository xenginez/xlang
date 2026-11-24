#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace x
{
	class async_file_io
	{
	public:
		struct completion
		{
			std::uint64_t id;
			std::optional<std::string> text;
			bool failed = false;
		};

		async_file_io();
		~async_file_io();
		std::uint64_t submit(std::string path, std::optional<std::string> contents);
		bool discard_pending(std::uint64_t id);
		std::deque<completion> take_completed();
		void wait(std::optional<std::chrono::steady_clock::time_point> deadline);

	private:
		struct request
		{
			std::uint64_t id;
			std::string path;
			std::optional<std::string> contents;
		};
		void work();

		std::mutex _mutex;
		std::condition_variable _changes;
		std::deque<request> _requests;
		std::deque<completion> _completed;
		std::uint64_t _next_id = 0;
		bool _stopping = false;
		std::jthread _worker;
	};
}
