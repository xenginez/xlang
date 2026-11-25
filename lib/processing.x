import "std.internal" as host;
import "std.threading" as threading;

public func currentId() -> int64 { return host.processId(); }
public func run(executable: string, arguments: string[]) -> int32 {
	return host.runProcess(executable, arguments);
}

public struct ProcessResult { status: int32; standardOutput: byte[]; standardError: byte[]; }

public func capture(executable: string, arguments: string[], standardInput: byte[]) -> ProcessResult {
	var result = host.captureProcess(executable, arguments, standardInput);
	var status = 0;
	var output: byte[] = [];
	var error: byte[] = [];
	tuple(status, output, error) = result;
	return ProcessResult(status, output, error);
}

public func captureAsync(executable: string, arguments: string[], standardInput: byte[]) -> task<ProcessResult> {
	return threading.spawn<ProcessResult>(func([executable, arguments, standardInput]) -> ProcessResult {
		return capture(executable, arguments, standardInput);
	});
}
