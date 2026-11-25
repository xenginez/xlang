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

public class ChildProcess {
	var handle: int32;

	private construct(handle: int32) { this.handle = handle; }
	public func static spawn(executable: string, arguments: string[]) -> ChildProcess {
		return ChildProcess(host.processSpawn(executable, arguments));
	}
	public func writeInput(data: byte[]) -> task<void> { return host.processWrite(this.handle, data); }
	public func readOutput(maximum: int32) -> task<byte[]> { return host.processStdout(this.handle, maximum); }
	public func readError(maximum: int32) -> task<byte[]> { return host.processStderr(this.handle, maximum); }
	public func closeInput() { host.processCloseInput(this.handle); }
	public func wait() -> task<int32> { return host.processWait(this.handle); }
	public func terminate() -> bool { return host.processTerminate(this.handle); }
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		var handle = this.handle;
		this.handle = 0;
		host.processClose(handle);
	}
}

public func spawn(executable: string, arguments: string[]) -> ChildProcess { return ChildProcess.spawn(executable, arguments); }
