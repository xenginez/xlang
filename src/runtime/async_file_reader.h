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
	class async_file_reader
	{
	public:
		struct completion
		{
			std::uint64_t id;
			std::string text;
			bool failed = false;
		};

		async_file_reader();
		~async_file_reader();
		std::uint64_t submit(std::string path);
		std::deque<completion> take_completed();
		void wait(std::optional<std::chrono::steady_clock::time_point> deadline);

	private:
		struct request
		{
			std::uint64_t id;
			std::string path;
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
