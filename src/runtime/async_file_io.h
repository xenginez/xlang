#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "standard_library.h"

namespace x
{
	class async_file_io
	{
	public:
		using operation = std::function<standard_value()>;

		struct completion
		{
			std::uint64_t id;
			standard_value payload;
			bool failed = false;
		};

		async_file_io();
		~async_file_io();
		std::uint64_t submit(operation run);
		static operation text_operation(std::string path, std::optional<std::string> contents);
		standard_value invoke(operation run);
		bool discard_pending(std::uint64_t id);
		std::deque<completion> take_completed();
		void wait(std::optional<std::chrono::steady_clock::time_point> deadline);

	private:
		struct request
		{
			std::uint64_t id;
			operation run;
			bool report = true;
		};
		std::uint64_t enqueue(operation run, bool report);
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
