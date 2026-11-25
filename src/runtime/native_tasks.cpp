#include "native_tasks.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace
{
	using namespace x;
	using task_clock = std::chrono::steady_clock;

	class native_tasks
	{
		struct task
		{
			jit_function entry = nullptr;
			std::vector<jit_value> arguments;
			jit_value result{};
			std::uint32_t type = 0;
			jit_status status = jit_status::success;
			bool finished = false;
			bool observed = false;
			bool unwinding = false;
			std::vector<task *> waiters;
			std::jthread thread;
		};

	public:
		native_tasks(native_task_copy copy, jit_value *globals, jit_memory_usage *memory, std::string *output)
			: _copy(copy), _globals(globals), _memory(memory), _output(output)
		{
			_memory->scheduler = this;
		}

		~native_tasks()
		{
			{
				std::lock_guard lock(_mutex);
				abort(jit_status::task_limit);
			}
			for (auto &[handle, task] : _tasks)
				if (task->thread.joinable())
					task->thread.join();
			_memory->scheduler = nullptr;
		}

		jit_status run(jit_function entry, const jit_value *arguments, jit_value *result, std::uint32_t depth, std::uint32_t slots)
		{
			const auto status = entry(arguments, result, depth, slots, _globals, _memory, _output);
			finish_unwind(_root);
			if (status != jit_status::success)
				return status;
			std::unique_lock lock(_mutex);
			dispatch(lock);
			_changed.wait(lock, [&] { return _failure || _outstanding == 0; });
			if (_failure)
				return *_failure;
			for (const auto &[handle, task] : _tasks)
				if (task->status == jit_status::language_exception && !task->observed)
				{
					_copy(result, &task->result, _memory);
					return jit_status::unobserved_task_exception;
				}
			return jit_status::success;
		}

		jit_status submit(jit_function entry, const jit_value *arguments, std::uint32_t count, std::uint32_t type,
			std::optional<task_clock::time_point> deadline, jit_value *result)
		{
			std::lock_guard lock(_mutex);
			reap_threads();
			if (_tasks.size() >= 1024 * 1024)
				return jit_status::task_limit;
			auto child = std::make_unique<task>();
			child->entry = entry;
			child->arguments.resize(count);
			child->type = type;
			const auto address = reinterpret_cast<std::uintptr_t>(child.get());
			const auto position = _tasks.emplace(address, std::move(child)).first;
			auto &queued = *position->second;
			try
			{
				if (deadline)
					_timers.emplace(*deadline, &queued);
				else
					_ready.push_back(&queued);
			}
			catch (...)
			{
				_tasks.erase(position);
				throw;
			}
			for (std::uint32_t index = 0; index < count; ++index)
				_copy(&queued.arguments[index], arguments + index, _memory);
			++_outstanding;
			const jit_value value{address, type};
			_copy(result, &value, _memory);
			return jit_status::success;
		}

		jit_status await(const jit_value &input, jit_value *result)
		{
			std::unique_lock lock(_mutex);
			const auto found = _tasks.find(static_cast<std::uintptr_t>(input.bits));
			if (found == _tasks.end() || found->second->type != input.type)
				return jit_status::task_type;
			auto &target = *found->second;
			auto *caller = _current;
			if (&target == caller)
				return jit_status::self_await;
			target.observed = true;
			if (!target.finished)
			{
				target.waiters.push_back(caller);
				reschedule(lock);
				_changed.wait(lock, [&] { return _failure || _current == caller; });
			}
			if (_failure)
				return begin_unwind(lock, *caller);
			_copy(result, &target.result, _memory);
			return target.status;
		}

		jit_status yield()
		{
			std::unique_lock lock(_mutex);
			auto *caller = _current;
			_ready.push_back(caller);
			reschedule(lock);
			_changed.wait(lock, [&] { return _failure || _current == caller; });
			return _failure ? begin_unwind(lock, *caller) : jit_status::success;
		}

	private:
		void abort(jit_status status)
		{
			if (!_failure)
				_failure = status;
			_changed.notify_all();
		}

		jit_status begin_unwind(std::unique_lock<std::mutex> &lock, task &caller)
		{
			const auto failure = *_failure;
			lock.unlock();
			// Fatal errors wake every suspended thread. Release native frames one at a time.
			_unwind_mutex.lock();
			caller.unwinding = true;
			return failure;
		}

		void finish_unwind(task &caller)
		{
			if (caller.unwinding)
				_unwind_mutex.unlock();
		}

		void reap_threads()
		{
			for (auto entry = _threads.begin(); entry != _threads.end();)
			{
				auto *task = *entry;
				if (task->finished && task->thread.get_id() != std::this_thread::get_id())
				{
					task->thread.join();
					entry = _threads.erase(entry);
				}
				else
					++entry;
			}
		}

		void finish(task &completed)
		{
			completed.finished = true;
			--_outstanding;
			for (auto *waiting : completed.waiters)
				_ready.push_back(waiting);
			completed.waiters.clear();
		}

		void dispatch(std::unique_lock<std::mutex> &lock)
		{
			while (!_failure)
			{
				const auto now = task_clock::now();
				while (!_timers.empty() && _timers.begin()->first <= now)
				{
					auto *timer = _timers.begin()->second;
					_timers.erase(_timers.begin());
					finish(*timer);
				}
				if (!_ready.empty())
				{
					_current = _ready.front();
					_ready.pop_front();
					if (_current->entry && !_current->thread.joinable())
					{
						reap_threads();
						if (_threads.size() >= native_frame_limit)
						{
							abort(jit_status::task_limit);
							return;
						}
						_threads.push_back(_current);
						_current->thread = std::jthread([this, child = _current] { run_child(*child); });
					}
					_changed.notify_all();
					return;
				}
				if (_timers.empty())
				{
					_current = nullptr;
					if (_outstanding)
						abort(jit_status::task_deadlock);
					else
						_changed.notify_all();
					return;
				}
				const auto deadline = _timers.begin()->first;
				_changed.wait_until(lock, deadline);
			}
		}

		void reschedule(std::unique_lock<std::mutex> &lock)
		{
			try
			{
				dispatch(lock);
			}
			catch (const std::exception &)
			{
				abort(jit_status::task_limit);
			}
		}

		void run_child(task &child) noexcept
		{
			std::unique_lock lock(_mutex);
			_changed.wait(lock, [&] { return _failure || _current == &child; });
			if (_failure)
				return;
			lock.unlock();

			const auto status = child.entry(child.arguments.data(), &child.result, 0, native_slot_limit,
				_globals, _memory, _output);
			// The scheduler grants only one thread access to the native heap at a time.
			const jit_value empty{};
			for (auto &argument : child.arguments)
				_copy(&argument, &empty, _memory);
			child.arguments.clear();
			finish_unwind(child);

			lock.lock();
			if (_failure)
				return;
			if (status != jit_status::success && status != jit_status::language_exception)
			{
				abort(status);
				return;
			}
			child.status = status;
			try
			{
				finish(child);
				dispatch(lock);
			}
			catch (const std::exception &)
			{
				abort(jit_status::task_limit);
			}
		}

		native_task_copy _copy;
		jit_value *_globals;
		jit_memory_usage *_memory;
		std::string *_output;
		std::mutex _mutex;
		std::mutex _unwind_mutex;
		std::condition_variable _changed;
		task _root;
		task *_current = &_root;
		std::map<std::uintptr_t, std::unique_ptr<task>> _tasks;
		std::vector<task *> _threads;
		std::deque<task *> _ready;
		std::multimap<task_clock::time_point, task *> _timers;
		std::size_t _outstanding = 0;
		std::optional<jit_status> _failure;
	};

	template<class Operation>
	jit_status run_task_operation(Operation operation) noexcept
	{
		try
		{
			return operation();
		}
		catch (const std::exception &)
		{
			return jit_status::task_limit;
		}
	}
}

x::jit_status x::xlang_native_run_tasks(jit_function entry, native_task_copy copy, const jit_value *arguments,
	jit_value *result, std::uint32_t depth, std::uint32_t slots, jit_value *globals, jit_memory_usage *memory,
	std::string *output) noexcept
{
	return run_task_operation([&] {
		return native_tasks(copy, globals, memory, output).run(entry, arguments, result, depth, slots);
	});
}

x::jit_status x::xlang_native_spawn_task(jit_memory_usage *memory, jit_function entry, const jit_value *arguments,
	std::uint32_t count, std::uint32_t type, jit_value *result) noexcept
{
	return run_task_operation([&] {
		return static_cast<native_tasks *>(memory->scheduler)->submit(entry, arguments, count, type, std::nullopt, result);
	});
}

x::jit_status x::xlang_native_sleep_task(jit_memory_usage *memory, std::int32_t milliseconds,
	std::uint32_t type, jit_value *result) noexcept
{
	if (milliseconds < 0)
		return jit_status::negative_sleep;
	return run_task_operation([&] {
		return static_cast<native_tasks *>(memory->scheduler)->submit(nullptr, nullptr, 0, type,
			task_clock::now() + std::chrono::milliseconds(milliseconds), result);
	});
}

x::jit_status x::xlang_native_await_task(jit_memory_usage *memory, const jit_value *task, jit_value *result) noexcept
{
	return run_task_operation([&] { return static_cast<native_tasks *>(memory->scheduler)->await(*task, result); });
}

x::jit_status x::xlang_native_yield_task(jit_memory_usage *memory) noexcept
{
	return run_task_operation([&] { return static_cast<native_tasks *>(memory->scheduler)->yield(); });
}
