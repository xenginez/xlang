#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace x
{
	std::int64_t current_process_id();
	std::int32_t run_process(const std::string &file, std::span<const std::string> arguments);
	struct process_capture
	{
		std::int32_t status;
		std::vector<std::byte> output;
		std::vector<std::byte> error;
	};
	process_capture capture_process(const std::string &file, std::span<const std::string> arguments, std::span<const std::byte> input);

	enum class process_action { write, output, error, wait };
	struct process_request;
	using process_operation = std::shared_ptr<process_request>;
	using process_result = std::variant<std::monostate, std::int32_t, std::vector<std::byte>>;

	class child_processes
	{
	public:
		child_processes();
		~child_processes();
		std::int32_t spawn(const std::string &file, std::span<const std::string> arguments);
		process_operation start(process_action action, std::int32_t handle, std::int32_t count = 0,
			std::vector<std::byte> data = {});
		std::optional<process_result> poll(process_request &request);
		void close_input(std::int32_t handle);
		bool terminate(std::int32_t handle);
		void close(std::int32_t handle);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
