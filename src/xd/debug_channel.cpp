#include "debug_channel.h"

#include <array>
#include <iostream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <unistd.h>
#endif

namespace
{
	std::optional<std::size_t> read_input(std::array<char, 4096> &buffer, bool wait)
	{
#ifdef _WIN32
		const auto input = GetStdHandle(STD_INPUT_HANDLE);
		if (input == nullptr || input == INVALID_HANDLE_VALUE)
			return 0;
		if (!wait && GetFileType(input) == FILE_TYPE_PIPE)
		{
			DWORD available;
			if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr))
			{
				if (GetLastError() == ERROR_BROKEN_PIPE)
					return 0;
				throw std::runtime_error("cannot poll the debugger command pipe");
			}
			if (available == 0)
				return {};
		}
		DWORD size;
		if (ReadFile(input, buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr))
			return size;
		if (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_HANDLE_EOF)
			return 0;
		throw std::runtime_error("cannot read the debugger command pipe");
#else
		if (!wait)
		{
			pollfd input{STDIN_FILENO, POLLIN, 0};
			int ready;
			do { ready = poll(&input, 1, 0); } while (ready < 0 && errno == EINTR);
			if (ready == 0)
				return {};
			if (ready < 0)
				throw std::runtime_error("cannot poll the debugger command pipe");
		}
		ssize_t size;
		do { size = ::read(STDIN_FILENO, buffer.data(), buffer.size()); } while (size < 0 && errno == EINTR);
		if (size < 0)
			throw std::runtime_error("cannot read the debugger command pipe");
		return static_cast<std::size_t>(size);
#endif
	}
}

std::optional<std::string> debug_channel::read(bool wait)
{
	while (!_closed)
	{
		if (const auto end = _input.find('\n'); end != std::string::npos)
		{
			auto message = _input.substr(0, end);
			_input.erase(0, end + 1);
			return message;
		}
		std::array<char, 4096> buffer;
		const auto size = read_input(buffer, wait);
		if (!size)
			return {};
		if (*size == 0)
		{
			_closed = true;
			break;
		}
		_input.append(buffer.data(), *size);
		if (_input.size() > 1024 * 1024)
			throw std::runtime_error("debugger command exceeds the size limit");
	}
	return {};
}

void debug_channel::send(std::string_view message) const
{
	std::cerr << "@xd " << message << '\n' << std::flush;
	if (!std::cerr)
		throw std::runtime_error("cannot write the debugger event");
}
