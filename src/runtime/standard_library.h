#pragma once

#include <cstddef>
#include <iosfwd>
#include <string>
#include <variant>
#include <vector>

#include "common/standard_library.h"
#include "standard_file.h"
#include "standard_http2.h"
#include "standard_http3.h"
#include "standard_process.h"
#include "standard_socket.h"
#include "standard_watch.h"
#include "standard_websocket.h"

namespace x
{
	using standard_value = std::variant<std::monostate, bool, std::int32_t, std::int64_t, double,
		std::string, std::vector<std::byte>, std::vector<std::string>, udp_datagram, process_capture>;

	class standard_library
	{
	public:
		explicit standard_library(std::ostream &output) : _output(output) {}
		standard_value invoke(standard_function function, std::span<standard_value> arguments);
		socket_operation start_socket(standard_function function, std::span<standard_value> arguments);
		process_operation start_process(standard_function function, std::span<standard_value> arguments);
		std::optional<process_result> poll_process(process_request &request) { return _processes.poll(request); }
		std::optional<socket_result> poll_socket(socket_operation &operation) { return _network.poll(operation); }
		void cancel_socket(const socket_operation &operation) { _network.cancel(operation); }
		void wait_sockets(std::span<const socket_operation *const> operations, std::chrono::steady_clock::time_point deadline)
		{
			_network.wait(operations, deadline);
		}

	private:
		std::ostream &_output;
		file_streams _files;
		socket_network _network;
		http2_sessions _http2;
		http3_servers _http3;
		websocket_inflaters _websocket;
		directory_watches _watches;
		child_processes _processes;
	};
}
