#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace x
{
	struct http_request
	{
		std::string method;
		std::string url;
		std::vector<std::string> headers;
		std::vector<std::byte> body;
		std::int32_t timeout_ms;
		std::string ca_file;
	};

	struct http_response
	{
		std::int32_t status = 0;
		std::vector<std::string> headers;
		std::vector<std::byte> body;
	};

	struct http_completion
	{
		std::uint64_t id;
		std::variant<http_response, std::string> result;
	};

	class http_client
	{
	public:
		http_client();
		~http_client();
		static bool available();
		std::uint64_t submit(http_request request);
		void cancel(std::uint64_t id);
		std::vector<http_completion> take_completed();
		void wait(std::chrono::steady_clock::time_point deadline);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
