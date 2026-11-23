import "std.internal" as host;
import "std.async" as tasks;

public func unixMilliseconds() -> int64 { return host.wallTime(); }
public func monotonicNanoseconds() -> int64 { return host.monotonicTime(); }
public func sleep(milliseconds: int32) -> task<void> { return tasks.sleep(milliseconds); }
public func secondsToMilliseconds(seconds: int64) -> int64 { return seconds * 1000; }
