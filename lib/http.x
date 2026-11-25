import "std.async" as tasks;
import "std.internal" as host;
import "std.net" as net;
import "std.text" as text;
import "std.container" as containers;

public struct Header {
	name: string;
	value: string;
}

public struct Request {
	method: string;
	url: string;
	headers: Header[];
	body: byte[];
}

public struct Response {
	status: int32;
	headers: Header[];
	body: byte[];
}

public struct Options {
	timeoutMs: int32;
	caFile: string;
}

public func available() -> bool { return host.httpAvailable(); }

public func async sendAsync(request: Request, options: Options) -> Response {
	if (len(request.headers) > 256) { throw "too many HTTP request headers"; }
	var fields = new string[](len(request.headers) * 2);
	foreach (entry, index : request.headers) {
		fields[index * 2] = entry.name;
		fields[index * 2 + 1] = entry.value;
	}
	var pending = host.httpRequest(request.method, request.url, fields, request.body, options.timeoutMs, options.caFile);
	defer { tasks.cancel(pending); }
	var status = 0;
	var headers: string[] = [];
	var body: byte[] = [];
	tuple(status, headers, body) = await pending;
	var mapped = new Header[](len(headers) / 2);
	for (var i = 0; i < len(mapped); i++) {
		mapped[i] = Header(headers[i * 2], headers[i * 2 + 1]);
	}
	return Response(status, mapped, body);
}

public func sendAsync(request: Request) -> task<Response> {
	return sendAsync(request, Options(5000, ""));
}

public func send(request: Request, options: Options) -> Response {
	var pending = sendAsync(request, options);
	defer { tasks.cancel(pending); }
	return await pending;
}

public func send(request: Request) -> Response { return send(request, Options(5000, "")); }

public func getAsync(url: string, options: Options) -> task<Response> {
	return sendAsync(Request("GET", url, [], []), options);
}

public func getAsync(url: string) -> task<Response> {
	return sendAsync(Request("GET", url, [], []));
}

public func get(url: string, options: Options) -> Response {
	return send(Request("GET", url, [], []), options);
}

public func get(url: string) -> Response { return get(url, Options(5000, "")); }

func asciiLower(text: string) -> string {
	var data = host.toBytes(text);
	foreach (unit, index : data) {
		if (unit >= 65 && unit <= 90) { data[index] = cast<byte>(cast<int32>(unit) + 32); }
	}
	return host.fromBytes(data);
}

func isToken(value: string) -> bool {
	var units = host.toBytes(value);
	if (len(units) == 0) { return false; }
	foreach (unit : units) {
		if ((unit >= 48 && unit <= 57) || (unit >= 65 && unit <= 90) || (unit >= 97 && unit <= 122)) { continue; }
		if (unit == 33 || (unit >= 35 && unit <= 39) || unit == 42 || unit == 43 || unit == 45 ||
			unit == 46 || unit == 94 || unit == 95 || unit == 96 || unit == 124 || unit == 126) { continue; }
		return false;
	}
	return true;
}

func validField(value: string) -> bool {
	foreach (unit : host.toBytes(value)) {
		if ((unit < 32 && unit != 9) || unit == 127) { return false; }
	}
	return true;
}

func parseHeader(line: string) -> Header {
	var separator = text.find(line, ":");
	if (separator <= 0 || !validField(line)) { throw "invalid HTTP header"; }
	var data = host.toBytes(line);
	var key = new byte[](separator);
	foreach (index : 0..len(key)) { key[index] = data[index]; }
	var value = new byte[](len(data) - separator - 1);
	foreach (index : 0..len(value)) { value[index] = data[separator + 1 + index]; }
	var name = host.fromBytes(key);
	if (!isToken(name)) { throw "invalid HTTP header name"; }
	return Header(name, text.trimAscii(host.fromBytes(value)));
}

func parseLength(value: string, radix: int64) -> int64 {
	var data = host.toBytes(value);
	if (len(data) == 0) { throw "empty HTTP body length"; }
	var length: int64 = 0;
	foreach (unit : data) {
		var code = cast<int64>(unit);
		var digit: int64 = -1;
		if (code >= 48 && code <= 57) { digit = code - 48; }
		else if (code >= 65 && code <= 70) { digit = code - 55; }
		else if (code >= 97 && code <= 102) { digit = code - 87; }
		if (digit < 0 || digit >= radix || length > (9223372036854775807 - digit) / radix) {
			throw "invalid HTTP body length";
		}
		length = length * radix + digit;
	}
	return length;
}

class SocketReader {
	var socket: net.TcpSocket;
	var data: byte[] = [];
	var offset: int32;

	construct(socket: net.TcpSocket) { this.socket = socket; }

	func async refill() {
		var receiving = this.socket.receiveAsync(8192);
		defer { tasks.cancel(receiving); }
		this.data = await receiving;
		this.offset = 0;
		if (len(this.data) == 0) { throw "incomplete HTTP message"; }
	}

	public func async line() -> string {
		var buffer = new byte[](8192);
		var size = 0;
		while (true) {
			if (this.offset == len(this.data)) { await this.refill(); }
			var unit = this.data[this.offset];
			this.offset++;
			if (unit == 10) {
				if (size == 0 || buffer[size - 1] != 13) { throw "invalid HTTP line ending"; }
				var result = new byte[](size - 1);
				foreach (index : 0..len(result)) { result[index] = buffer[index]; }
				return host.fromBytes(result);
			}
			if (size == len(buffer) || (size > 0 && buffer[size - 1] == 13)) { throw "invalid HTTP line"; }
			buffer[size] = unit;
			size++;
		}
		throw "invalid HTTP line";
	}

	public func async bytes(maximum: int32) -> byte[] {
		if (this.offset == len(this.data)) { await this.refill(); }
		var available = len(this.data) - this.offset;
		var result = new byte[](maximum < available ? maximum : available);
		foreach (index : 0..len(result)) { result[index] = this.data[this.offset + index]; }
		this.offset += len(result);
		return result;
	}
}

public class ServerRequest {
	var socket: net.TcpSocket;
	var input: SocketReader;
	var requestMethod: string;
	var requestTarget: string;
	var requestHeaders: Header[];
	var remaining: int64;
	var chunked: bool;
	var chunkEnded: bool;
	var bodyEnded: bool;
	var reading: bool;
	var responded: bool;
	var continuePending: bool;

	construct(socket: net.TcpSocket, input: SocketReader, method: string, target: string,
		headers: Header[], remaining: int64, chunked: bool, continuePending: bool) {
		this.socket = socket;
		this.input = input;
		this.requestMethod = method;
		this.requestTarget = target;
		this.requestHeaders = headers;
		this.remaining = remaining;
		this.chunked = chunked;
		this.continuePending = continuePending;
	}

	public func method() -> string { return this.requestMethod; }
	public func target() -> string { return this.requestTarget; }
	public func headers() -> Header[] {
		var result = new Header[](len(this.requestHeaders));
		foreach (field, index : this.requestHeaders) { result[index] = field; }
		return result;
	}
	public func header(name: string) -> string {
		var key = asciiLower(name);
		foreach (field : this.requestHeaders) {
			if (asciiLower(field.name) == key) { return field.value; }
		}
		return "";
	}

	func async nextChunk() {
		if (this.chunkEnded && await this.input.line() != "") { throw "invalid HTTP chunk terminator"; }
		var line = await this.input.line();
		if (!validField(line)) { throw "invalid HTTP chunk metadata"; }
		var sections = text.split(line, ";");
		if (len(sections) == 0) { throw "invalid HTTP chunk metadata"; }
		this.remaining = parseLength(text.trimAscii(sections[0]), 16);
		this.chunkEnded = true;
		if (this.remaining == 0) {
			var trailers = 0;
			while (true) {
				var trailer = await this.input.line();
				if (trailer == "") { break; }
				var field = parseHeader(trailer);
				var name = asciiLower(field.name);
				if (name == "content-length" || name == "transfer-encoding" || name == "host") {
					throw "invalid HTTP trailer";
				}
				trailers += len(host.toBytes(trailer)) + 2;
				if (trailers > 32768) { throw "HTTP trailer section is too large"; }
			}
			this.bodyEnded = true;
		}
	}

	public func async read(maximum: int32) -> byte[] {
		if (maximum <= 0 || maximum > 1048576) { throw "invalid HTTP read size"; }
		if (this.reading || this.responded) { throw "HTTP request cannot be read in its current state"; }
		this.reading = true;
		var success = false;
		defer {
			this.reading = false;
			if (!success) { this.socket.close(); }
		}
		if (this.continuePending) {
			this.continuePending = false;
			await sendBytes(this.socket, host.toBytes("HTTP/1.1 100 Continue\r\n\r\n"));
		}
		if (!this.bodyEnded && this.chunked && this.remaining == 0) { await this.nextChunk(); }
		var result: byte[] = [];
		if (this.remaining > 0) {
			var count = this.remaining < cast<int64>(maximum) ? cast<int32>(this.remaining) : maximum;
			result = await this.input.bytes(count);
			this.remaining -= cast<int64>(len(result));
		}
		success = true;
		return result;
	}

	public func async startResponse(status: int32, reason: string, headers: Header[], length: int64) -> ServerResponse {
		if (this.responded || this.reading) { throw "HTTP request cannot start a response in its current state"; }
		if (status < 200 || status > 599 || (length < -1) || !validField(reason)) {
			throw "invalid HTTP response metadata";
		}
		if (this.requestMethod == "CONNECT" && status < 300) { throw "HTTP tunnels are unsupported"; }
		var noContent = status == 204 || status == 205 || status == 304 || this.requestMethod == "HEAD";
		if (noContent && length != 0) { throw "HTTP response cannot contain a body"; }
		var head = $"HTTP/1.1 {status} {reason}\r\nConnection: close\r\n";
		if (length < 0) { head += "Transfer-Encoding: chunked\r\n"; }
		else if (status != 204 && status != 304) { head += $"Content-Length: {length}\r\n"; }
		foreach (field : headers) {
			var name = asciiLower(field.name);
			if (!isToken(field.name) || !validField(field.value) || name == "content-length" ||
				name == "transfer-encoding" || name == "connection" || name == "upgrade") {
				throw "invalid HTTP response header";
			}
			head += field.name + ": " + field.value + "\r\n";
			if (len(host.toBytes(head)) > 32768) { throw "HTTP response headers are too large"; }
		}
		this.responded = true;
		var sent = false;
		defer { if (!sent) { this.socket.close(); } }
		await sendBytes(this.socket, host.toBytes(head + "\r\n"));
		sent = true;
		return ServerResponse(this.socket, length);
	}

	public func close() { this.socket.close(); }
}

func async sendBytes(socket: net.TcpSocket, data: byte[]) {
	var sending = socket.sendAllAsync(data);
	defer { tasks.cancel(sending); }
	await sending;
}

func hexSize(size: int32) -> string {
	var digits = host.toBytes("0123456789abcdef");
	var result = "";
	while (size > 0) {
		result = host.fromBytes([digits[size % 16]]) + result;
		size /= 16;
	}
	return result;
}

public class ServerResponse {
	var socket: net.TcpSocket;
	var remaining: int64;
	var busy: bool;
	var finished: bool;

	construct(socket: net.TcpSocket, length: int64) { this.socket = socket; this.remaining = length; }

	public func async write(data: byte[]) {
		if (this.finished || this.busy) { throw "HTTP response cannot be written in its current state"; }
		var count = len(data);
		if (count == 0) { return; }
		var chunked = this.remaining < 0;
		if (!chunked && cast<int64>(count) > this.remaining) { throw "HTTP response body exceeds its declared length"; }
		this.busy = true;
		var success = false;
		defer {
			this.busy = false;
			if (!success) { this.close(); }
		}
		if (chunked) { await sendBytes(this.socket, host.toBytes(hexSize(count) + "\r\n")); }
		await sendBytes(this.socket, data);
		if (chunked) { await sendBytes(this.socket, host.toBytes("\r\n")); }
		else { this.remaining -= cast<int64>(count); }
		success = true;
	}

	public func async finish() {
		if (this.finished || this.busy) { throw "HTTP response cannot finish in its current state"; }
		defer { this.close(); }
		this.busy = true;
		if (this.remaining > 0) { throw "HTTP response body is shorter than its declared length"; }
		if (this.remaining < 0) { await sendBytes(this.socket, host.toBytes("0\r\n\r\n")); }
	}

	public func close() {
		this.finished = true;
		this.socket.close();
	}
}

func async readRequest(socket: net.TcpSocket) -> ServerRequest {
	var input = SocketReader(socket);
	var line = await input.line();
	var parts = text.split(line, " ");
	if (len(parts) != 3 || !isToken(parts[0]) || parts[1] == "" || parts[2] != "HTTP/1.1") {
		throw "invalid HTTP/1.1 request line";
	}
	foreach (unit : host.toBytes(parts[1])) {
		if (unit < 33 || unit > 126) { throw "invalid HTTP request target"; }
	}
	var headers = containers.List<Header>();
	var size = 0;
	var length: int64 = -1;
	var chunked = false;
	var foundHost = false;
	var continuePending = false;
	while (true) {
		line = await input.line();
		if (line == "") { break; }
		size += len(host.toBytes(line)) + 2;
		if (size > 32768 || headers.length() == 128) { throw "HTTP request headers are too large"; }
		var field = parseHeader(line);
		var name = asciiLower(field.name);
		if (name == "host") {
			if (foundHost || field.value == "") { throw "invalid HTTP Host header"; }
			foreach (unit : host.toBytes(field.value)) {
				if (unit <= 32 || unit >= 127 || unit == 44) { throw "invalid HTTP Host header"; }
			}
			foundHost = true;
		}
		if (name == "content-length") {
			if (length >= 0 || chunked) { throw "ambiguous HTTP body framing"; }
			length = parseLength(field.value, 10);
		}
		if (name == "transfer-encoding") {
			if (length >= 0 || chunked || asciiLower(field.value) != "chunked") { throw "invalid HTTP transfer coding"; }
			chunked = true;
		}
		if (name == "expect") {
			if (continuePending || asciiLower(field.value) != "100-continue") { throw "unsupported HTTP expectation"; }
			continuePending = true;
		}
		headers.push(field);
	}
	if (!foundHost) { throw "missing HTTP Host header"; }
	return ServerRequest(socket, input, parts[0], parts[1], headers.toArray(),
		length < 0 ? 0 : length, chunked, continuePending && (chunked || length > 0));
}

public class Server {
	var listener: net.TcpSocket;

	construct(listener: net.TcpSocket) { this.listener = listener; }

	public func port() -> int32 { return this.listener.localPort(); }

	public func async accept(timeoutMs: int32) -> ServerRequest {
		var accepting = this.listener.acceptAsync();
		defer { tasks.cancel(accepting); }
		var socket = await accepting;
		var transferred = false;
		defer { if (!transferred) { socket.close(); } }
		socket.setTimeout(timeoutMs);
		try {
			var request = await readRequest(socket);
			transferred = true;
			return request;
		} catch (error: string) {
			var status = error == "unsupported HTTP expectation" ? "417 Expectation Failed" : "400 Bad Request";
			try {
				await sendBytes(socket, host.toBytes("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"));
			} catch (ignored: string) {}
			throw error;
		}
	}

	public func close() { this.listener.close(); }
}

public func listen(address: string, port: int32) -> Server {
	return Server(net.listen(address, port));
}
