import "std.async" as asyncTools;
import "std.internal" as host;

public class Mutex {
	var held: bool = false;

	public func tryAcquire() -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.held) { return false; }
		this.held = true;
		return true;
	}
	public func release() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (!this.held) { throw "mutex is not held"; }
		this.held = false;
	}
}

public class Semaphore {
	var remaining: int32;
	var capacity: int32;

	construct(capacity: int32) {
		if (capacity < 1) { throw "semaphore capacity must be positive"; }
		this.remaining = capacity;
		this.capacity = capacity;
	}
	public func available() -> int32 { return this.remaining; }
	public func tryAcquire() -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.remaining == 0) { return false; }
		this.remaining--;
		return true;
	}
	public func release() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.remaining == this.capacity) { throw "semaphore is already at capacity"; }
		this.remaining++;
	}
}

public class CountDownLatch {
	var remaining: int32;

	construct(count: int32) {
		if (count < 0) { throw "latch count cannot be negative"; }
		this.remaining = count;
	}
	public func count() -> int32 { return this.remaining; }
	public func countDown() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.remaining > 0) { this.remaining--; }
	}
}

public func async acquire(mutex: Mutex) {
	while (!mutex.tryAcquire()) { await asyncTools.sleep(1); }
}
public func async acquire(semaphore: Semaphore) {
	while (!semaphore.tryAcquire()) { await asyncTools.sleep(1); }
}
public func async wait(latch: CountDownLatch) {
	while (latch.count() != 0) { await asyncTools.sleep(1); }
}
