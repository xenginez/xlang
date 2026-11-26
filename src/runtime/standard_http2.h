#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace x
{
	class http2_sessions
	{
	public:
		http2_sessions();
		~http2_sessions();

		static bool available();
		std::int32_t open();
		void close(std::int32_t handle);
		bool active(std::int32_t handle);
		void feed(std::int32_t handle, std::span<const std::byte> data);
		std::vector<std::byte> drain(std::int32_t handle);
		std::int32_t take_request(std::int32_t handle);
		std::vector<std::string> take_headers(std::int32_t handle, std::int32_t stream);
		std::vector<std::byte> take_body(std::int32_t handle, std::int32_t stream);
		void respond(std::int32_t handle, std::int32_t stream, std::int32_t status,
			std::vector<std::string> headers, std::vector<std::byte> body);
		bool response_pending(std::int32_t handle, std::int32_t stream);

	private:
		struct state;
		state &table();
		std::unique_ptr<state> _state;
	};
}
