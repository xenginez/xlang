import "std.internal" as host;

public func currentId() -> int64 { return host.processId(); }
public func run(executable: string, arguments: string[]) -> int32 {
	return host.runProcess(executable, arguments);
}
