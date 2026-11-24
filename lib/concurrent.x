import "std.container" as container;
import "std.internal" as host;
import "std.async" as tasks;
import "std.threading" as threading;

class Signal {
	var pending: task<void>[] = [];

	public func wait(ready: bool) -> task<void> {
		if (ready) {
			var complete = host.createSignal();
			host.notifySignal(complete);
			return complete;
		}
		if (len(this.pending) == 0) { this.pending = [host.createSignal()]; }
		return this.pending[0];
	}
	public func notify() {
		if (len(this.pending) == 0) { return; }
		var signal = this.pending[0];
		this.pending = [];
		host.notifySignal(signal);
	}
}

public template<T> class Channel {
	var capacity: int32;
	var items: container.Queue<T> = container.Queue<T>();
	var ended: bool = false;
	var readable: Signal = Signal();
	var writable: Signal = Signal();

	construct(capacity: int32) {
		if (capacity < 1) { throw "channel capacity must be positive"; }
		this.capacity = capacity;
	}

	public func length() -> int32 {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		return this.items.length();
	}
	public func closed() -> bool { return this.ended; }
	public func close() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.ended) { return; }
		this.ended = true;
		this.readable.notify();
		this.writable.notify();
	}

	public func trySend(value: T) -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.ended) { throw "channel is closed"; }
		if (this.items.length() == this.capacity) { return false; }
		this.items.enqueue(value);
		this.readable.notify();
		return true;
	}
	public func take() -> T {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.items.empty()) {
			if (this.ended) { throw "channel is closed"; }
			throw "channel is empty";
		}
		var value = this.items.dequeue();
		this.writable.notify();
		return value;
	}
	public func waitReadable() -> task<void> {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		return this.readable.wait(this.ended || !this.items.empty());
	}
	public func waitWritable() -> task<void> {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		return this.writable.wait(this.ended || this.items.length() < this.capacity);
	}
	public func send(value: T) -> task<void> { return sendValue<T>(this, value); }
	public func receive() -> task<T> { return receiveValue<T>(this); }
}

template<T> func async sendValue(channel: Channel<T>, value: T) {
	while (!channel.trySend(value)) { await channel.waitWritable(); }
}

template<T> func takeIfReady(channel: Channel<T>) -> T[] {
	host.enterTaskCritical();
	defer { host.leaveTaskCritical(); }
	if (channel.length() != 0 || channel.closed()) { return [channel.take()]; }
	return [];
}

template<T> func async receiveValue(channel: Channel<T>) -> T {
	var result = takeIfReady<T>(channel);
	while (len(result) == 0) {
		await channel.waitReadable();
		result = takeIfReady<T>(channel);
	}
	return result[0];
}

public template<T> func async launch(operation: func() -> T) -> T {
	yield;
	return operation();
}

public template<T> func async join(tasks: task<T>[]) -> T[] {
	var result = new T[](len(tasks));
	foreach (pending, index : tasks) { result[index] = await pending; }
	return result;
}

template<T, U> func async apply(value: T, operation: func(T) -> U) -> U {
	yield;
	return operation(value);
}

public template<T, U> func async mapOrdered(values: T[], operation: func(T) -> U) -> U[] {
	var pending = new task<U>[](len(values));
	foreach (value, index : values) { pending[index] = apply<T, U>(value, operation); }
	return await join<U>(pending);
}

template<T, U> func spawnMapValue(value: T, operation: func(T) -> U) -> task<U> {
	return threading.spawn<U>(func([value, operation]) -> U { return operation(value); });
}

public template<T, U> func async parallelMapOrdered(values: T[], operation: func(T) -> U) -> U[] {
	var result = new U[](len(values));
	var available = threading.hardwareConcurrency();
	var width = available < 8 ? available : 8;
	for (var start = 0; start < len(values); start += width) {
		var remaining = len(values) - start;
		var size = remaining < width ? remaining : width;
		var pending = new task<U>[](size);
		var submitted = 0;
		defer {
			for (var i = 0; i < submitted; i++) { tasks.cancel(pending[i]); }
		}
		for (var i = 0; i < size; i++) {
			pending[i] = spawnMapValue<T, U>(values[start + i], operation);
			submitted++;
		}
		for (var i = 0; i < size; i++) { result[start + i] = await pending[i]; }
	}
	return result;
}
