import "std.internal" as host;
import "std.async" as tasks;
import "std.http" as http;
import "std.net" as net;
import "std.sync" as sync;
import "std.text" as text;

public func available() -> bool { return host.http2Available(); }

public class Request {
	var fields: string[];
	var payload: byte[];
	var sender: func(int32, http.Header[], byte[]) -> task<void>;

	construct(fields: string[], body: byte[], sender: func(int32, http.Header[], byte[]) -> task<void>) {
		this.fields = fields;
		this.payload = body;
		this.sender = sender;
	}

	public func header(name: string) -> string {
		for (var i = 0; i < len(this.fields); i += 2) {
			if (this.fields[i] == name) { return this.fields[i + 1]; }
		}
		return "";
	}
	public func method() -> string { return this.header(":method"); }
	public func target() -> string { return this.header(":path"); }
	public func scheme() -> string { return this.header(":scheme"); }
	public func authority() -> string { return this.header(":authority"); }
	public func body() -> byte[] { return this.payload; }
	public func headers() -> http.Header[] {
		var count = 0;
		for (var i = 0; i < len(this.fields); i += 2) {
			if (!text.startsWith(this.fields[i], ":")) { count++; }
		}
		var result = new http.Header[](count);
		var next = 0;
		for (var i = 0; i < len(this.fields); i += 2) {
			if (!text.startsWith(this.fields[i], ":")) {
				result[next] = http.Header(this.fields[i], this.fields[i + 1]);
				next++;
			}
		}
		return result;
	}
	public func respond(status: int32, headers: http.Header[], body: byte[]) -> task<void> {
		return this.sender(status, headers, body);
	}
}

public class Connection {
	var wire: net.ByteStream;
	var handle: int32;
	var progress: task<void> = host.createSignal();
	var output: sync.Mutex = sync.Mutex();
	var accepting: sync.Mutex = sync.Mutex();
	var failure: string = "";

	private construct(wire: net.ByteStream) {
		this.wire = wire;
		this.handle = host.http2Open();
	}

	public func static open(wire: net.ByteStream) -> Connection {
		var connection = Connection(wire);
		connection.pump();
		return connection;
	}

	public func closed() -> bool { return this.handle == 0; }

	func notify() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { return; }
		var previous = this.progress;
		this.progress = host.createSignal();
		host.notifySignal(previous);
	}

	public func close() {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { return; }
		var handle = this.handle;
		this.handle = 0;
		host.http2Close(handle);
		this.wire.close();
		host.notifySignal(this.progress);
	}

	func async flush() {
		while (!this.output.tryAcquire()) {
			if (this.closed()) { return; }
			await tasks.sleep(1);
		}
		defer { this.output.release(); }
		while (!this.closed()) {
			var packet = host.http2Drain(this.handle);
			if (len(packet) == 0) { return; }
			await this.wire.sendAllAsync(packet);
		}
	}

	func async pump() {
		defer { this.close(); }
		try {
			await this.flush();
			while (!this.closed() && host.http2Active(this.handle)) {
				var packet = await this.wire.receiveAsync(16384);
				if (len(packet) == 0 || this.closed()) { return; }
				host.http2Feed(this.handle, packet);
				await this.flush();
				if (!this.closed()) { this.notify(); }
			}
		} catch (error: string) {
			if (!this.closed()) { this.failure = error; }
		}
	}

	func take() -> Request {
		host.enterTaskCritical();
		defer { host.leaveTaskCritical(); }
		if (this.closed()) { return null; }
		var stream = host.http2TakeRequest(this.handle);
		if (stream == 0) { return null; }
		var fields = host.http2TakeHeaders(this.handle, stream);
		var body = host.http2TakeBody(this.handle, stream);
		var connection = this;
		return Request(fields, body,
			func([connection, stream], status: int32, headers: http.Header[], body: byte[]) -> task<void> {
				return connection.sendResponse(stream, status, headers, body);
			});
	}

	public func async accept() -> Request {
		if (!this.accepting.tryAcquire()) { throw "another HTTP/2 request read is pending"; }
		defer { this.accepting.release(); }
		while (!this.closed()) {
			var notified = this.progress;
			var request = this.take();
			if (request != null) { return request; }
			await notified;
		}
		if (this.failure != "") { throw this.failure; }
		return null;
	}

	func async sendResponse(stream: int32, status: int32, headers: http.Header[], body: byte[]) {
		if (len(headers) > 256) { throw "too many HTTP/2 response headers"; }
		var fields = new string[](len(headers) * 2);
		foreach (header, index : headers) {
			fields[index * 2] = header.name;
			fields[index * 2 + 1] = header.value;
		}
		if (this.closed()) { throw "HTTP/2 connection is closed"; }
		host.http2Respond(this.handle, stream, status, fields, body);
		while (!this.closed()) {
			var notified = this.progress;
			await this.flush();
			if (this.closed()) { break; }
			if (!host.http2ResponsePending(this.handle, stream)) { return; }
			await notified;
		}
		throw "HTTP/2 connection closed while sending a response";
	}
}

public class Server {
	var listener: net.StreamListener;
	var secure: bool;

	construct(listener: net.StreamListener, secure: bool) {
		this.listener = listener;
		this.secure = secure;
	}

	public func port() -> int32 { return this.listener.localPort(); }
	public func close() { this.listener.close(); }
	public func async accept(timeoutMs: int32) -> Connection {
		var pending = this.listener.acceptStream(timeoutMs);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
			}
		}
		var wire = await pending;
		if (this.secure && cast<net.TlsServerSocket>(wire).applicationProtocol() != "h2") {
			throw "TLS peer did not negotiate h2";
		}
		var connection = Connection.open(wire);
		transferred = true;
		return connection;
	}
}

public func listen(address: string, port: int32) -> Server {
	if (!available()) { throw "HTTP/2 server support is disabled"; }
	return Server(net.listen(address, port), false);
}

public func listenTls(address: string, port: int32, certificate: string, key: string) -> Server {
	if (!available()) { throw "HTTP/2 server support is disabled"; }
	return Server(net.listenTls(address, port, certificate, key, ["h2"]), true);
}
