#include "async_file_io.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "common/module_file.h"

x::async_file_io::async_file_io() : _worker([this] { work(); }) {}

x::async_file_io::~async_file_io()
{
	{
		std::lock_guard lock(_mutex);
		_stopping = true;
	}
	_changes.notify_all();
}

std::uint64_t x::async_file_io::submit(std::string path, std::optional<std::string> contents)
{
	std::lock_guard lock(_mutex);
	const auto id = _next_id++;
	_requests.push_back({id, std::move(path), std::move(contents)});
	_changes.notify_all();
	return id;
}

bool x::async_file_io::discard_pending(std::uint64_t id)
{
	std::lock_guard lock(_mutex);
	const auto pending = std::ranges::find(_requests, id, &request::id);
	if (pending == _requests.end())
		return false;
	_requests.erase(pending);
	return true;
}

std::deque<x::async_file_io::completion> x::async_file_io::take_completed()
{
	std::lock_guard lock(_mutex);
	std::deque<completion> result;
	result.swap(_completed);
	return result;
}

void x::async_file_io::wait(std::optional<std::chrono::steady_clock::time_point> deadline)
{
	std::unique_lock lock(_mutex);
	const auto ready = [this] { return !_completed.empty(); };
	if (deadline)
		_changes.wait_until(lock, *deadline, ready);
	else
		_changes.wait(lock, ready);
}

void x::async_file_io::work()
{
	for (;;)
	{
		std::unique_lock lock(_mutex);
		_changes.wait(lock, [this] { return _stopping || !_requests.empty(); });
		if (_stopping)
			return;
		auto item = std::move(_requests.front());
		_requests.pop_front();
		lock.unlock();

		completion result{item.id, {}};
		try
		{
			if (item.path.find('\0') != std::string::npos)
				throw std::runtime_error("path contains a NUL byte");
			const auto path = utf8_path(item.path);
			if (item.contents)
			{
				const auto status = std::filesystem::symlink_status(path);
				if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
					throw std::runtime_error("expected a regular file destination");
				if (item.contents->size() > module::max_file_size)
					throw std::runtime_error("text exceeds 16 MiB");
				write_file_atomically(path, std::as_bytes(std::span<const char>(*item.contents)));
			}
			else
			{
				if (!std::filesystem::is_regular_file(path))
					throw std::runtime_error("expected an existing regular file");
				const auto bytes = read_file(path);
				const auto *text = bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data());
				result.text.emplace(text, bytes.size());
			}
		}
		catch (const std::exception &error)
		{
			result.failed = true;
			result.text = std::string(item.contents ? "async write failed: " : "async read failed: ") + error.what();
		}

		lock.lock();
		_completed.push_back(std::move(result));
		lock.unlock();
		_changes.notify_all();
	}
}
