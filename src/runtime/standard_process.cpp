#include "standard_process.h"

#include <bit>
#include <stdexcept>
#include <system_error>
#include <vector>

#include "common/module_file.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace
{
#ifdef _WIN32
	void append_argument(std::wstring &command, std::wstring_view argument)
	{
		if (!command.empty())
			command += L' ';
		command += L'"';
		std::size_t backslashes = 0;
		for (wchar_t unit : argument)
		{
			if (unit == L'\\')
			{
				++backslashes;
				continue;
			}
			command.append(unit == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
			command += unit;
			backslashes = 0;
		}
		command.append(backslashes * 2, L'\\');
		command += L'"';
	}
#endif
}

std::int64_t x::current_process_id()
{
#ifdef _WIN32
	return GetCurrentProcessId();
#else
	return getpid();
#endif
}

std::int32_t x::run_process(const std::string &file, std::span<const std::string> arguments)
{
	if (file.empty() || file.find('\0') != std::string::npos)
		throw std::runtime_error("invalid process executable path");
	for (const auto &item : arguments)
		if (item.find('\0') != std::string::npos)
			throw std::runtime_error("process arguments cannot contain NUL bytes");
	const auto path = std::filesystem::absolute(utf8_path(file));
#ifdef _WIN32
	std::wstring command;
	append_argument(command, path.native());
	for (const auto &item : arguments)
		append_argument(command, utf8_path(item).native());
	if (command.size() >= 32767)
		throw std::runtime_error("process command line exceeds Windows limit");
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process{};
	if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
		throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "cannot start process");
	CloseHandle(process.hThread);
	DWORD status = 0;
	const bool success = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
		GetExitCodeProcess(process.hProcess, &status);
	const auto error = success ? 0 : GetLastError();
	CloseHandle(process.hProcess);
	if (!success)
		throw std::system_error(static_cast<int>(error), std::system_category(), "cannot wait for process");
	return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(status));
#else
	std::vector<std::string> owned;
	owned.reserve(arguments.size() + 1);
	owned.push_back(path.native());
	owned.insert(owned.end(), arguments.begin(), arguments.end());
	std::vector<char *> argv;
	argv.reserve(owned.size() + 1);
	for (auto &item : owned)
		argv.push_back(item.data());
	argv.push_back(nullptr);
	pid_t child;
	if (const auto error = posix_spawn(&child, path.c_str(), nullptr, nullptr, argv.data(), environ))
		throw std::system_error(error, std::generic_category(), "cannot start process");
	int status;
	while (waitpid(child, &status, 0) == -1)
		if (errno != EINTR)
			throw std::system_error(errno, std::generic_category(), "cannot wait for process");
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
}
