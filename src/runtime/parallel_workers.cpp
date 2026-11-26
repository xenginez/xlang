#include "parallel_workers.h"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

x::parallel_workers::parallel_workers(std::shared_ptr<parallel_worker_budget> inherited, unsigned maximum_threads)
	: _budget(inherited ? inherited : std::make_shared<parallel_worker_budget>()), _nested(inherited != nullptr)
{
	if (_nested)
		return;
	const auto count = std::clamp(std::thread::hardware_concurrency(), 1u, maximum_threads);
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
	if (_nested)
	{
		reap_nested_threads();
		// A suspended parent occupies a pool thread while its child runs.
		if (!_budget->try_acquire())
			throw std::runtime_error("parallel nested worker limit exceeded");
		try
		{
			const auto token = _running.try_emplace(id).first->second.get_token();
			_nested_threads.try_emplace(id, [this, item = request{id, std::move(run)}, token]() mutable {
				run_request(std::move(item), token);
			});
		}
		catch (...)
		{
			_running.erase(id);
			_budget->release();
			throw;
		}
		return id;
	}
	_queues[id % _queues.size()].push_back({id, std::move(run)});
	++_queued;
	_changed.notify_all();
	return id;
}

bool x::parallel_workers::cancel(std::uint64_t id)
{
	std::lock_guard lock(_mutex);
	if (!_nested)
	{
		auto &queue = _queues[id % _queues.size()];
		if (const auto pending = std::ranges::find(queue, id, &request::id); pending != queue.end())
		{
			queue.erase(pending);
			--_queued;
			return true;
		}
	}
	const auto running = _running.find(id);
	return running != _running.end() && running->second.request_stop();
}

std::deque<x::parallel_workers::completion> x::parallel_workers::take_completed()
{
	std::lock_guard lock(_mutex);
	reap_nested_threads();
	std::deque<completion> completed;
	completed.swap(_completed);
	return completed;
}

void x::parallel_workers::reap_nested_threads()
{
	std::erase_if(_nested_threads, [this](const auto &entry) { return !_running.contains(entry.first); });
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
		const auto token = _running.try_emplace(item.id).first->second.get_token();
		lock.unlock();
		run_request(std::move(item), token);
	}
}

void x::parallel_workers::run_request(request item, std::stop_token token)
{
	worker_result result;
	try
	{
		result = item.run(token);
	}
	catch (const std::exception &error)
	{
		result = {{std::string(error.what()), {}}, true, {}};
	}
	{
		std::lock_guard lock(_mutex);
		_running.erase(item.id);
		if (_nested)
			_budget->release();
		if (!token.stop_requested())
			_completed.push_back({item.id, std::move(result)});
	}
	_changed.notify_all();
}
