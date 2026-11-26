#pragma once

#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "common/global.h"

namespace x
{
	struct foreign_callback_type;

	struct foreign_type
	{
		basetype_t scalar = basetype_t::void_;
		bool byte_buffer = false;
		std::optional<std::uint32_t> struct_index;
		std::vector<foreign_type> fields;
		std::shared_ptr<foreign_callback_type> callback;
	};

	struct foreign_callback_type
	{
		std::vector<foreign_type> parameters;
		foreign_type result;
	};

	struct foreign_signature
	{
		std::string library;
		std::string symbol;
		std::vector<foreign_type> parameters;
		foreign_type result;
		bool is_static = false;
		std::uint32_t fixed_arguments = 0;
		bool threaded = false;
	};

	struct foreign_value
	{
		std::uint64_t integer = 0;
		double number = 0.0;
		std::string text;
		std::span<std::byte> bytes;
		void *pointer = nullptr;
		std::vector<foreign_value> fields;
		std::function<foreign_value(std::span<const foreign_value>)> callback;
	};

	class foreign_callback_reply
	{
	public:
		bool claim();
		void finish(foreign_value value);
		foreign_value wait(std::int32_t timeout_ms);

	private:
		enum class status { queued, running, finished, expired };
		std::mutex _mutex;
		std::condition_variable _changed;
		status _status = status::queued;
		foreign_value _result;
	};

	struct foreign_callback_event
	{
		std::uint64_t serial;
		std::vector<foreign_value> arguments;
		std::shared_ptr<foreign_callback_reply> reply;
	};

	class foreign_runtime
	{
	public:
		explicit foreign_runtime(std::filesystem::path module_directory);
		~foreign_runtime();
		foreign_runtime(const foreign_runtime &) = delete;
		foreign_runtime &operator=(const foreign_runtime &) = delete;

		foreign_value call(const foreign_signature &signature, std::span<const foreign_value> arguments,
			const std::function<void()> &service_callbacks);
		bool callbacks_available() const;
		void *retain_callback(std::shared_ptr<const foreign_callback_type> type, foreign_value callback,
			std::optional<std::uint64_t> queued, std::int32_t timeout_ms = 0);
		bool release_callback(void *address, std::uint64_t serial);
		std::vector<foreign_callback_event> take_callback_events();

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
