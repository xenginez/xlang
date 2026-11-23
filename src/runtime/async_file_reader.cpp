#include "async_file_reader.h"

#include <stdexcept>
#include <utility>

#include "common/module_file.h"

x::async_file_reader::async_file_reader() : _worker([this] { work(); }) {}

x::async_file_reader::~async_file_reader()
{
	{
		std::lock_guard lock(_mutex);
		_stopping = true;
	}
	_changes.notify_all();
}

std::uint64_t x::async_file_reader::submit(std::string path)
{
	std::lock_guard lock(_mutex);
	const auto id = _next_id++;
	_requests.push_back({id, std::move(path)});
	_changes.notify_all();
	return id;
}

std::deque<x::async_file_reader::completion> x::async_file_reader::take_completed()
{
	std::lock_guard lock(_mutex);
	std::deque<completion> result;
	result.swap(_completed);
	return result;
}

void x::async_file_reader::wait(std::optional<std::chrono::steady_clock::time_point> deadline)
{
	std::unique_lock lock(_mutex);
	const auto ready = [this] { return !_completed.empty(); };
	if (deadline)
		_changes.wait_until(lock, *deadline, ready);
	else
		_changes.wait(lock, ready);
}

void x::async_file_reader::work()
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
			if (!std::filesystem::is_regular_file(path))
				throw std::runtime_error("expected an existing regular file");
			const auto bytes = read_file(path);
			if (!bytes.empty())
				result.text.assign(reinterpret_cast<const char *>(bytes.data()), bytes.size());
		}
		catch (const std::exception &error)
		{
			result.failed = true;
			result.text = std::string("async read failed: ") + error.what();
		}

		lock.lock();
		_completed.push_back(std::move(result));
		lock.unlock();
		_changes.notify_all();
	}
}
