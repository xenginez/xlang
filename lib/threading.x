import "std.internal" as host;
import "std.async" as tasks;

public func currentId() -> int64 { return host.threadId(); }
public func hardwareConcurrency() -> int32 { return host.cpuCount(); }
public func sleep(milliseconds: int32) -> task<void> { return tasks.sleep(milliseconds); }
public func async yieldNow() { yield; }
public func setTaskQuantum(instructions: int32) { host.setTaskQuantum(instructions); }

public template<T> func spawn(operation: func() -> T) -> task<T> { return host.runParallel(operation); }
public func spawn(operation: func() -> void) -> task<void> { return host.runParallel(operation); }
public template<T> func spawnShared(operation: func() -> T) -> task<T> { return host.runSharedVM(operation); }
public func spawnShared(operation: func() -> void) -> task<void> { return host.runSharedVM(operation); }
public func sharedInstructions() -> int64 { return host.sharedVMInstructions(); }

public struct SharedChannel { const handle: object; }

public func openChannel(capacity: int32) -> SharedChannel {
	return SharedChannel(host.parallelChannelCreate(capacity));
}
public func send(channel: SharedChannel, message: object) -> task<void> {
	return host.parallelChannelSend(channel.handle, message);
}
public func receive(channel: SharedChannel) -> task<object> {
	return host.parallelChannelReceive(channel.handle);
}
public func close(channel: SharedChannel) { host.parallelChannelClose(channel.handle); }

public struct AtomicInt64 { const handle: object; }

public func atomicInt64(initial: int64) -> AtomicInt64 { return AtomicInt64(host.parallelAtomicCreate(initial)); }
public func load(atomic: AtomicInt64) -> int64 { return host.parallelAtomicLoad(atomic.handle); }
public func store(atomic: AtomicInt64, value: int64) { host.parallelAtomicStore(atomic.handle, value); }
public func compareExchange(atomic: AtomicInt64, expected: int64, desired: int64) -> bool {
	return host.parallelAtomicCompareExchange(atomic.handle, expected, desired);
}
public func fetchAdd(atomic: AtomicInt64, amount: int64) -> int64 { return host.parallelAtomicAdd(atomic.handle, amount); }
