#include "standard_process.h"

#include <array>
#include <bit>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "common/module_file.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace
{
	std::filesystem::path executable_path(const std::string &file, std::span<const std::string> arguments)
	{
		if (file.empty() || file.find('\0') != std::string::npos)
			throw std::runtime_error("invalid process executable path");
		for (const auto &item : arguments)
			if (item.find('\0') != std::string::npos)
				throw std::runtime_error("process arguments cannot contain NUL bytes");
		return std::filesystem::absolute(x::utf8_path(file));
	}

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

	std::wstring process_command(const std::filesystem::path &path, std::span<const std::string> arguments)
	{
		std::wstring command;
		append_argument(command, path.native());
		for (const auto &item : arguments)
			append_argument(command, x::utf8_path(item).native());
		if (command.size() >= 32767)
			throw std::runtime_error("process command line exceeds Windows limit");
		return command;
	}
#else
	struct process_arguments
	{
		std::vector<std::string> storage;
		std::vector<char *> pointers;

		process_arguments(const std::filesystem::path &path, std::span<const std::string> arguments)
		{
			storage.reserve(arguments.size() + 1);
			storage.push_back(path.native());
			storage.insert(storage.end(), arguments.begin(), arguments.end());
			pointers.reserve(storage.size() + 1);
			for (auto &item : storage)
				pointers.push_back(item.data());
			pointers.push_back(nullptr);
		}
	};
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
	const auto path = executable_path(file, arguments);
#ifdef _WIN32
	auto command = process_command(path, arguments);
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
	process_arguments argv(path, arguments);
	pid_t child;
	if (const auto error = posix_spawn(&child, path.c_str(), nullptr, nullptr, argv.pointers.data(), environ))
		throw std::system_error(error, std::generic_category(), "cannot start process");
	int status;
	while (waitpid(child, &status, 0) == -1)
		if (errno != EINTR)
			throw std::system_error(errno, std::generic_category(), "cannot wait for process");
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
}

namespace
{
#ifdef _WIN32
	struct close_pipe
	{
		void operator()(void *handle) const { CloseHandle(handle); }
	};
	using pipe_end = std::unique_ptr<void, close_pipe>;
	using process_handle = pipe_end;

	[[noreturn]] void pipe_error(const char *message, DWORD error = GetLastError())
	{
		throw std::system_error(static_cast<int>(error), std::system_category(), message);
	}

	std::pair<pipe_end, pipe_end> make_pipe(bool parent_reads)
	{
		SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
		HANDLE reader = nullptr, writer = nullptr;
		if (!CreatePipe(&reader, &writer, &attributes, 0))
			pipe_error("cannot create process pipe");
		std::pair<pipe_end, pipe_end> ends{pipe_end(reader), pipe_end(writer)};
		if (!SetHandleInformation(parent_reads ? reader : writer, HANDLE_FLAG_INHERIT, 0))
			pipe_error("cannot isolate parent pipe");
		return ends;
	}

	std::pair<pipe_end, pipe_end> make_async_pipe(bool parent_reads)
	{
		std::array<unsigned char, 16> entropy;
		if (BCryptGenRandom(nullptr, entropy.data(), static_cast<ULONG>(entropy.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
			throw std::runtime_error("cannot generate process pipe name");
		constexpr std::wstring_view hex = L"0123456789abcdef";
		std::wstring name = L"\\\\.\\pipe\\xlang-";
		for (const auto byte : entropy)
		{
			name += hex[byte >> 4];
			name += hex[byte & 15];
		}
		const auto parent = CreateNamedPipeW(name.c_str(), (parent_reads ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND) |
			FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
			1, 65536, 65536, 0, nullptr);
		if (parent == INVALID_HANDLE_VALUE) pipe_error("cannot create asynchronous process pipe");
		pipe_end parent_end(parent);
		SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
		const auto child = CreateFileW(name.c_str(), parent_reads ? GENERIC_WRITE : GENERIC_READ, 0, &inherit,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (child == INVALID_HANDLE_VALUE) pipe_error("cannot connect asynchronous process pipe");
		pipe_end child_end(child);
		if (parent_reads) return {std::move(parent_end), std::move(child_end)};
		return {std::move(child_end), std::move(parent_end)};
	}

	process_handle start_piped_process(const std::filesystem::path &path, std::span<const std::string> arguments,
		const std::array<pipe_end *, 3> &children, const std::array<pipe_end *, 3> &)
	{
		std::array<HANDLE, 3> handles{children[0]->get(), children[1]->get(), children[2]->get()};
		SIZE_T bytes = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
		std::vector<std::byte> storage(bytes);
		const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
		if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes))
			pipe_error("cannot initialize process pipe inheritance");
		const std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>,
			decltype(&DeleteProcThreadAttributeList)> guard(attributes, DeleteProcThreadAttributeList);
		if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(),
			sizeof(handles), nullptr, nullptr))
			pipe_error("cannot set process pipe inheritance");

		STARTUPINFOEXW startup{};
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = handles[0];
		startup.StartupInfo.hStdOutput = handles[1];
		startup.StartupInfo.hStdError = handles[2];
		startup.lpAttributeList = attributes;
		PROCESS_INFORMATION child{};
		auto command = process_command(path, arguments);
		if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT,
			nullptr, nullptr, &startup.StartupInfo, &child))
			pipe_error("cannot start process");
		CloseHandle(child.hThread);
		return process_handle(child.hProcess);
	}

	void terminate_process(const process_handle &child) { TerminateProcess(child.get(), 1); }

	std::int32_t wait_for_process(const process_handle &child)
	{
		DWORD status = 0;
		if (WaitForSingleObject(child.get(), INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(child.get(), &status))
			pipe_error("cannot wait for process");
		return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(status));
	}

	std::optional<std::int32_t> try_wait_for_process(const process_handle &child)
	{
		const auto ready = WaitForSingleObject(child.get(), 0);
		if (ready == WAIT_TIMEOUT) return std::nullopt;
		if (ready != WAIT_OBJECT_0) pipe_error("cannot wait for process");
		return wait_for_process(child);
	}

	std::size_t read_pipe(const pipe_end &pipe, std::span<std::byte> buffer)
	{
		DWORD read = 0;
		if (ReadFile(pipe.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
			return read;
		const auto error = GetLastError();
		if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF)
			return 0;
		pipe_error("cannot read process pipe", error);
	}

	void write_pipe(const pipe_end &pipe, std::span<const std::byte> input)
	{
		while (!input.empty())
		{
			DWORD written = 0;
			if (!WriteFile(pipe.get(), input.data(), static_cast<DWORD>(input.size()), &written, nullptr))
			{
				const auto error = GetLastError();
				if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA)
					return;
				pipe_error("cannot write process input", error);
			}
			if (written == 0)
				throw std::runtime_error("process input pipe made no progress");
			input = input.subspan(written);
		}
	}
#else
	class pipe_end
	{
	public:
		explicit pipe_end(int descriptor) : _descriptor(descriptor) {}
		~pipe_end() { reset(); }
		pipe_end(pipe_end &&other) noexcept : _descriptor(std::exchange(other._descriptor, -1)) {}
		int get() const { return _descriptor; }
		void reset()
		{
			if (_descriptor >= 0)
				close(std::exchange(_descriptor, -1));
		}

	private:
		int _descriptor;
	};
	using process_handle = pid_t;

	[[noreturn]] void pipe_error(const char *message, int error = errno)
	{
		throw std::system_error(error, std::generic_category(), message);
	}

	std::pair<pipe_end, pipe_end> make_pipe(bool)
	{
		int descriptors[2];
#ifdef __linux__
		if (pipe2(descriptors, O_CLOEXEC) != 0)
#else
		if (pipe(descriptors) != 0)
#endif
			pipe_error("cannot create process pipe");
		pipe_end reader(descriptors[0]), writer(descriptors[1]);
		const auto inherit_only_as_standard = [](pipe_end &end) -> pipe_end {
			if (end.get() < 3)
			{
				const auto duplicate = fcntl(end.get(), F_DUPFD_CLOEXEC, 3);
				if (duplicate < 0)
					pipe_error("cannot reserve a process pipe");
				return pipe_end(duplicate);
			}
#ifndef __linux__
			if (fcntl(end.get(), F_SETFD, FD_CLOEXEC) != 0)
				pipe_error("cannot isolate process pipe");
#endif
			return std::move(end);
		};
		return {inherit_only_as_standard(reader), inherit_only_as_standard(writer)};
	}

	std::pair<pipe_end, pipe_end> make_async_pipe(bool parent_reads)
	{
		auto ends = make_pipe(parent_reads);
		const auto descriptor = (parent_reads ? ends.first : ends.second).get();
		const auto flags = fcntl(descriptor, F_GETFL);
		if (flags < 0 || fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) < 0)
			pipe_error("cannot configure asynchronous process pipe");
		return ends;
	}

	process_handle start_piped_process(const std::filesystem::path &path, std::span<const std::string> arguments,
		const std::array<pipe_end *, 3> &children, const std::array<pipe_end *, 3> &parents)
	{
		posix_spawn_file_actions_t actions;
		if (const auto error = posix_spawn_file_actions_init(&actions))
			pipe_error("cannot initialize process pipes", error);
		const std::unique_ptr<posix_spawn_file_actions_t, decltype(&posix_spawn_file_actions_destroy)>
			guard(&actions, posix_spawn_file_actions_destroy);
		for (int index = 0; index < 3; ++index)
		{
			if (const auto error = posix_spawn_file_actions_adddup2(&actions, children[index]->get(), index))
				pipe_error("cannot assign standard process pipe", error);
			for (const auto descriptor : {children[index]->get(), parents[index]->get()})
				if (const auto error = posix_spawn_file_actions_addclose(&actions, descriptor))
					pipe_error("cannot close inherited pipe end", error);
		}
		process_arguments argv(path, arguments);
		pid_t child;
		if (const auto error = posix_spawn(&child, path.c_str(), &actions, nullptr, argv.pointers.data(), environ))
			pipe_error("cannot start process", error);
		return child;
	}

	void terminate_process(process_handle child) { kill(child, SIGKILL); }

	std::int32_t wait_for_process(process_handle child)
	{
		int status;
		while (waitpid(child, &status, 0) == -1)
			if (errno != EINTR)
				pipe_error("cannot wait for process");
		return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	}

	std::optional<std::int32_t> try_wait_for_process(process_handle child)
	{
		int status;
		pid_t result;
		do { result = waitpid(child, &status, WNOHANG); } while (result < 0 && errno == EINTR);
		if (result < 0) pipe_error("cannot wait for process");
		if (result == 0) return std::nullopt;
		return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	}

	std::size_t read_pipe(const pipe_end &pipe, std::span<std::byte> buffer)
	{
		ssize_t result;
		do { result = read(pipe.get(), buffer.data(), buffer.size()); } while (result == -1 && errno == EINTR);
		if (result < 0)
			pipe_error("cannot read process pipe");
		return static_cast<std::size_t>(result);
	}

	struct block_pipe_signal
	{
		sigset_t blocked, previous;
		bool pending_before = false;

		block_pipe_signal()
		{
			sigemptyset(&blocked);
			sigaddset(&blocked, SIGPIPE);
			if (const auto error = pthread_sigmask(SIG_BLOCK, &blocked, &previous))
				pipe_error("cannot block broken process pipe signal", error);
			sigset_t pending;
			pending_before = sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1;
		}
		~block_pipe_signal()
		{
			sigset_t pending;
			if (!pending_before && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1)
			{
				int signal;
				sigwait(&blocked, &signal);
			}
			pthread_sigmask(SIG_SETMASK, &previous, nullptr);
		}
	};

	void write_pipe(const pipe_end &pipe, std::span<const std::byte> input)
	{
		const block_pipe_signal guard;
		while (!input.empty())
		{
			const auto written = write(pipe.get(), input.data(), input.size());
			if (written < 0)
			{
				if (errno == EINTR)
					continue;
				if (errno == EPIPE)
					return;
				pipe_error("cannot write process input");
			}
			if (written == 0)
				throw std::runtime_error("process input pipe made no progress");
			input = input.subspan(static_cast<std::size_t>(written));
		}
	}
#endif
}

x::process_capture x::capture_process(const std::string &file, std::span<const std::string> arguments,
	std::span<const std::byte> input)
{
	const auto path = executable_path(file, arguments);
	auto [stdin_child, stdin_parent] = make_pipe(false);
	auto [stdout_parent, stdout_child] = make_pipe(true);
	auto [stderr_parent, stderr_child] = make_pipe(true);
	const auto child = start_piped_process(path, arguments, {&stdin_child, &stdout_child, &stderr_child},
		{&stdin_parent, &stdout_parent, &stderr_parent});
	stdin_child.reset();
	stdout_child.reset();
	stderr_child.reset();

	process_capture result{};
	std::exception_ptr stdout_failure, stderr_failure, stdin_failure;
	const auto drain = [&](const pipe_end &pipe, std::vector<std::byte> &destination, std::exception_ptr &failure) {
		try
		{
			std::array<std::byte, 8192> buffer;
			while (const auto count = read_pipe(pipe, buffer))
			{
				if (count > 1024 * 1024 - destination.size())
					throw std::runtime_error("captured process stream exceeds byte array size limit");
				destination.insert(destination.end(), buffer.begin(), buffer.begin() + count);
			}
		}
		catch (...)
		{
			failure = std::current_exception();
			terminate_process(child);
		}
	};
	std::jthread stdout_reader, stderr_reader;
	try
	{
		stdout_reader = std::jthread([&] { drain(stdout_parent, result.output, stdout_failure); });
		stderr_reader = std::jthread([&] { drain(stderr_parent, result.error, stderr_failure); });
		write_pipe(stdin_parent, input);
	}
	catch (...)
	{
		stdin_failure = std::current_exception();
		terminate_process(child);
	}
	stdin_parent.reset();
	if (stdout_reader.joinable())
		stdout_reader.join();
	if (stderr_reader.joinable())
		stderr_reader.join();
	result.status = wait_for_process(child);
	for (const auto &failure : {stdin_failure, stdout_failure, stderr_failure})
		if (failure)
			std::rethrow_exception(failure);
	return result;
}

namespace
{
	constexpr std::size_t max_pipe_transfer = 1024 * 1024;

	struct child_entry
	{
		// The pipe array follows the order of the first three process_action values.
		std::array<pipe_end, 3> pipes;
		std::array<std::weak_ptr<x::process_request>, 3> active;
		process_handle process{};
		std::optional<std::int32_t> status;
		bool started = false;
		bool closed = false;
		bool input_closed = false;

		child_entry(pipe_end input, pipe_end output, pipe_end error)
			: pipes{std::move(input), std::move(output), std::move(error)} {}

		~child_entry()
		{
			if (!started || status) return;
			try { shutdown(); } catch (const std::exception &) {}
		}

		std::optional<std::int32_t> check_exit()
		{
			if (!status) status = try_wait_for_process(process);
			return status;
		}

		void shutdown()
		{
			if (check_exit()) return;
			terminate_process(process);
			status = wait_for_process(process);
		}
	};
}

struct x::process_request
{
	std::shared_ptr<child_entry> child;
	process_action action;
	std::vector<std::byte> bytes;
	std::size_t offset = 0;

	process_request(std::shared_ptr<child_entry> entry, process_action action, std::vector<std::byte> data)
		: child(std::move(entry)), action(action), bytes(std::move(data)) {}

#ifdef _WIN32
	HANDLE pipe() const { return child->pipes[static_cast<std::size_t>(action)].get(); }
	~process_request()
	{
		if (!pending) return;
		CancelIoEx(pipe(), &operation);
		DWORD ignored;
		GetOverlappedResult(pipe(), &operation, &ignored, TRUE);
	}

	pipe_end event;
	OVERLAPPED operation{};
	bool pending = false;
#else
	int pipe() const { return child->pipes[static_cast<std::size_t>(action)].get(); }
#endif

	std::optional<std::size_t> transfer();
};

std::optional<std::size_t> x::process_request::transfer()
{
	const bool write = action == process_action::write;
	const auto buffer = std::span(bytes).subspan(offset);
#ifdef _WIN32
	DWORD count = 0;
	if (pending)
	{
		if (GetOverlappedResult(pipe(), &operation, &count, FALSE))
		{
			pending = false;
			return count;
		}
		if (GetLastError() == ERROR_IO_INCOMPLETE) return std::nullopt;
		pending = false;
	}
	else
	{
		if (!event)
		{
			event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
			if (!event) pipe_error("cannot create process pipe event");
		}
		ResetEvent(event.get());
		operation = {};
		operation.hEvent = event.get();
		const auto length = static_cast<DWORD>(buffer.size());
		const auto ready = write ? WriteFile(pipe(), buffer.data(), length, &count, &operation) :
			ReadFile(pipe(), buffer.data(), length, &count, &operation);
		if (ready) return count;
		if (GetLastError() == ERROR_IO_PENDING)
		{
			pending = true;
			return std::nullopt;
		}
	}
	const auto error = GetLastError();
	if (!write && (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF || error == ERROR_NO_DATA)) return 0;
	pipe_error(write ? "cannot write process input" : "cannot read process pipe", error);
#else
	ssize_t count;
	if (write)
	{
		const block_pipe_signal guard;
		do { count = ::write(pipe(), buffer.data(), buffer.size()); } while (count < 0 && errno == EINTR);
		if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK) pipe_error("cannot write process input");
	}
	else
	{
		do { count = ::read(pipe(), buffer.data(), buffer.size()); } while (count < 0 && errno == EINTR);
		if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK) pipe_error("cannot read process pipe");
	}
	if (count < 0) return std::nullopt;
	return static_cast<std::size_t>(count);
#endif
}

struct x::child_processes::state
{
	std::map<std::int32_t, std::shared_ptr<child_entry>> children;
	std::int64_t next = 1;

	std::shared_ptr<child_entry> get(std::int32_t handle) const
	{
		const auto found = children.find(handle);
		if (found == children.end()) throw std::runtime_error("child process is closed or invalid");
		return found->second;
	}
};

x::child_processes::child_processes() = default;
x::child_processes::~child_processes() = default;

std::int32_t x::child_processes::spawn(const std::string &file, std::span<const std::string> arguments)
{
	const auto path = executable_path(file, arguments);
	if (!_state) _state = std::make_unique<state>();
	if (_state->children.size() >= 16 || _state->next > std::numeric_limits<std::int32_t>::max())
		throw std::runtime_error("child process limit exceeded");
	auto [stdin_child, stdin_parent] = make_async_pipe(false);
	auto [stdout_parent, stdout_child] = make_async_pipe(true);
	auto [stderr_parent, stderr_child] = make_async_pipe(true);
	auto child = std::make_shared<child_entry>(std::move(stdin_parent), std::move(stdout_parent), std::move(stderr_parent));
	child->process = start_piped_process(path, arguments, {&stdin_child, &stdout_child, &stderr_child},
		{&child->pipes[0], &child->pipes[1], &child->pipes[2]});
	child->started = true;
	const auto handle = static_cast<std::int32_t>(_state->next);
	_state->children.emplace(handle, std::move(child));
	++_state->next;
	return handle;
}

x::process_operation x::child_processes::start(process_action action, std::int32_t handle, std::int32_t count,
	std::vector<std::byte> data)
{
	if (!_state) throw std::runtime_error("child process is closed or invalid");
	const auto child = _state->get(handle);
	if (action == process_action::wait) return std::make_shared<process_request>(child, action, std::move(data));
	auto &active = child->active[static_cast<std::size_t>(action)];
	if (!active.expired()) throw std::runtime_error("another operation is pending on the process pipe");
	if (action == process_action::write)
	{
		if (child->input_closed) throw std::runtime_error("process input pipe is closed");
		if (data.size() > max_pipe_transfer) throw std::runtime_error("process pipe write exceeds byte array size limit");
	}
	else
	{
		if (count < 1 || static_cast<std::size_t>(count) > max_pipe_transfer)
			throw std::runtime_error("process pipe read size must be 1 to 1048576 bytes");
		data.resize(static_cast<std::size_t>(count));
	}
	auto request = std::make_shared<process_request>(child, action, std::move(data));
	active = request;
	return request;
}

std::optional<x::process_result> x::child_processes::poll(process_request &request)
{
	if (request.child->closed) throw std::runtime_error("child process is closed or invalid");
	if (request.action == process_action::wait)
	{
		if (auto status = request.child->check_exit()) return *status;
		return std::nullopt;
	}
	const bool writing = request.action == process_action::write;
	if (writing && request.offset == request.bytes.size()) return std::monostate{};
	const auto length = request.transfer();
	if (!length) return std::nullopt;
	if (!writing)
	{
		request.bytes.resize(*length);
		return std::move(request.bytes);
	}
	if (*length == 0) throw std::runtime_error("process input pipe made no progress");
	request.offset += *length;
	if (request.offset == request.bytes.size()) return std::monostate{};
	return std::nullopt;
}

void x::child_processes::close_input(std::int32_t handle)
{
	if (!_state) throw std::runtime_error("child process is closed or invalid");
	const auto child = _state->get(handle);
	if (!child->active[0].expired()) throw std::runtime_error("process input write is pending");
	child->pipes[0].reset();
	child->input_closed = true;
}

bool x::child_processes::terminate(std::int32_t handle)
{
	if (!_state) throw std::runtime_error("child process is closed or invalid");
	const auto child = _state->get(handle);
	if (child->check_exit()) return false;
	terminate_process(child->process);
	return true;
}

void x::child_processes::close(std::int32_t handle)
{
	if (!_state) return;
	const auto entry = _state->children.extract(handle);
	if (entry.empty()) return;
	const auto &child = entry.mapped();
	child->closed = true;
	child->shutdown();
}
