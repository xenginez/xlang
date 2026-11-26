import "std.internal" as host;
import "std.async" as tasks;
import "std.http" as http;
import "std.sync" as sync;
import "std.time" as time;

public func available() -> bool { return host.http3Available(); }

public class Request : http.StreamRequest {
	construct(fields: string[], body: byte[], sender: func(int32, http.Header[], byte[]) -> task<void>) {
		super(fields, body, sender);
	}
}

class ListenerState {
	public var handle: int32;
	public var failure: string = "";

	construct(handle: int32) { this.handle = handle; }

	public func close() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.handle == 0) { return; }
		var handle = this.handle;
		this.handle = 0;
		host.http3ServerClose(handle);
	}

	func poll() -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.handle == 0) { return false; }
		host.http3Poll(this.handle);
		return true;
	}

	public func async pump() {
		defer { this.close(); }
		try { while (this.poll()) { await tasks.sleep(2); } }
		catch (error: string) { this.failure = error; }
	}
}

public class Connection {
	var state: ListenerState;
	var handle: int32;
	var accepting: sync.Mutex = sync.Mutex();

	construct(state: ListenerState, handle: int32) {
		this.state = state;
		this.handle = handle;
	}

	public func closed() -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		return this.state.handle == 0 || this.handle == 0 || !host.http3Connected(this.state.handle, this.handle);
	}

	public func close() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.state.handle != 0 && this.handle != 0) {
			host.http3Disconnect(this.state.handle, this.handle);
		}
		this.handle = 0;
	}

	func take() -> Request {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { return null; }
		var stream = host.http3TakeRequest(this.state.handle, this.handle);
		if (stream < 0) { return null; }
		var fields = host.http3TakeHeaders(this.state.handle, this.handle, stream);
		var body = host.http3TakeBody(this.state.handle, this.handle, stream);
		var connection = this;
		return Request(fields, body,
			func([connection, stream], status: int32, headers: http.Header[], body: byte[]) -> task<void> {
				return connection.sendResponse(stream, status, headers, body);
			});
	}

	public func async accept() -> Request {
		if (!this.accepting.tryAcquire()) { throw "another HTTP/3 request read is pending"; }
		defer { this.accepting.release(); }
		while (!this.closed()) {
			var request = this.take();
			if (request != null) { return request; }
			await tasks.sleep(2);
		}
		if (this.state.failure != "") { throw this.state.failure; }
		return null;
	}

	func submit(stream: int64, status: int32, fields: string[], body: byte[]) {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { throw "HTTP/3 connection is closed"; }
		host.http3Respond(this.state.handle, this.handle, stream, status, fields, body);
	}

	func pending(stream: int64) -> bool {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { throw "HTTP/3 connection closed while sending a response"; }
		return host.http3ResponsePending(this.state.handle, this.handle, stream);
	}

	func cancel(stream: int64) {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (!this.closed()) { host.http3CancelResponse(this.state.handle, this.handle, stream); }
	}

	func async sendResponse(stream: int64, status: int32, headers: http.Header[], body: byte[]) {
		if (len(headers) > 256) { throw "too many HTTP/3 response headers"; }
		var fields = new string[](len(headers) * 2);
		foreach (header, index : headers) {
			fields[index * 2] = header.name;
			fields[index * 2 + 1] = header.value;
		}
		this.submit(stream, status, fields, body);
		var complete = false;
		defer { if (!complete) { this.cancel(stream); } }
		while (this.pending(stream)) { await tasks.sleep(2); }
		complete = true;
	}
}

public class Server {
	var state: ListenerState;
	var addressPort: int32;
	var accepting: sync.Mutex = sync.Mutex();

	construct(handle: int32) {
		this.state = ListenerState(handle);
		this.addressPort = host.http3Port(handle);
		this.state.pump();
	}

	public func port() -> int32 { return this.addressPort; }
	public func close() { this.state.close(); }

	func take() -> Connection {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.state.handle == 0) { return null; }
		var handle = host.http3Accept(this.state.handle);
		return handle == 0 ? null : Connection(this.state, handle);
	}

	public func async accept(timeoutMs: int32) -> Connection {
		if (timeoutMs < 0) { throw "invalid HTTP/3 accept timeout"; }
		if (!this.accepting.tryAcquire()) { throw "another HTTP/3 connection accept is pending"; }
		defer { this.accepting.release(); }
		var started = time.monotonicNanoseconds();
		while (this.state.handle != 0) {
			var connection = this.take();
			if (connection != null) { return connection; }
			if (time.monotonicNanoseconds() - started >= cast<int64>(timeoutMs) * 1000000) {
				throw "HTTP/3 accept timed out";
			}
			await tasks.sleep(2);
		}
		if (this.state.failure != "") { throw this.state.failure; }
		throw "HTTP/3 server is closed";
	}
}

public func listen(address: string, port: int32, certificate: string, key: string) -> Server {
	return Server(host.http3Listen(address, port, certificate, key));
}
