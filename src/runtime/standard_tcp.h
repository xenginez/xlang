#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace x
{
	class tcp_network
	{
	public:
		tcp_network();
		~tcp_network();
		std::int32_t listen(const std::string &address, std::int32_t port);
		std::int32_t connect(const std::string &address, std::int32_t port, std::int32_t timeout_ms);
		std::int32_t accept(std::int32_t handle);
		std::int32_t local_port(std::int32_t handle);
		void timeout(std::int32_t handle, std::int32_t milliseconds);
		void send(std::int32_t handle, std::span<const std::byte> data);
		std::vector<std::byte> receive(std::int32_t handle, std::int32_t count);
		void close(std::int32_t handle);

	private:
		struct state;
		state &network();
		std::unique_ptr<state> _state;
	};
}
