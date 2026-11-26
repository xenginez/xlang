#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace x
{
	struct udp_datagram
	{
		std::vector<std::byte> data;
		std::string address;
		std::int32_t port;
	};

	enum class socket_action { accept, send, receive, receive_datagram, send_datagram, resolve, connect,
		accept_tls, send_tls, receive_tls };
	struct socket_destination;
	struct socket_lookup;
	struct socket_tls_handshake;

	struct socket_operation
	{
		socket_action action;
		std::int32_t handle;
		std::chrono::steady_clock::time_point deadline;
		std::vector<std::byte> bytes;
		std::size_t offset = 0;
		std::shared_ptr<const socket_destination> destination;
		std::shared_ptr<socket_lookup> lookup;
		std::shared_ptr<socket_tls_handshake> handshake;
		std::shared_ptr<bool> tls_operation;
		bool wait_write = false;
	};

	using socket_result = std::variant<std::monostate, std::int32_t, std::vector<std::byte>, udp_datagram,
		std::vector<std::string>>;

	class socket_network
	{
	public:
		socket_network();
		~socket_network();
		std::vector<std::string> resolve(const std::string &host);
		std::int32_t listen(const std::string &address, std::int32_t port);
		static bool tls_server_available();
		std::int32_t listen_tls(const std::string &address, std::int32_t port, const std::string &certificate,
			const std::string &key, std::span<const std::string> protocols = {});
		std::string tls_application_protocol(std::int32_t handle);
		socket_operation start_tls_accept(std::int32_t handle, std::int32_t timeout_ms);
		bool is_open(std::int32_t handle) const;
		void cancel(const socket_operation &operation);
		std::int32_t connect(const std::string &address, std::int32_t port, std::int32_t timeout_ms);
		std::int32_t accept(std::int32_t handle);
		std::int32_t local_port(std::int32_t handle);
		void timeout(std::int32_t handle, std::int32_t milliseconds);
		void send(std::int32_t handle, std::vector<std::byte> data);
		void shutdown_write(std::int32_t handle);
		std::vector<std::byte> receive(std::int32_t handle, std::int32_t count);
		std::int32_t bind_udp(const std::string &address, std::int32_t port);
		void send_udp(std::int32_t handle, const std::string &address, std::int32_t port, std::vector<std::byte> data);
		udp_datagram receive_udp(std::int32_t handle);
		void close(std::int32_t handle);
		socket_operation start(socket_action action, std::int32_t handle, std::int32_t count = 0,
			std::vector<std::byte> bytes = {});
		socket_operation start_udp_send(std::int32_t handle, const std::string &address, std::int32_t port,
			std::vector<std::byte> bytes);
		socket_operation start_lookup(socket_action action, std::string host, std::int32_t port, std::int32_t timeout_ms);
		std::optional<socket_result> poll(socket_operation &operation);
		void wait(std::span<const socket_operation *const> operations,
			std::chrono::steady_clock::time_point deadline);

	private:
		struct state;
		state &network();
		std::optional<socket_result> poll_lookup(socket_operation &operation);
		std::optional<socket_result> poll_tls(socket_operation &operation);
		socket_result run(socket_operation operation);
		std::unique_ptr<state> _state;
	};
}
