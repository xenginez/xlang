#include "parallel_shared.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

void x::parallel_mailbox::post(completion result)
{
	{
		std::lock_guard lock(_mutex);
		_completed.push_back(std::move(result));
	}
	_changed.notify_one();
}

std::deque<x::parallel_mailbox::completion> x::parallel_mailbox::take_completed()
{
	std::lock_guard lock(_mutex);
	std::deque<completion> completed;
	completed.swap(_completed);
	return completed;
}

void x::parallel_mailbox::wait(std::optional<std::chrono::steady_clock::time_point> deadline)
{
	std::unique_lock lock(_mutex);
	const auto ready = [this] { return !_completed.empty(); };
	if (deadline)
		_changed.wait_until(lock, *deadline, ready);
	else
		_changed.wait(lock, ready);
}

x::parallel_channel::parallel_channel(std::int32_t capacity)
{
	if (capacity < 1 || capacity > 1024)
		throw std::runtime_error("parallel channel capacity must be 1 to 1024");
	_capacity = static_cast<std::size_t>(capacity);
}

void x::parallel_channel::send(const std::shared_ptr<parallel_mailbox> &owner, std::uint64_t id, worker_payload message)
{
	std::lock_guard lock(_mutex);
	if (_closed)
	{
		owner->post({id, {std::string("parallel channel is closed"), {}}, true});
		return;
	}
	if (!_receivers.empty())
	{
		const auto peer = std::move(_receivers.front());
		_receivers.pop_front();
		peer.owner->post({peer.id, std::move(message)});
	}
	else if (_messages.size() < _capacity)
		_messages.push_back(std::move(message));
	else
	{
		_senders.push_back({owner, id, std::move(message)});
		return;
	}
	owner->post({id, {}});
}

void x::parallel_channel::receive(const std::shared_ptr<parallel_mailbox> &owner, std::uint64_t id)
{
	std::lock_guard lock(_mutex);
	if (!_messages.empty())
	{
		auto message = std::move(_messages.front());
		_messages.pop_front();
		if (!_senders.empty())
		{
			auto peer = std::move(_senders.front());
			_senders.pop_front();
			_messages.push_back(std::move(peer.message));
			peer.owner->post({peer.id, {}});
		}
		owner->post({id, std::move(message)});
	}
	else if (_closed)
		owner->post({id, {std::string("parallel channel is closed"), {}}, true});
	else
		_receivers.push_back({owner, id, {}});
}

void x::parallel_channel::close()
{
	std::lock_guard lock(_mutex);
	_closed = true;
	for (auto *requests : {&_senders, &_receivers})
	{
		for (const auto &pending : *requests)
			pending.owner->post({pending.id, {std::string("parallel channel is closed"), {}}, true});
		requests->clear();
	}
}

bool x::parallel_channel::cancel(const parallel_mailbox *owner, std::uint64_t id)
{
	std::lock_guard lock(_mutex);
	for (auto *requests : {&_senders, &_receivers})
	{
		const auto pending = std::ranges::find_if(*requests, [=](const request &current) {
			return current.owner.get() == owner && current.id == id;
		});
		if (pending != requests->end())
		{
			requests->erase(pending);
			return true;
		}
	}
	return false;
}

std::int64_t x::parallel_atomic::add(std::int64_t amount)
{
	auto current = _value.load();
	for (;;)
	{
		if ((amount > 0 && current > std::numeric_limits<std::int64_t>::max() - amount) ||
			(amount < 0 && current < std::numeric_limits<std::int64_t>::min() - amount))
			throw std::runtime_error("parallel atomic int64 arithmetic overflow");
		if (_value.compare_exchange_weak(current, current + amount))
			return current;
	}
}
