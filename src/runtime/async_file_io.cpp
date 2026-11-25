#include "async_file_io.h"

#include <algorithm>
#include <future>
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

std::uint64_t x::async_file_io::enqueue(operation run, bool report)
{
	std::lock_guard lock(_mutex);
	const auto id = _next_id++;
	_requests.push_back({id, std::move(run), report});
	_changes.notify_all();
	return id;
}

std::uint64_t x::async_file_io::submit(operation run)
{
	return enqueue(std::move(run), true);
}

x::async_file_io::operation x::async_file_io::text_operation(std::string path, std::optional<std::string> contents)
{
	return [path = std::move(path), contents = std::move(contents)]() -> standard_value {
		try
		{
			if (path.find('\0') != std::string::npos)
				throw std::runtime_error("path contains a NUL byte");
			const auto file = utf8_path(path);
			if (contents)
			{
				const auto status = std::filesystem::symlink_status(file);
				if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
					throw std::runtime_error("expected a regular file destination");
				if (contents->size() > module::max_file_size)
					throw std::runtime_error("text exceeds 16 MiB");
				write_file_atomically(file, std::as_bytes(std::span<const char>(*contents)));
				return std::monostate{};
			}
			if (!std::filesystem::is_regular_file(file))
				throw std::runtime_error("expected an existing regular file");
			const auto bytes = read_file(file);
			const auto *text = bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data());
			return std::string(text, bytes.size());
		}
		catch (const std::exception &error)
		{
			throw std::runtime_error(std::string(contents ? "async write failed: " : "async read failed: ") + error.what());
		}
	};
}

x::standard_value x::async_file_io::invoke(operation run)
{
	const auto task = std::make_shared<std::packaged_task<standard_value()>>(std::move(run));
	auto result = task->get_future();
	enqueue([task]() -> standard_value {
		(*task)();
		return std::monostate{};
	}, false);
	return result.get();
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
			result.payload = item.run();
		}
		catch (const std::exception &error)
		{
			result.failed = true;
			result.payload = std::string(error.what());
		}

		if (!item.report)
			continue;
		lock.lock();
		_completed.push_back(std::move(result));
		lock.unlock();
		_changes.notify_all();
	}
}
