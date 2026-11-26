#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace x
{
	class http3_servers
	{
	public:
		http3_servers();
		~http3_servers();
		static bool available();
		std::int32_t listen(const std::string &address, std::int32_t port,
			const std::string &certificate, const std::string &key);
		std::int32_t local_port(std::int32_t server);
		void close(std::int32_t server);
		void poll(std::int32_t server);
		std::int32_t accept(std::int32_t server);
		bool connected(std::int32_t server, std::int32_t connection);
		void disconnect(std::int32_t server, std::int32_t connection);
		std::int64_t take_request(std::int32_t server, std::int32_t connection);
		std::vector<std::string> take_headers(std::int32_t server, std::int32_t connection, std::int64_t stream);
		std::vector<std::byte> take_body(std::int32_t server, std::int32_t connection, std::int64_t stream);
		void respond(std::int32_t server, std::int32_t connection, std::int64_t stream,
			std::int32_t status, std::vector<std::string> headers, std::vector<std::byte> body);
		bool response_pending(std::int32_t server, std::int32_t connection, std::int64_t stream);
		void cancel_response(std::int32_t server, std::int32_t connection, std::int64_t stream);

	private:
		struct state;
		std::unique_ptr<state> _state;
		state &table();
	};
}
