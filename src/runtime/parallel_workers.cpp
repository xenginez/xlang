#include "parallel_workers.h"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

x::parallel_workers::parallel_workers()
{
	const auto count = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
	_queues.resize(count);
	_threads.reserve(count);
	for (unsigned i = 0; i < count; ++i)
		_threads.emplace_back([this, i](std::stop_token stop) { work(stop, i); });
}

x::parallel_workers::~parallel_workers()
{
	{
		std::lock_guard lock(_mutex);
		for (auto &thread : _threads)
			thread.request_stop();
		for (auto &[id, source] : _running)
			source.request_stop();
	}
	_changed.notify_all();
}

std::uint64_t x::parallel_workers::submit(job run)
{
	std::lock_guard lock(_mutex);
	if (_queued + _running.size() + _completed.size() >= 32)
		throw std::runtime_error("parallel task limit exceeded");
	const auto id = _next_id++;
	_queues[id % _queues.size()].push_back({id, std::move(run)});
	++_queued;
	_changed.notify_all();
	return id;
}

bool x::parallel_workers::cancel(std::uint64_t id)
{
	std::lock_guard lock(_mutex);
	auto &queue = _queues[id % _queues.size()];
	if (const auto pending = std::ranges::find(queue, id, &request::id); pending != queue.end())
	{
		queue.erase(pending);
		--_queued;
		return true;
	}
	const auto running = _running.find(id);
	return running != _running.end() && running->second.request_stop();
}

std::deque<x::parallel_workers::completion> x::parallel_workers::take_completed()
{
	std::lock_guard lock(_mutex);
	std::deque<completion> completed;
	completed.swap(_completed);
	return completed;
}

void x::parallel_workers::wait(std::optional<std::chrono::steady_clock::time_point> deadline)
{
	std::unique_lock lock(_mutex);
	const auto ready = [this] { return !_completed.empty(); };
	if (deadline)
		_changed.wait_until(lock, *deadline, ready);
	else
		_changed.wait(lock, ready);
}

void x::parallel_workers::work(std::stop_token stop, std::size_t worker)
{
	for (;;)
	{
		std::unique_lock lock(_mutex);
		_changed.wait(lock, stop, [this] { return _queued != 0; });
		if (stop.stop_requested())
			return;
		auto queue = worker;
		while (_queues[queue].empty())
			queue = (queue + 1) % _queues.size();
		auto item = std::move(_queues[queue].front());
		_queues[queue].pop_front();
		--_queued;
		const auto running = _running.try_emplace(item.id).first;
		const auto token = running->second.get_token();
		lock.unlock();

		worker_result result;
		try
		{
			result = item.run(token);
		}
		catch (const std::exception &error)
		{
			result = {std::string(error.what()), true, {}};
		}

		lock.lock();
		_running.erase(running);
		if (!token.stop_requested())
			_completed.push_back({item.id, std::move(result)});
		lock.unlock();
		_changed.notify_all();
	}
}
