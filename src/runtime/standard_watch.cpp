#include "standard_watch.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <map>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "common/module_file.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <sys/inotify.h>
#include <unistd.h>
#endif

namespace
{
	void append_event(std::vector<std::string> &events, const char *kind, const std::filesystem::path &path)
	{
		const auto name = path.u8string();
		events.emplace_back(kind);
		events.emplace_back(reinterpret_cast<const char *>(name.data()), name.size());
	}

#ifdef _WIN32
	struct close_watch_handle { void operator()(void *handle) const { CloseHandle(handle); } };
	using watch_handle = std::unique_ptr<void, close_watch_handle>;

	[[noreturn]] void watch_error(const char *message, DWORD error = GetLastError())
	{
		throw std::system_error(static_cast<int>(error), std::system_category(), message);
	}

	class watcher
	{
	public:
		watcher(const std::filesystem::path &path, std::filesystem::path file)
			: _file(std::move(file))
		{
			const auto directory = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
			if (directory == INVALID_HANDLE_VALUE) watch_error("cannot open directory watcher");
			_directory.reset(directory);
			if (!_file.empty())
			{
				FILE_CASE_SENSITIVE_INFO sensitivity{};
				_case_sensitive = GetFileInformationByHandleEx(directory, FileCaseSensitiveInfo, &sensitivity, sizeof(sensitivity)) &&
					(sensitivity.Flags & FILE_CS_FLAG_CASE_SENSITIVE_DIR) != 0;
			}
			_event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
			if (!_event) watch_error("cannot create directory watch event");
			start();
		}

		~watcher()
		{
			if (!_pending) return;
			CancelIoEx(_directory.get(), &_operation);
			DWORD ignored;
			GetOverlappedResult(_directory.get(), &_operation, &ignored, TRUE);
		}

		std::vector<std::string> poll()
		{
			DWORD bytes = 0;
			if (!GetOverlappedResult(_directory.get(), &_operation, &bytes, FALSE))
			{
				const auto error = GetLastError();
				if (error == ERROR_IO_INCOMPLETE) return {};
				_pending = false;
				if (error != ERROR_NOTIFY_ENUM_DIR) watch_error("cannot read directory changes", error);
			}
			_pending = false;
			if (bytes == 0)
			{
				start();
				throw std::runtime_error("directory watch event queue overflowed");
			}
			std::vector<std::string> events;
			for (std::size_t offset = 0; offset < bytes;)
			{
				constexpr auto prefix = offsetof(FILE_NOTIFY_INFORMATION, FileName);
				const auto remaining = bytes - offset;
				if (remaining < prefix) throw std::runtime_error("invalid directory change record");
				const auto &record = *reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(_buffer.data() + offset);
				if (record.FileNameLength > remaining - prefix || record.FileNameLength % sizeof(wchar_t) != 0)
					throw std::runtime_error("invalid directory change name");
				const char *kind = nullptr;
				switch (record.Action)
				{
				case FILE_ACTION_ADDED: case FILE_ACTION_RENAMED_NEW_NAME: kind = "create"; break;
				case FILE_ACTION_REMOVED: case FILE_ACTION_RENAMED_OLD_NAME: kind = "delete"; break;
				case FILE_ACTION_MODIFIED: kind = "modify"; break;
				}
				const std::wstring_view name(record.FileName, record.FileNameLength / sizeof(wchar_t));
				if (kind && matches(name)) append_event(events, kind, name);
				if (record.NextEntryOffset == 0) break;
				if (record.NextEntryOffset < prefix + record.FileNameLength || record.NextEntryOffset >= remaining ||
					record.NextEntryOffset % alignof(DWORD) != 0)
					throw std::runtime_error("invalid directory change record offset");
				offset += record.NextEntryOffset;
			}
			start();
			return events;
		}

	private:
		bool matches(std::wstring_view name) const
		{
			const auto &wanted = _file.native();
			if (wanted.empty()) return true;
			if (_case_sensitive) return name == wanted;
			return CompareStringOrdinal(name.data(), static_cast<int>(name.size()),
				wanted.data(), static_cast<int>(wanted.size()), TRUE) == CSTR_EQUAL;
		}

		void start()
		{
			ResetEvent(_event.get());
			_operation = {};
			_operation.hEvent = _event.get();
			if (!ReadDirectoryChangesW(_directory.get(), _buffer.data(), static_cast<DWORD>(_buffer.size()), FALSE,
				FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
				FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_ATTRIBUTES, nullptr, &_operation, nullptr))
				watch_error("cannot monitor directory changes");
			_pending = true;
		}

		watch_handle _directory, _event;
		std::filesystem::path _file;
		OVERLAPPED _operation{};
		alignas(DWORD) std::array<std::byte, 65536> _buffer;
		bool _pending = false;
		bool _case_sensitive = false;
	};
#elif defined(__linux__)
	[[noreturn]] void watch_error(const char *message)
	{
		throw std::system_error(errno, std::generic_category(), message);
	}

	class watcher
	{
	public:
		watcher(const std::filesystem::path &path, std::filesystem::path file)
			: _file(std::move(file))
		{
			_descriptor = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
			if (_descriptor < 0) watch_error("cannot open directory watcher");
			if (inotify_add_watch(_descriptor, path.c_str(), IN_ONLYDIR | IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB |
				IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF) >= 0) return;
			const auto error = errno;
			::close(_descriptor);
			throw std::system_error(error, std::generic_category(), "cannot monitor directory changes");
		}
		~watcher() { ::close(_descriptor); }

		std::vector<std::string> poll()
		{
			alignas(inotify_event) std::array<std::byte, 65536> buffer;
			ssize_t bytes;
			do { bytes = ::read(_descriptor, buffer.data(), buffer.size()); } while (bytes < 0 && errno == EINTR);
			if (bytes < 0)
			{
				if (errno == EAGAIN || errno == EWOULDBLOCK) return {};
				watch_error("cannot read directory changes");
			}
			std::vector<std::string> events;
			for (std::size_t offset = 0; offset < static_cast<std::size_t>(bytes);)
			{
				const auto &event = *reinterpret_cast<const inotify_event *>(buffer.data() + offset);
				offset += sizeof(inotify_event) + event.len;
				if (event.mask & IN_Q_OVERFLOW) throw std::runtime_error("directory watch event queue overflowed");
				if (event.mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT | IN_IGNORED))
					throw std::runtime_error("watched directory is no longer available");
				if (event.len == 0) continue;
				const auto length = std::find(event.name, event.name + event.len, '\0') - event.name;
				const std::string_view name(event.name, length);
				if (!_file.empty() && name != _file.native()) continue;
				const char *kind = event.mask & (IN_CREATE | IN_MOVED_TO) ? "create" :
					event.mask & (IN_DELETE | IN_MOVED_FROM) ? "delete" : "modify";
				append_event(events, kind, name);
			}
			return events;
		}

	private:
		std::filesystem::path _file;
		int _descriptor;
	};
#endif
}

struct x::directory_watches::state
{
#if defined(_WIN32) || defined(__linux__)
	std::map<std::int32_t, std::unique_ptr<watcher>> open_watches;
	std::int64_t next = 1;
#endif
};

x::directory_watches::directory_watches() = default;
x::directory_watches::~directory_watches() = default;

bool x::directory_watches::available()
{
#if defined(_WIN32) || defined(__linux__)
	return true;
#else
	return false;
#endif
}

std::int32_t x::directory_watches::open(const std::string &path, bool single_file)
{
#if defined(_WIN32) || defined(__linux__)
	if (path.empty() || path.find('\0') != std::string::npos) throw std::runtime_error("invalid directory watch path");
	auto root = utf8_path(path);
	std::filesystem::path file;
	if (single_file)
	{
		file = root.filename();
		if (file.empty() || file == "." || file == "..")
			throw std::runtime_error("invalid file watch path");
		root = root.parent_path();
		if (root.empty()) root = ".";
	}
	if (!_state) _state = std::make_unique<state>();
	if (_state->open_watches.size() >= 32 || _state->next > std::numeric_limits<std::int32_t>::max())
		throw std::runtime_error("directory watch limit exceeded");
	const auto handle = static_cast<std::int32_t>(_state->next);
	_state->open_watches.emplace(handle, std::make_unique<watcher>(root, std::move(file)));
	++_state->next;
	return handle;
#else
	throw std::runtime_error("native directory watching is unavailable");
#endif
}

std::vector<std::string> x::directory_watches::poll(std::int32_t handle)
{
#if defined(_WIN32) || defined(__linux__)
	if (_state)
		if (const auto found = _state->open_watches.find(handle); found != _state->open_watches.end())
			return found->second->poll();
#endif
	throw std::runtime_error("directory watcher is closed or invalid");
}

void x::directory_watches::close(std::int32_t handle)
{
#if defined(_WIN32) || defined(__linux__)
	if (_state) _state->open_watches.erase(handle);
#endif
}
