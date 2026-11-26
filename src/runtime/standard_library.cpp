#include "standard_library.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#endif

#include "common/module_file.h"
#include "standard_http.h"
#include "standard_process.h"
#include "standard_regex.h"
#include "standard_time.h"

namespace
{
	std::vector<std::byte> secure_random(std::int32_t size)
	{
		if (size < 1 || size > 1048576)
			throw std::runtime_error("random byte count must be between 1 and 1048576");
		std::vector<std::byte> result(size);
#ifdef _WIN32
		if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(result.data()), static_cast<ULONG>(size),
			BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
			throw std::runtime_error("cannot get secure random bytes");
#else
		std::ifstream random("/dev/urandom", std::ios::binary);
		if (!random.read(reinterpret_cast<char *>(result.data()), size))
			throw std::runtime_error("cannot get secure random bytes");
#endif
		return result;
	}

	std::vector<std::string> split_text(std::string_view text, std::string_view separator)
	{
		if (separator.empty())
			throw std::runtime_error("text separator cannot be empty");
		std::vector<std::string> result;
		for (;;)
		{
			if (result.size() == 1024 * 1024)
				throw std::runtime_error("text split exceeds array size limit");
			const auto position = text.find(separator);
			result.emplace_back(text.substr(0, position));
			if (position == std::string_view::npos)
				return result;
			text.remove_prefix(position + separator.size());
		}
	}

	std::string join_text(std::span<const std::string> pieces, std::string_view separator)
	{
		std::string result;
		const auto append = [&](std::string_view part) {
			if (part.size() > x::module::max_file_size - result.size())
				throw std::runtime_error("joined text exceeds 16 MiB");
			result.append(part);
		};
		for (std::size_t i = 0; i < pieces.size(); ++i)
		{
			if (i != 0)
				append(separator);
			append(pieces[i]);
		}
		return result;
	}

	double finite(double result)
	{
		if (!std::isfinite(result))
			throw std::runtime_error("numeric result is outside the finite float64 domain");
		return result;
	}

	std::filesystem::path path_from(const std::string &text)
	{
		if (text.find('\0') != std::string::npos)
			throw std::runtime_error("path cannot contain NUL bytes");
		return x::utf8_path(text);
	}

	std::string path_text(const std::filesystem::path &path)
	{
		const auto text = path.generic_u8string();
		return {text.begin(), text.end()};
	}

	std::string file_stamp(const std::filesystem::path &path)
	{
		std::error_code error;
		const auto missing = [&] {
			return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
		};
		const auto status = std::filesystem::status(path, error);
		if (missing() || status.type() == std::filesystem::file_type::not_found)
			return {};
		if (error)
			throw std::system_error(error, "cannot inspect watched path");
		const auto modified = std::filesystem::last_write_time(path, error);
		if (missing())
			return {};
		if (error)
			throw std::system_error(error, "cannot read watched path timestamp");
		const auto size = std::filesystem::is_regular_file(status) ? std::filesystem::file_size(path, error) : 0;
		if (missing())
			return {};
		if (error)
			throw std::system_error(error, "cannot read watched path size");
		return std::to_string(static_cast<int>(status.type())) + "|" +
			std::to_string(modified.time_since_epoch().count()) + "|" + std::to_string(size);
	}

	std::optional<std::string> environment(const std::string &name)
	{
		if (name.empty() || name.find('=') != std::string::npos || name.find('\0') != std::string::npos)
			throw std::runtime_error("invalid environment variable name");
#ifdef _WIN32
		wchar_t *buffer = nullptr;
		if (_wdupenv_s(&buffer, nullptr, x::utf8_path(name).c_str()) != 0)
			throw std::runtime_error("cannot read environment variable");
		const std::unique_ptr<wchar_t, decltype(&std::free)> value(buffer, std::free);
		if (value)
		{
			const auto text = std::filesystem::path(value.get()).u8string();
			return std::string(text.begin(), text.end());
		}
#else
		if (const auto *value = std::getenv(name.c_str()))
			return std::string(value);
#endif
		return {};
	}

	std::string platform()
	{
#if defined(_WIN32)
		return "windows";
#elif defined(__ANDROID__)
		return "android";
#elif defined(__APPLE__)
		return "darwin";
#elif defined(__linux__)
		return "linux";
#elif defined(__FreeBSD__)
		return "freebsd";
#else
		return "unknown";
#endif
	}

	std::string architecture()
	{
#if defined(_M_X64) || defined(__x86_64__)
		return "x86_64";
#elif defined(_M_ARM64) || defined(__aarch64__)
		return "arm64";
#elif defined(_M_IX86) || defined(__i386__)
		return "x86";
#elif defined(_M_ARM) || defined(__arm__)
		return "arm";
#elif defined(__riscv)
		return "riscv";
#else
		return "unknown";
#endif
	}

	std::int64_t thread_id()
	{
		static std::atomic<std::int64_t> next{1};
		thread_local const auto id = next.fetch_add(1, std::memory_order_relaxed);
		return id;
	}
}

x::standard_value x::standard_library::invoke(standard_function function, std::span<standard_value> arguments)
{
	using fn = standard_function;
	const auto text = [&](std::size_t index) -> const std::string & { return std::get<std::string>(arguments[index]); };
	const auto number = [&](std::size_t index) { return std::get<double>(arguments[index]); };
	const auto integer = [&](std::size_t index) { return std::get<std::int32_t>(arguments[index]); };
	const auto path = [&](std::size_t index) { return path_from(text(index)); };
	switch (function)
	{
	case fn::print: case fn::println:
		_output << text(0);
		if (function == fn::println)
			_output << '\n';
		if (!_output)
			throw std::runtime_error("cannot write standard output");
		return {};
	case fn::read_line:
	{
		static std::mutex standard_input;
		std::lock_guard lock(standard_input);
		std::string line;
		for (char ch; std::cin.get(ch);)
		{
			if (ch == '\n')
			{
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				return line;
			}
			if (line.size() == module::max_file_size)
				throw std::runtime_error("input line exceeds 16 MiB");
			line.push_back(ch);
		}
		if (!std::cin.eof() || line.empty())
			throw std::runtime_error("end of standard input");
		return line;
	}
	case fn::to_bytes:
	{
		const auto bytes = std::as_bytes(std::span(text(0)));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}
	case fn::from_bytes:
	{
		const auto &bytes = std::get<std::vector<std::byte>>(arguments[0]);
		return bytes.empty() ? std::string{} : std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size());
	}
	case fn::sqrt: return finite(std::sqrt(number(0)));
	case fn::pow: return finite(std::pow(number(0), number(1)));
	case fn::floor: return std::floor(number(0));
	case fn::ceil: return std::ceil(number(0));
	case fn::round: return std::round(number(0));
	case fn::exp: return finite(std::exp(number(0)));
	case fn::log: return finite(std::log(number(0)));
	case fn::regex_matches: return regex_matches(text(0), text(1));
	case fn::regex_search: return regex_search(text(0), text(1));
	case fn::regex_replace: return regex_replace(text(0), text(1), text(2));
	case fn::fs_read: case fn::fs_read_async:
	{
		auto bytes = read_file(path(0));
		if (bytes.size() > 1024 * 1024)
			throw std::runtime_error("file exceeds byte array size limit");
		return bytes;
	}
	case fn::fs_write: case fn::fs_write_async:
		write_file_atomically(path(0), std::get<std::vector<std::byte>>(arguments[1]));
		return {};
	case fn::fs_exists: return std::filesystem::exists(path(0));
	case fn::fs_is_file: return std::filesystem::is_regular_file(path(0));
	case fn::fs_is_directory: return std::filesystem::is_directory(path(0));
	case fn::fs_create_directories: return std::filesystem::create_directories(path(0));
	case fn::fs_remove: return std::filesystem::remove(path(0));
	case fn::fs_size:
	{
		const auto size = std::filesystem::file_size(path(0));
		if (size > static_cast<std::uintmax_t>(std::numeric_limits<std::int64_t>::max()))
			throw std::runtime_error("file size exceeds int64 range");
		return static_cast<std::int64_t>(size);
	}
	case fn::fs_list:
	{
		std::vector<std::string> names;
		for (const auto &entry : std::filesystem::directory_iterator(path(0)))
		{
			if (names.size() >= 1024 * 1024)
				throw std::runtime_error("directory exceeds array size limit");
			names.push_back(path_text(entry.path().filename()));
		}
		std::ranges::sort(names);
		return names;
	}
	case fn::path_join: return path_text(path(0) / path(1));
	case fn::path_parent: return path_text(path(0).parent_path());
	case fn::path_name: return path_text(path(0).filename());
	case fn::path_extension: return path_text(path(0).extension());
	case fn::path_normalize: return path_text(path(0).lexically_normal());
	case fn::path_absolute: return path_text(std::filesystem::absolute(path(0)));
	case fn::path_canonical: return path_text(std::filesystem::canonical(path(0)));
	case fn::path_is_absolute: return path(0).is_absolute();
	case fn::file_open_read: return _files.open_read(path(0));
	case fn::file_open_write: return _files.open_write(path(0), std::get<bool>(arguments[1]));
	case fn::file_read: case fn::file_read_async: return _files.read(integer(0), integer(1));
	case fn::file_seek: case fn::file_seek_async: _files.seek(integer(0), std::get<std::int64_t>(arguments[1])); return {};
	case fn::file_write: case fn::file_write_async: _files.write(integer(0), std::get<std::vector<std::byte>>(arguments[1])); return {};
	case fn::file_flush: case fn::file_flush_async: _files.flush(integer(0)); return {};
	case fn::file_close: _files.close(integer(0)); return {};
	case fn::fs_stamp_async: return file_stamp(path(0));
	case fn::current_directory: return path_text(std::filesystem::current_path());
	case fn::environment_has: return environment(text(0)).has_value();
	case fn::environment_get:
	{
		auto current = environment(text(0));
		if (!current)
			throw std::runtime_error("environment variable was not found");
		return std::move(*current);
	}
	case fn::platform: return platform();
	case fn::architecture: return architecture();
	case fn::wall_time:
		return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::system_clock::now().time_since_epoch()).count());
	case fn::monotonic_time:
		return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	case fn::time_zone_available: return time_zone_database_available();
	case fn::time_zone_offset: return time_zone_offset(std::get<std::int64_t>(arguments[0]), text(1));
	case fn::time_zone_resolve: return resolve_local_time(std::get<std::int64_t>(arguments[0]), text(1), integer(2));
	case fn::fs_watch_available: return directory_watches::available();
	case fn::fs_watch_open: return _watches.open(text(0));
	case fn::fs_watch_open_file: return _watches.open(text(0), directory_watches::scope::file);
	case fn::fs_watch_open_tree: return _watches.open(text(0), directory_watches::scope::tree);
	case fn::fs_watch_poll: return _watches.poll(integer(0));
	case fn::fs_watch_close: _watches.close(integer(0)); return {};
	case fn::thread_id: return thread_id();
	case fn::cpu_count: return static_cast<std::int32_t>(std::max(1u, std::thread::hardware_concurrency()));
	case fn::process_id: return current_process_id();
	case fn::run_process: return run_process(text(0), std::get<std::vector<std::string>>(arguments[1]));
	case fn::process_spawn: return _processes.spawn(text(0), std::get<std::vector<std::string>>(arguments[1]));
	case fn::process_close_input: _processes.close_input(integer(0)); return {};
	case fn::process_terminate: return _processes.terminate(integer(0));
	case fn::process_close: _processes.close(integer(0)); return {};
	case fn::capture_process: return capture_process(text(0), std::get<std::vector<std::string>>(arguments[1]),
		std::get<std::vector<std::byte>>(arguments[2]));
	case fn::tcp_listen: return _network.listen(text(0), integer(1));
	case fn::tcp_connect: return _network.connect(text(0), integer(1), integer(2));
	case fn::tcp_accept: return _network.accept(integer(0));
	case fn::tcp_port: return _network.local_port(integer(0));
	case fn::tcp_timeout: _network.timeout(integer(0), integer(1)); return {};
	case fn::tcp_send: _network.send(integer(0), std::move(std::get<std::vector<std::byte>>(arguments[1]))); return {};
	case fn::tcp_shutdown_write: _network.shutdown_write(integer(0)); return {};
	case fn::tcp_receive: return _network.receive(integer(0), integer(1));
	case fn::tcp_close: _network.close(integer(0)); return {};
	case fn::net_resolve: return _network.resolve(text(0));
	case fn::udp_bind: return _network.bind_udp(text(0), integer(1));
	case fn::udp_send:
		_network.send_udp(integer(0), text(1), integer(2), std::move(std::get<std::vector<std::byte>>(arguments[3])));
		return {};
	case fn::udp_receive: return _network.receive_udp(integer(0));
	case fn::text_find:
	{
		const auto result = text(0).find(text(1));
		return result == std::string::npos ? std::int32_t{-1} : static_cast<std::int32_t>(result);
	}
	case fn::text_starts_with: return text(0).starts_with(text(1));
	case fn::text_ends_with: return text(0).ends_with(text(1));
	case fn::text_split: return split_text(text(0), text(1));
	case fn::text_join: return join_text(std::get<std::vector<std::string>>(arguments[0]), text(1));
	case fn::text_trim_ascii:
	{
		constexpr std::string_view whitespace = " \t\n\r\f\v";
		const auto &input = text(0);
		const auto first = input.find_first_not_of(whitespace);
		return first == std::string::npos ? std::string{} : input.substr(first, input.find_last_not_of(whitespace) - first + 1);
	}
	case fn::http_available: return http_client::available();
	case fn::tls_server_available: return socket_network::tls_server_available();
	case fn::tls_listen: return _network.listen_tls(text(0), integer(1), text(2), text(3));
	case fn::tls_listen_protocols:
		return _network.listen_tls(text(0), integer(1), text(2), text(3), std::get<std::vector<std::string>>(arguments[4]));
	case fn::tls_server_protocol: return _network.tls_application_protocol(integer(0));
	case fn::http2_available: return http2_sessions::available();
	case fn::http2_open: return _http2.open();
	case fn::http2_close: _http2.close(integer(0)); return {};
	case fn::http2_active: return _http2.active(integer(0));
	case fn::http2_feed: _http2.feed(integer(0), std::get<std::vector<std::byte>>(arguments[1])); return {};
	case fn::http2_drain: return _http2.drain(integer(0));
	case fn::http2_take_request: return _http2.take_request(integer(0));
	case fn::http2_take_headers: return _http2.take_headers(integer(0), integer(1));
	case fn::http2_take_body: return _http2.take_body(integer(0), integer(1));
	case fn::http2_respond:
		_http2.respond(integer(0), integer(1), integer(2),
			std::get<std::vector<std::string>>(std::move(arguments[3])), std::get<std::vector<std::byte>>(std::move(arguments[4])));
		return {};
	case fn::http2_response_pending: return _http2.response_pending(integer(0), integer(1));
	case fn::ws_deflate: return websocket_deflate(std::get<std::vector<std::byte>>(arguments[0]));
	case fn::ws_inflate_open: return _websocket.open();
	case fn::ws_inflate_close: _websocket.close(integer(0)); return {};
	case fn::ws_inflate_feed:
		_websocket.feed(integer(0), std::get<std::vector<std::byte>>(std::move(arguments[1])), std::get<bool>(arguments[2]));
		return {};
	case fn::ws_inflate_pull: return _websocket.pull(integer(0));
	case fn::ws_inflate_pending: return _websocket.pending(integer(0));
	case fn::http3_available: return http3_servers::available();
	case fn::http3_listen: return _http3.listen(text(0), integer(1), text(2), text(3));
	case fn::http3_port: return _http3.local_port(integer(0));
	case fn::http3_server_close: _http3.close(integer(0)); return {};
	case fn::http3_poll: _http3.poll(integer(0)); return {};
	case fn::http3_accept: return _http3.accept(integer(0));
	case fn::http3_connected: return _http3.connected(integer(0), integer(1));
	case fn::http3_disconnect: _http3.disconnect(integer(0), integer(1)); return {};
	case fn::http3_take_request: return _http3.take_request(integer(0), integer(1));
	case fn::http3_take_headers: return _http3.take_headers(integer(0), integer(1), std::get<std::int64_t>(arguments[2]));
	case fn::http3_take_body: return _http3.take_body(integer(0), integer(1), std::get<std::int64_t>(arguments[2]));
	case fn::http3_respond:
		_http3.respond(integer(0), integer(1), std::get<std::int64_t>(arguments[2]), integer(3),
			std::get<std::vector<std::string>>(std::move(arguments[4])), std::get<std::vector<std::byte>>(std::move(arguments[5])));
		return {};
	case fn::http3_response_pending:
		return _http3.response_pending(integer(0), integer(1), std::get<std::int64_t>(arguments[2]));
	case fn::http3_cancel_response:
		_http3.cancel_response(integer(0), integer(1), std::get<std::int64_t>(arguments[2]));
		return {};
	case fn::tls_server_open: return _network.is_open(integer(0));
	case fn::random_bytes: return secure_random(integer(0));
	case fn::slice_bytes:
	{
		auto bytes = std::move(std::get<std::vector<std::byte>>(arguments[0]));
		const auto first = integer(1);
		const auto last = integer(2);
		if (first < 0 || last < first || static_cast<std::size_t>(last) > bytes.size())
			throw std::runtime_error("invalid byte slice bounds");
		if (first != 0)
			bytes.erase(bytes.begin(), bytes.begin() + first);
		bytes.resize(static_cast<std::size_t>(last - first));
		return bytes;
	}
	case fn::create_signal: case fn::notify_signal: case fn::cancel_task:
	case fn::tcp_accept_async: case fn::tcp_send_async: case fn::tcp_receive_async: case fn::udp_receive_async:
	case fn::udp_send_async: case fn::net_resolve_async: case fn::tcp_connect_async:
	case fn::tls_accept: case fn::tls_server_read: case fn::tls_server_write:
	case fn::process_write: case fn::process_stdout: case fn::process_stderr: case fn::process_wait:
	case fn::http_request: case fn::run_parallel: case fn::run_shared_vm: case fn::shared_vm_instructions:
	case fn::copy_bytes: case fn::mask_bytes: case fn::ffi_retain_synchronous:
	case fn::parallel_channel_create: case fn::parallel_channel_send: case fn::parallel_channel_receive:
	case fn::parallel_channel_close: case fn::parallel_atomic_create: case fn::parallel_atomic_load:
	case fn::parallel_atomic_store: case fn::parallel_atomic_compare_exchange: case fn::parallel_atomic_add:
	case fn::set_task_quantum: case fn::enter_task_critical: case fn::leave_task_critical: case fn::reload_module:
		break;
	}
	throw std::logic_error("unknown standard library function");
}

x::process_operation x::standard_library::start_process(standard_function function, std::span<standard_value> arguments)
{
	using fn = standard_function;
	const auto handle = std::get<std::int32_t>(arguments[0]);
	switch (function)
	{
	case fn::process_write:
		return _processes.start(process_action::write, handle, 0, std::get<std::vector<std::byte>>(std::move(arguments[1])));
	case fn::process_stdout:
		return _processes.start(process_action::output, handle, std::get<std::int32_t>(arguments[1]));
	case fn::process_stderr:
		return _processes.start(process_action::error, handle, std::get<std::int32_t>(arguments[1]));
	case fn::process_wait:
		return _processes.start(process_action::wait, handle);
	default:
		throw std::logic_error("unknown child process operation");
	}
}

x::socket_operation x::standard_library::start_socket(standard_function function, std::span<standard_value> arguments)
{
	using fn = standard_function;
	const auto integer = [&](std::size_t index) { return std::get<std::int32_t>(arguments[index]); };
	switch (function)
	{
	case fn::net_resolve_async:
		return _network.start_lookup(socket_action::resolve, std::get<std::string>(std::move(arguments[0])), 0, integer(1));
	case fn::tcp_connect_async:
		return _network.start_lookup(socket_action::connect, std::get<std::string>(std::move(arguments[0])), integer(1), integer(2));
	case fn::tcp_accept_async: return _network.start(socket_action::accept, integer(0));
	case fn::tls_accept: return _network.start_tls_accept(integer(0), integer(1));
	case fn::tls_server_read: return _network.start(socket_action::receive_tls, integer(0), integer(1));
	case fn::tls_server_write:
		return _network.start(socket_action::send_tls, integer(0), 0, std::move(std::get<std::vector<std::byte>>(arguments[1])));
	case fn::tcp_send_async:
		return _network.start(socket_action::send, integer(0), 0, std::move(std::get<std::vector<std::byte>>(arguments[1])));
	case fn::tcp_receive_async:
		return _network.start(socket_action::receive, integer(0), integer(1));
	case fn::udp_receive_async: return _network.start(socket_action::receive_datagram, integer(0));
	case fn::udp_send_async:
		return _network.start_udp_send(integer(0), std::get<std::string>(arguments[1]), integer(2),
			std::move(std::get<std::vector<std::byte>>(arguments[3])));
	default: throw std::logic_error("unknown asynchronous socket operation");
	}
}
