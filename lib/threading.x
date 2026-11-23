import "std.internal" as host;
import "std.async" as tasks;

public func currentId() -> int64 { return host.threadId(); }
public func hardwareConcurrency() -> int32 { return host.cpuCount(); }
public func sleep(milliseconds: int32) -> task<void> { return tasks.sleep(milliseconds); }
public func async yieldNow() { yield; }
