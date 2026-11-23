#include "standard_tcp.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace
{
	using namespace std::chrono;
#ifdef _WIN32
	using socket_id = SOCKET;
	using addr_length = int;
	constexpr socket_id invalid_socket = INVALID_SOCKET;
	int socket_error() { return WSAGetLastError(); }
	bool interrupted(int error) { return error == WSAEINTR; }
	bool waiting(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
	void close_socket(socket_id handle) { closesocket(handle); }
#else
	using socket_id = int;
	using addr_length = socklen_t;
	constexpr socket_id invalid_socket = -1;
	int socket_error() { return errno; }
	bool interrupted(int error) { return error == EINTR; }
	bool waiting(int error) { return error == EWOULDBLOCK || error == EAGAIN || error == EINPROGRESS; }
	void close_socket(socket_id handle) { ::close(handle); }
#endif

	[[noreturn]] void fail(const char *message, int error = socket_error())
	{
		throw std::system_error(error, std::system_category(), message);
	}

	class socket_handle
	{
	public:
		explicit socket_handle(socket_id handle) : _handle(handle) {}
		socket_handle(const socket_handle &) = delete;
		socket_handle &operator=(const socket_handle &) = delete;
		socket_handle(socket_handle &&other) noexcept : _handle(std::exchange(other._handle, invalid_socket)) {}
		~socket_handle() { if (_handle != invalid_socket) close_socket(_handle); }
		socket_id get() const { return _handle; }

	private:
		socket_id _handle;
	};

	void configure(socket_id socket)
	{
#ifdef _WIN32
		u_long nonblocking = 1;
		if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0)
			fail("cannot configure TCP socket");
#else
		const auto status = fcntl(socket, F_GETFL);
		if (status < 0 || fcntl(socket, F_SETFL, status | O_NONBLOCK) < 0 ||
			fcntl(socket, F_SETFD, FD_CLOEXEC) < 0)
			fail("cannot configure TCP socket");
#ifdef SO_NOSIGPIPE
		const int enabled = 1;
		if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0)
			fail("cannot configure TCP signal behavior");
#endif
#endif
	}

	socket_handle open_socket(int family)
	{
		socket_handle socket(::socket(family, SOCK_STREAM, IPPROTO_TCP));
		if (socket.get() == invalid_socket)
			fail("cannot create TCP socket");
		configure(socket.get());
		return socket;
	}

	struct endpoint
	{
		sockaddr_storage address{};
		addr_length length = 0;
		int family = 0;

		const sockaddr *data() const { return reinterpret_cast<const sockaddr *>(&address); }
	};

	endpoint parse_address(const std::string &text, std::int32_t port)
	{
		if (port < 0 || port > 65535 || text.find('\0') != std::string::npos)
			throw std::runtime_error("invalid TCP address or port");
		endpoint result;
		sockaddr_in address4{};
		sockaddr_in6 address6{};
#ifdef _WIN32
		const auto parse = InetPtonA;
#else
		const auto parse = inet_pton;
#endif
		if (parse(AF_INET, text.c_str(), &address4.sin_addr) == 1)
		{
			address4.sin_family = AF_INET;
			address4.sin_port = htons(static_cast<std::uint16_t>(port));
			std::memcpy(&result.address, &address4, sizeof(address4));
			result.length = sizeof(address4);
			result.family = AF_INET;
		}
		else if (parse(AF_INET6, text.c_str(), &address6.sin6_addr) == 1)
		{
			address6.sin6_family = AF_INET6;
			address6.sin6_port = htons(static_cast<std::uint16_t>(port));
			std::memcpy(&result.address, &address6, sizeof(address6));
			result.length = sizeof(address6);
			result.family = AF_INET6;
		}
		else
			throw std::runtime_error("TCP address must be numeric IPv4 or IPv6");
		return result;
	}

	milliseconds checked_timeout(std::int32_t timeout)
	{
		if (timeout < 1 || timeout > 60000)
			throw std::runtime_error("TCP timeout must be 1 to 60000 milliseconds");
		return milliseconds(timeout);
	}

	void wait_socket(socket_id socket, bool write, steady_clock::time_point deadline)
	{
		for (;;)
		{
			if (steady_clock::now() >= deadline)
				throw std::runtime_error("TCP operation timed out");
			const auto remaining = std::max(milliseconds{0}, ceil<milliseconds>(deadline - steady_clock::now()));
#ifdef _WIN32
			fd_set ready, failure;
			FD_ZERO(&ready);
			FD_ZERO(&failure);
			FD_SET(socket, &ready);
			FD_SET(socket, &failure);
			const timeval timeout{static_cast<long>(remaining.count() / 1000), static_cast<long>(remaining.count() % 1000 * 1000)};
			const auto count = select(0, write ? nullptr : &ready, write ? &ready : nullptr, &failure, &timeout);
#else
			pollfd descriptor{socket, static_cast<short>(write ? POLLOUT : POLLIN), 0};
			const auto count = poll(&descriptor, 1, static_cast<int>(remaining.count()));
#endif
			if (count > 0) return;
			if (count == 0 || steady_clock::now() >= deadline)
				throw std::runtime_error("TCP operation timed out");
			const auto error = socket_error();
			if (!interrupted(error))
				fail("cannot wait for TCP socket", error);
		}
	}

	struct connection
	{
		socket_handle socket;
		bool listener;
		milliseconds timeout;
	};
}

struct x::tcp_network::state
{
	std::map<std::int32_t, connection> sockets;
	std::int64_t next = 1;

	state()
	{
#ifdef _WIN32
		WSADATA data;
		if (const auto error = WSAStartup(MAKEWORD(2, 2), &data))
			fail("cannot initialize Windows sockets", error);
#endif
	}
	~state()
	{
		sockets.clear();
#ifdef _WIN32
		WSACleanup();
#endif
	}

	std::int32_t store(socket_handle socket, bool listener, milliseconds timeout)
	{
		if (sockets.size() >= 128 || next > std::numeric_limits<std::int32_t>::max())
			throw std::runtime_error("TCP socket limit exceeded");
		const auto handle = static_cast<std::int32_t>(next++);
		sockets.emplace(handle, connection{std::move(socket), listener, timeout});
		return handle;
	}
	connection &get(std::int32_t handle)
	{
		const auto socket = sockets.find(handle);
		if (socket == sockets.end())
			throw std::runtime_error("TCP socket is closed or invalid");
		return socket->second;
	}
};

x::tcp_network::tcp_network() = default;
x::tcp_network::~tcp_network() = default;

x::tcp_network::state &x::tcp_network::network()
{
	if (!_state)
		_state = std::make_unique<state>();
	return *_state;
}

std::int32_t x::tcp_network::listen(const std::string &address, std::int32_t port)
{
	auto &context = network();
	const auto endpoint = parse_address(address, port);
	auto socket = open_socket(endpoint.family);
	if (bind(socket.get(), endpoint.data(), endpoint.length) != 0)
		fail("cannot bind TCP listener");
	if (::listen(socket.get(), 32) != 0)
		fail("cannot listen on TCP socket");
	return context.store(std::move(socket), true, milliseconds{5000});
}

std::int32_t x::tcp_network::connect(const std::string &address, std::int32_t port, std::int32_t timeout_value)
{
	auto &context = network();
	if (port == 0)
		throw std::runtime_error("cannot connect to TCP port zero");
	const auto timeout = checked_timeout(timeout_value);
	const auto endpoint = parse_address(address, port);
	auto socket = open_socket(endpoint.family);
	if (::connect(socket.get(), endpoint.data(), endpoint.length) != 0)
	{
		const auto error = socket_error();
		if (!waiting(error) && !interrupted(error))
			fail("cannot connect TCP socket", error);
		wait_socket(socket.get(), true, steady_clock::now() + timeout);
		int status = 0;
		addr_length size = sizeof(status);
		if (getsockopt(socket.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&status), &size) != 0)
			fail("cannot inspect TCP connection");
		if (status != 0)
			fail("cannot connect TCP socket", status);
	}
	return context.store(std::move(socket), false, timeout);
}

std::int32_t x::tcp_network::accept(std::int32_t handle)
{
	auto &context = network();
	auto &listener = context.get(handle);
	if (!listener.listener)
		throw std::runtime_error("TCP socket is not a listener");
	const auto deadline = steady_clock::now() + listener.timeout;
	for (;;)
	{
		wait_socket(listener.socket.get(), false, deadline);
		socket_handle accepted(::accept(listener.socket.get(), nullptr, nullptr));
		if (accepted.get() != invalid_socket)
		{
			configure(accepted.get());
			return context.store(std::move(accepted), false, listener.timeout);
		}
		const auto error = socket_error();
		if (!waiting(error) && !interrupted(error))
			fail("cannot accept TCP connection", error);
	}
}

std::int32_t x::tcp_network::local_port(std::int32_t handle)
{
	const auto &connection = network().get(handle);
	sockaddr_storage address{};
	addr_length size = sizeof(address);
	if (getsockname(connection.socket.get(), reinterpret_cast<sockaddr *>(&address), &size) != 0)
		fail("cannot read TCP local port");
	return ntohs(address.ss_family == AF_INET
		? reinterpret_cast<const sockaddr_in &>(address).sin_port
		: reinterpret_cast<const sockaddr_in6 &>(address).sin6_port);
}

void x::tcp_network::timeout(std::int32_t handle, std::int32_t milliseconds)
{
	network().get(handle).timeout = checked_timeout(milliseconds);
}

void x::tcp_network::send(std::int32_t handle, std::span<const std::byte> data)
{
	const auto &connection = network().get(handle);
	if (connection.listener)
		throw std::runtime_error("data transfer requires a connected TCP socket");
	const auto deadline = steady_clock::now() + connection.timeout;
#ifdef MSG_NOSIGNAL
	constexpr int flags = MSG_NOSIGNAL;
#else
	constexpr int flags = 0;
#endif
	while (!data.empty())
	{
		wait_socket(connection.socket.get(), true, deadline);
		const auto sent = ::send(connection.socket.get(), reinterpret_cast<const char *>(data.data()),
			static_cast<int>(data.size()), flags);
		if (sent > 0)
			data = data.subspan(static_cast<std::size_t>(sent));
		else if (sent == 0)
			throw std::runtime_error("TCP socket stopped accepting data");
		else
		{
			const auto error = socket_error();
			if (!waiting(error) && !interrupted(error))
				fail("cannot send TCP data", error);
		}
	}
}

std::vector<std::byte> x::tcp_network::receive(std::int32_t handle, std::int32_t count)
{
	if (count < 1 || count > 1024 * 1024)
		throw std::runtime_error("TCP receive size must be 1 to 1048576 bytes");
	const auto &connection = network().get(handle);
	if (connection.listener)
		throw std::runtime_error("data transfer requires a connected TCP socket");
	const auto deadline = steady_clock::now() + connection.timeout;
	std::vector<std::byte> bytes(static_cast<std::size_t>(count));
	for (;;)
	{
		wait_socket(connection.socket.get(), false, deadline);
		const auto received = recv(connection.socket.get(), reinterpret_cast<char *>(bytes.data()), count, 0);
		if (received >= 0)
		{
			bytes.resize(static_cast<std::size_t>(received));
			return bytes;
		}
		const auto error = socket_error();
		if (!waiting(error) && !interrupted(error))
			fail("cannot receive TCP data", error);
	}
}

void x::tcp_network::close(std::int32_t handle)
{
	if (_state)
		_state->sockets.erase(handle);
}
