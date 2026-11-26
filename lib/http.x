import "std.async" as tasks;
import "std.internal" as host;
import "std.net" as net;
import "std.encoding" as encoding;
import "std.sync" as sync;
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

public class StreamRequest {
	var fields: string[];
	var payload: byte[];
	var sender: func(int32, Header[], byte[]) -> task<void>;

	construct(fields: string[], body: byte[], sender: func(int32, Header[], byte[]) -> task<void>) {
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
	public func headers() -> Header[] {
		var count = 0;
		for (var i = 0; i < len(this.fields); i += 2) {
			if (!text.startsWith(this.fields[i], ":")) { count++; }
		}
		var result = new Header[](count);
		var next = 0;
		for (var i = 0; i < len(this.fields); i += 2) {
			if (!text.startsWith(this.fields[i], ":")) {
				result[next] = Header(this.fields[i], this.fields[i + 1]);
				next++;
			}
		}
		return result;
	}
	public func respond(status: int32, headers: Header[], body: byte[]) -> task<void> {
		return this.sender(status, headers, body);
	}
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
	var socket: net.ByteStream;
	var data: byte[] = [];
	var offset: int32;

	construct(socket: net.ByteStream) { this.socket = socket; }

	func async refill() {
		var receiving = this.socket.receiveAsync(8192);
		defer { tasks.cancel(receiving); }
		this.data = await receiving;
		this.offset = 0;
	}

	public func async line() -> string {
		var buffer = new byte[](8192);
		var size = 0;
		while (true) {
			if (this.offset == len(this.data)) { await this.refill(); }
			if (len(this.data) == 0) { throw "incomplete HTTP message"; }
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

	public func async bytes(maximum: int32, eofAllowed: bool) -> byte[] {
		if (this.offset == len(this.data)) { await this.refill(); }
		if (!eofAllowed && len(this.data) == 0) { throw "incomplete HTTP message"; }
		var available = len(this.data) - this.offset;
		var count = maximum < available ? maximum : available;
		if (this.offset == 0 && count == available) {
			var result = this.data;
			this.data = [];
			return result;
		}
		var result = host.sliceBytes(this.data, this.offset, this.offset + count);
		this.offset += len(result);
		return result;
	}

	public func bytes(maximum: int32) -> task<byte[]> { return this.bytes(maximum, false); }
	public func async hasData() -> bool {
		if (this.offset == len(this.data)) { await this.refill(); }
		return this.offset < len(this.data);
	}
}

class BodyReader {
	var input: SocketReader;
	var remaining: int64;
	var chunked: bool;
	var untilEof: bool;
	var chunkEnded: bool;
	var bodyEnded: bool;

	construct(input: SocketReader, length: int64) {
		this.input = input;
		this.chunked = length == -1;
		this.untilEof = length == -2;
		this.remaining = length < 0 ? 0 : length;
	}

	public func finished() -> bool {
		return this.bodyEnded || (!this.chunked && !this.untilEof && this.remaining == 0);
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
		if (this.finished()) { return []; }
		if (this.untilEof) {
			var part = await this.input.bytes(maximum, true);
			this.bodyEnded = len(part) == 0;
			return part;
		}
		if (this.chunked && this.remaining == 0) { await this.nextChunk(); }
		if (this.bodyEnded) { return []; }
		var count = this.remaining < cast<int64>(maximum) ? cast<int32>(this.remaining) : maximum;
		var part = await this.input.bytes(count);
		this.remaining -= cast<int64>(len(part));
		return part;
	}
}

class ExchangeState {
	var completed: bool;
	var detached: bool;
	public func release(upgraded: bool) {
		this.completed = true;
		this.detached = upgraded;
	}
	public func finished() -> bool { return this.completed; }
	public func upgraded() -> bool { return this.detached; }
}

public class ServerRequest {
	var socket: net.ByteStream;
	var input: SocketReader;
	var requestMethod: string;
	var requestTarget: string;
	var requestHeaders: Header[];
	var body: BodyReader;
	var exchange: ExchangeState;
	var persistent: bool;
	var chunked: bool;
	var reading: bool;
	var responded: bool;
	var continuePending: bool;

	construct(socket: net.ByteStream, input: SocketReader, method: string, target: string,
		headers: Header[], remaining: int64, chunked: bool, continuePending: bool, exchange: ExchangeState, persistent: bool) {
		this.socket = socket;
		this.input = input;
		this.requestMethod = method;
		this.requestTarget = target;
		this.requestHeaders = headers;
		this.body = BodyReader(input, chunked ? -1 : remaining);
		this.exchange = exchange;
		this.persistent = persistent;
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
		var result = await this.body.read(maximum);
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
		var reuse = this.persistent && this.body.finished();
		var head = $"HTTP/1.1 {status} {reason}\r\n";
		head += reuse ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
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
		return ServerResponse(this.socket, length, this.exchange, reuse);
	}

	public func async upgradeWebSocket(subprotocol: string) -> WebSocket {
		return await this.upgradeWebSocket(subprotocol, false);
	}

	public func async upgradeWebSocket(subprotocol: string, compression: bool) -> WebSocket {
		if (this.responded || this.reading || this.requestMethod != "GET" ||
			this.chunked || !this.body.finished()) { throw "invalid WebSocket upgrade request"; }
		var key = "";
		var version = "";
		var requested = subprotocol == "";
		var upgrading = false;
		var websocket = false;
		var compressed = false;
		foreach (field : this.requestHeaders) {
			var name = asciiLower(field.name);
			if (name == "sec-websocket-key") {
				if (key != "" || field.value == "") { throw "invalid WebSocket key"; }
				key = field.value;
			} else if (name == "sec-websocket-version") {
				if (version != "" || field.value == "") { throw "invalid WebSocket version"; }
				version = field.value;
			} else if (name == "connection") {
				if (hasToken(field.value, "upgrade", true)) { upgrading = true; }
			} else if (name == "upgrade") {
				if (hasToken(field.value, "websocket", true)) { websocket = true; }
			} else if (name == "sec-websocket-protocol") {
				if (hasToken(field.value, subprotocol, false)) { requested = true; }
			} else if (name == "sec-websocket-extensions" && compression) {
				foreach (offer : text.split(field.value, ",")) {
					if (acceptsWebSocketDeflate(offer, false)) { compressed = true; }
				}
			}
		}
		if (!upgrading || !websocket || version != "13") { throw "unsupported WebSocket upgrade"; }
		if (subprotocol != "" && (!isToken(subprotocol) || !requested)) { throw "WebSocket subprotocol was not requested"; }
		var accepted = websocketAccept(key);
		var headers = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
			"Sec-WebSocket-Accept: " + accepted + "\r\n";
		if (subprotocol != "") { headers += "Sec-WebSocket-Protocol: " + subprotocol + "\r\n"; }
		if (compressed) { headers += webSocketDeflateHeader(); }
		this.responded = true;
		defer { if (!this.exchange.upgraded()) { this.socket.close(); } }
		await sendBytes(this.socket, host.toBytes(headers + "\r\n"));
		var connection = WebSocket(this.socket, this.input, subprotocol, false, compressed);
		this.exchange.release(true);
		return connection;
	}

	public func close() { if (!this.exchange.finished()) { this.socket.close(); } }
}

func async sendBytes(socket: net.ByteStream, data: byte[]) {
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

func async writeBody(socket: net.ByteStream, data: byte[], chunked: bool) {
	if (chunked) { await sendBytes(socket, host.toBytes(hexSize(len(data)) + "\r\n")); }
	await sendBytes(socket, data);
	if (chunked) { await sendBytes(socket, host.toBytes("\r\n")); }
}

public class ServerResponse {
	var socket: net.ByteStream;
	var remaining: int64;
	var exchange: ExchangeState;
	var persistent: bool;
	var busy: bool;
	var finished: bool;

	construct(socket: net.ByteStream, length: int64, exchange: ExchangeState, persistent: bool) {
		this.socket = socket;
		this.remaining = length;
		this.exchange = exchange;
		this.persistent = persistent;
	}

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
		await writeBody(this.socket, data, chunked);
		if (!chunked) { this.remaining -= cast<int64>(count); }
		success = true;
	}

	public func async finish() {
		if (this.finished || this.busy) { throw "HTTP response cannot finish in its current state"; }
		this.busy = true;
		defer { if (!this.finished) { this.close(); } }
		if (this.remaining > 0) { throw "HTTP response body is shorter than its declared length"; }
		if (this.remaining < 0) { await sendBytes(this.socket, host.toBytes("0\r\n\r\n")); }
		this.finished = true;
		this.exchange.release(false);
		if (!this.persistent) { this.socket.close(); }
	}

	public func close() {
		if (this.finished) { return; }
		this.finished = true;
		this.socket.close();
	}
}

func async readRequest(socket: net.ByteStream, input: SocketReader, exchange: ExchangeState, persistent: bool) -> ServerRequest {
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
		if (name == "connection" && hasToken(field.value, "close", true)) { persistent = false; }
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
		length < 0 ? 0 : length, chunked, continuePending && (chunked || length > 0), exchange, persistent);
}

func async checkedRequest(socket: net.ByteStream, input: SocketReader, exchange: ExchangeState, persistent: bool) -> ServerRequest {
	try { return await readRequest(socket, input, exchange, persistent); }
	catch (error: string) {
		var status = error == "unsupported HTTP expectation" ? "417 Expectation Failed" : "400 Bad Request";
		try {
			await sendBytes(socket, host.toBytes("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"));
		} catch (ignored: string) {}
		throw error;
	}
}

public class ServerConnection {
	var socket: net.ByteStream;
	var input: SocketReader;
	var exchange: ExchangeState;
	var reading: bool;

	construct(socket: net.ByteStream) {
		this.socket = socket;
		this.input = SocketReader(socket);
	}

	public func async nextRequest() -> ServerRequest {
		if (this.reading) { throw "another HTTP request is pending"; }
		if (this.socket.closed() || (this.exchange != null && this.exchange.upgraded())) { return null; }
		if (this.exchange != null && !this.exchange.finished()) { throw "previous HTTP response is unfinished"; }
		this.reading = true;
		var received = false;
		defer {
			this.reading = false;
			if (!received) { this.close(); }
		}
		if (!(await this.input.hasData())) { return null; }
		var exchange = ExchangeState();
		var request = await checkedRequest(this.socket, this.input, exchange, true);
		this.exchange = exchange;
		received = true;
		return request;
	}

	public func close() {
		if (this.exchange == null || !this.exchange.upgraded()) { this.socket.close(); }
	}
}

public class Server {
	var listener: net.StreamListener;

	construct(listener: net.StreamListener) { this.listener = listener; }

	public func port() -> int32 { return this.listener.localPort(); }

	public func async accept(timeoutMs: int32) -> ServerRequest {
		var pending = this.listener.acceptStream(timeoutMs);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
			}
		}
		var socket = await pending;
		var request = await checkedRequest(socket, SocketReader(socket), ExchangeState(), false);
		transferred = true;
		return request;
	}

	public func async acceptConnection(timeoutMs: int32) -> ServerConnection {
		var pending = this.listener.acceptStream(timeoutMs);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
			}
		}
		var result = ServerConnection(await pending);
		transferred = true;
		return result;
	}

	public func close() { this.listener.close(); }
}

public func listen(address: string, port: int32) -> Server {
	return Server(net.listen(address, port));
}

public func listenTls(address: string, port: int32, certificateFile: string, keyFile: string) -> Server {
	return Server(net.listenTls(address, port, certificateFile, keyFile));
}

func rotateLeft(word: uint64, count: int32) -> uint64 {
	var shift = cast<uint64>(count);
	return ((word << shift) | (word >> (32 - shift))) & 4294967295;
}

var const base64Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

func base64(data: byte[]) -> string {
	var alphabet = host.toBytes(base64Alphabet);
	var groups = (len(data) + 2) / 3;
	var output = new byte[](groups * 4);
	foreach (index : 0..groups) {
		var offset = index * 3;
		var remaining = len(data) - offset;
		var first = cast<int32>(data[offset]);
		var second = remaining >= 2 ? cast<int32>(data[offset + 1]) : 0;
		var third = remaining >= 3 ? cast<int32>(data[offset + 2]) : 0;
		output[index * 4] = alphabet[first >> 2];
		output[index * 4 + 1] = alphabet[((first & 3) << 4) | (second >> 4)];
		output[index * 4 + 2] = remaining >= 2 ? alphabet[((second & 15) << 2) | (third >> 6)] : cast<byte>(61);
		output[index * 4 + 3] = remaining >= 3 ? alphabet[third & 63] : cast<byte>(61);
	}
	return host.fromBytes(output);
}

func websocketAccept(key: string) -> string {
	var alphabet = host.toBytes(base64Alphabet);
	var encoded = host.toBytes(key);
	if (len(encoded) != 24 || encoded[22] != 61 || encoded[23] != 61) { throw "invalid WebSocket key"; }
	foreach (index : 0..22) {
		var found = -1;
		foreach (unit, position : alphabet) {
			if (unit == encoded[index]) { found = position; break; }
		}
		if (found < 0 || (index == 21 && found % 16 != 0)) { throw "invalid WebSocket key"; }
	}
	// The WebSocket handshake uses SHA-1 over exactly sixty ASCII bytes.
	var data = new byte[](128);
	var seed = host.toBytes(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
	foreach (unit, index : seed) { data[index] = unit; }
	data[60] = 128;
	data[126] = 1;
	data[127] = 224;
	var state: uint64[] = [1732584193, 4023233417, 2562383102, 271733878, 3285377520];
	var words = new uint64[](80);
	foreach (block : 0..2) {
		foreach (index : 0..16) {
			var offset = block * 64 + index * 4;
			words[index] = (cast<uint64>(data[offset]) << 24) | (cast<uint64>(data[offset + 1]) << 16) |
				(cast<uint64>(data[offset + 2]) << 8) | cast<uint64>(data[offset + 3]);
		}
		foreach (index : 16..80) {
			words[index] = rotateLeft(words[index - 3] ^ words[index - 8] ^ words[index - 14] ^ words[index - 16], 1);
		}
		var a = state[0];
		var b = state[1];
		var c = state[2];
		var d = state[3];
		var e = state[4];
		foreach (index : 0..80) {
			var f = b ^ c ^ d;
			var k: uint64 = 1859775393;
			if (index < 20) {
				f = (b & c) | ((~b) & d);
				k = 1518500249;
			} else if (index >= 60) {
				k = 3395469782;
			} else if (index >= 40) {
				f = (b & c) | (b & d) | (c & d);
				k = 2400959708;
			}
			var next = (rotateLeft(a, 5) + f + e + k + words[index]) & 4294967295;
			e = d;
			d = c;
			c = rotateLeft(b, 30);
			b = a;
			a = next;
		}
		state[0] = (state[0] + a) & 4294967295;
		state[1] = (state[1] + b) & 4294967295;
		state[2] = (state[2] + c) & 4294967295;
		state[3] = (state[3] + d) & 4294967295;
		state[4] = (state[4] + e) & 4294967295;
	}
	var digest = new byte[](20);
	foreach (index : 0..20) {
		var shift = 24 - index % 4 * 8;
		var octet = (state[index / 4] >> cast<uint64>(shift)) & 255;
		digest[index] = cast<byte>(octet);
	}
	return base64(digest);
}

func hasToken(value: string, token: string, ignoreCase: bool) -> bool {
	foreach (item : text.split(value, ",")) {
		var candidate = text.trimAscii(item);
		if ((ignoreCase ? asciiLower(candidate) : candidate) == token) { return true; }
	}
	return false;
}

func webSocketDeflateHeader() -> string {
	return "Sec-WebSocket-Extensions: permessage-deflate; server_no_context_takeover; client_no_context_takeover\r\n";
}

func acceptsWebSocketDeflate(value: string, reply: bool) -> bool {
	var parameters = text.split(value, ";");
	if (text.trimAscii(parameters[0]) != "permessage-deflate") { return false; }
	var serverReset = false;
	var clientReset = false;
	var windowHint = false;
	foreach (index : 1..len(parameters)) {
		var parameter = text.trimAscii(parameters[index]);
		if (parameter == "server_no_context_takeover" && !serverReset) { serverReset = true; }
		else if (parameter == "client_no_context_takeover" && !clientReset) { clientReset = true; }
		else if (!reply && !windowHint) {
			var parts = text.split(parameter, "=");
			if (len(parts) > 2 || text.trimAscii(parts[0]) != "client_max_window_bits") { return false; }
			if (len(parts) == 2) {
				var bits = text.trimAscii(parts[1]);
				var valid = false;
				foreach (size : 8..16) { if (bits == $"{size}" || bits == $"\"{size}\"") { valid = true; } }
				if (!valid) { return false; }
			}
			windowHint = true;
		} else { return false; }
	}
	return !reply || (serverReset && clientReset);
}

func async readExactly(input: SocketReader, size: int32) -> byte[] {
	var result = new byte[](size);
	var offset = 0;
	while (offset < size) {
		var part = await input.bytes(size - offset);
		host.copyBytes(result, offset, part);
		offset += len(part);
	}
	return result;
}

struct WebSocketFrame { opcode: int32; finalFrame: bool; compressed: bool; size: uint64; mask: byte[]; }

func async readWebSocketFrameHeader(input: SocketReader, masked: bool, compression: bool) -> WebSocketFrame {
	var first = await readExactly(input, 2);
	var flags = cast<int32>(first[0]);
	var length = cast<int32>(first[1]);
	var opcode = flags & 15;
	var finalFrame = (flags & 128) != 0;
	var compressed = (flags & 64) != 0;
	if ((flags & 48) != 0 || (compressed && (!compression || opcode == 0 || opcode >= 8)) ||
		((length & 128) != 0) != masked || (opcode > 2 && opcode < 8) || opcode > 10) {
		throw "invalid WebSocket frame";
	}
	length &= 127;
	if (opcode >= 8 && (!finalFrame || length > 125)) { throw "invalid WebSocket control frame"; }
	var size = cast<uint64>(length);
	if (length >= 126) {
		var width = length == 126 ? 2 : 8;
		var extended = await readExactly(input, width);
		if (width == 8 && extended[0] >= 128) { throw "invalid WebSocket frame length"; }
		size = 0;
		foreach (unit : extended) {
			size = size * 256 + cast<uint64>(unit);
		}
		if (size < (width == 2 ? cast<uint64>(126) : cast<uint64>(65536))) { throw "invalid WebSocket frame length"; }
	}
	var mask: byte[] = [];
	if (masked) { mask = await readExactly(input, 4); }
	return WebSocketFrame(opcode, finalFrame, compressed, size, mask);
}

func closeCodeAllowed(code: int32) -> bool {
	return (code >= 3000 && code <= 4999) ||
		(code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006);
}

func closeCode(data: byte[]) -> int32 {
	if (len(data) == 0) { return 1005; }
	if (len(data) == 1) { throw "invalid WebSocket close frame"; }
	var code = cast<int32>(data[0]) * 256 + cast<int32>(data[1]);
	if (!closeCodeAllowed(code)) { throw "invalid WebSocket close status"; }
	var reason = new byte[](len(data) - 2);
	foreach (index : 0..len(reason)) { reason[index] = data[index + 2]; }
	if (!encoding.isUtf8(reason)) { throw "invalid WebSocket close reason"; }
	return code;
}

public struct WebSocketMessage { opcode: int32; data: byte[]; }
public struct WebSocketFragment { opcode: int32; data: byte[]; finalFragment: bool; }

class WebSocketReadState {
	public var opcode: int32 = 0;
	public var unread: uint64 = 0;
	public var frameFinal: bool = false;
	public var mask: byte[] = [];
	public var maskPhase: int32 = 0;
	public var inflater: int32 = 0;
	public var finalInput: bool = false;
	var remaining: int32 = 0;
	var low: int32 = 128;
	var high: int32 = 191;

	public func accept(data: byte[], finalFragment: bool) {
		foreach (unit : data) {
			var octet = cast<int32>(unit);
			if (this.remaining != 0) {
				if (octet < this.low || octet > this.high) { throw "invalid WebSocket message UTF-8"; }
				this.remaining--;
				this.low = 128;
				this.high = 191;
			} else if (octet >= 128) {
				if (octet >= 194 && octet <= 223) { this.remaining = 1; }
				else if (octet >= 224 && octet <= 239) {
					this.remaining = 2;
					if (octet == 224) { this.low = 160; }
					if (octet == 237) { this.high = 159; }
				} else if (octet >= 240 && octet <= 244) {
					this.remaining = 3;
					if (octet == 240) { this.low = 144; }
					if (octet == 244) { this.high = 143; }
				} else { throw "invalid WebSocket message UTF-8"; }
			}
		}
		if (finalFragment && this.remaining != 0) { throw "invalid WebSocket message UTF-8"; }
	}
}

func async generator webSocketFragments(lock: sync.Mutex, next: func(WebSocketReadState) -> task<WebSocketFragment>,
	abort: func()) -> WebSocketFragment {
	if (!lock.tryAcquire()) { throw "another WebSocket read is pending"; }
	defer { lock.release(); }
	var complete = false;
	defer { if (!complete) { abort(); } }
	var state = WebSocketReadState();
	defer { if (state.inflater != 0) { host.wsInflateClose(state.inflater); } }
	while (true) {
		var fragment = await next(state);
		complete = fragment.finalFragment;
		yield fragment;
		if (complete) { return; }
	}
}

func frameByte(value: int32) -> byte { return cast<byte>(value); }

public class WebSocket {
	var socket: net.ByteStream;
	var input: SocketReader;
	var protocol: string;
	var client: bool;
	var compressed: bool;
	var readLock: sync.Mutex = sync.Mutex();
	var writeLock: sync.Mutex = sync.Mutex();
	var dataLock: sync.Mutex = sync.Mutex();
	var closing: bool;

	construct(socket: net.ByteStream, input: SocketReader, protocol: string, client: bool, compressed: bool) {
		this.socket = socket;
		this.input = input;
		this.protocol = protocol;
		this.client = client;
		this.compressed = compressed;
	}

	public func subprotocol() -> string { return this.protocol; }
	public func compressionEnabled() -> bool { return this.compressed; }

	func async writeFrame(opcode: int32, data: byte[], finalFrame: bool, compressed: bool) {
		while (!this.writeLock.tryAcquire()) { await tasks.sleep(1); }
		defer { this.writeLock.release(); }
		if (this.socket.closed() || (this.closing && opcode < 8)) { throw "WebSocket is closed"; }
		var start = frameByte((finalFrame ? 128 : 0) | (compressed ? 64 : 0) | opcode);
		var size = len(data);
		if (size > 1048576) { throw "WebSocket frame exceeds the byte array size limit"; }
		var prefix: byte[] = [];
		if (size <= 125) { prefix = [start, cast<byte>(size)]; }
		else if (size <= 65535) { prefix = [start, 126, frameByte(size >> 8), frameByte(size & 255)]; }
		else {
			prefix = [start, 127, 0, 0, 0, 0, 0, frameByte(size >> 16), frameByte((size >> 8) & 255), frameByte(size & 255)];
		}
		var complete = false;
		defer { if (!complete) { this.abort(); } }
		if (this.client) {
			var key = host.randomBytes(4);
			prefix[1] = frameByte(cast<int32>(prefix[1]) | 128);
			await sendBytes(this.socket, prefix);
			await sendBytes(this.socket, key);
			for (var offset = 0; offset < size;) {
				var left = size - offset;
				var part = new byte[](left < 8192 ? left : 8192);
				foreach (index : 0..len(part)) {
					part[index] = frameByte(cast<int32>(data[offset + index]) ^ cast<int32>(key[(offset + index) % 4]));
				}
				await sendBytes(this.socket, part);
				offset += len(part);
			}
		} else {
			await sendBytes(this.socket, prefix);
			await sendBytes(this.socket, data);
		}
		complete = true;
	}

	func frame(opcode: int32, data: byte[]) -> task<void> { return this.writeFrame(opcode, data, true, false); }

	func async sendData(opcode: int32, data: byte[]) {
		while (!this.dataLock.tryAcquire()) { await tasks.sleep(1); }
		defer { this.dataLock.release(); }
		if (this.compressed) {
			var encoded = host.wsDeflate(data);
			if (len(encoded) != 0) { await this.writeFrame(opcode, encoded, true, true); return; }
		}
		await this.frame(opcode, data);
	}

	public func sendText(value: string) -> task<void> { return this.sendData(1, encoding.encodeUtf8(value)); }
	public func sendBinary(data: byte[]) -> task<void> { return this.sendData(2, data); }

	public func async sendBinaryStream(parts: generator<byte[]>) {
		while (!this.dataLock.tryAcquire()) { await tasks.sleep(1); }
		defer { this.dataLock.release(); }
		var opcode = 2;
		var complete = false;
		defer { if (!complete && opcode == 0) { this.abort(); } }
		foreach (part : parts) {
			await this.writeFrame(opcode, part, false, false);
			opcode = 0;
		}
		await this.frame(opcode, []);
		complete = true;
	}

	public func receiveFragments() -> generator<WebSocketFragment> {
		var connection = this;
		return webSocketFragments(this.readLock,
			func([connection], state: WebSocketReadState) -> task<WebSocketFragment> {
				return connection.readFragment(state);
			}, func([connection]) { connection.abort(); });
	}

	func async readFragment(state: WebSocketReadState) -> WebSocketFragment {
		try {
			while (true) {
				if (state.inflater != 0 && host.wsInflatePending(state.inflater)) {
					var decoded = host.wsInflatePull(state.inflater);
					var last = state.finalInput && !host.wsInflatePending(state.inflater);
					if (len(decoded) != 0 || last) { return this.fragment(state, decoded, last); }
					if (host.wsInflatePending(state.inflater)) { continue; }
				}
				if (state.unread == 0) {
					var frame = await readWebSocketFrameHeader(this.input, !this.client, this.compressed);
					if (frame.opcode >= 8) {
						var payload = await readExactly(this.input, cast<int32>(frame.size));
						if (len(frame.mask) != 0) { host.maskBytes(payload, frame.mask, 0); }
						if (frame.opcode == 8) {
							closeCode(payload);
							if (!this.closing) {
								this.closing = true;
								await this.frame(8, payload);
							}
							this.abort();
							return WebSocketFragment(8, payload, true);
						}
						if (frame.opcode == 9) { await this.frame(10, payload); }
						continue;
					}
					if (frame.opcode == 0 ? state.opcode == 0 : state.opcode != 0) { throw "invalid WebSocket fragmentation"; }
					if (frame.opcode != 0) { state.opcode = frame.opcode; }
					if (frame.compressed) { state.inflater = host.wsInflateOpen(); }
					state.unread = frame.size;
					state.frameFinal = frame.finalFrame;
					state.mask = frame.mask;
					state.maskPhase = 0;
				}
				var data = await this.readPayloadChunk(state);
				var last = state.frameFinal && state.unread == 0;
				if (state.inflater == 0) { return this.fragment(state, data, last); }
				state.finalInput = last;
				host.wsInflateFeed(state.inflater, data, last);
			}
		} catch (error: string) {
			if (!this.closing) {
				var status: byte[] = [];
				if (text.endsWith(error, "size limit")) { status = [3, 241]; }
				else if (error == "invalid WebSocket close reason" || error == "invalid WebSocket message UTF-8") { status = [3, 239]; }
				else if (text.startsWith(error, "invalid WebSocket")) { status = [3, 234]; }
				if (len(status) != 0) {
					try { await this.frame(8, status); } catch (ignored: string) {}
				}
			}
			throw error;
		}
		throw "WebSocket read ended without a fragment";
	}

	func async readPayloadChunk(state: WebSocketReadState) -> byte[] {
		var size = state.unread > 65536 ? 65536 : cast<int32>(state.unread);
		var payload = await readExactly(this.input, size);
		if (len(state.mask) != 0) {
			host.maskBytes(payload, state.mask, state.maskPhase);
			state.maskPhase = (state.maskPhase + size) % 4;
		}
		state.unread -= cast<uint64>(size);
		return payload;
	}

	func fragment(state: WebSocketReadState, payload: byte[], last: bool) -> WebSocketFragment {
		if (state.opcode == 1) { state.accept(payload, last); }
		return WebSocketFragment(state.opcode, payload, last);
	}

	public func async receive() -> WebSocketMessage {
		var data: byte[] = [];
		var used = 0;
		var opcode = 0;
		foreach (fragment : this.receiveFragments()) {
			if (fragment.opcode == 8) { return WebSocketMessage(8, fragment.data); }
			opcode = fragment.opcode;
			if (used == 0 && fragment.finalFragment) { return WebSocketMessage(opcode, fragment.data); }
			var size = used + len(fragment.data);
			if (size > 1048576) {
				try { await this.frame(8, [3, 241]); } catch (ignored: string) {}
				this.abort();
				throw "WebSocket message exceeds the byte array size limit";
			}
			if (size > len(data)) {
				var capacity = len(data) * 2;
				if (capacity > 1048576) { capacity = 1048576; }
				var resized = new byte[](capacity < size ? size : capacity);
				host.copyBytes(resized, 0, data);
				data = resized;
			}
			host.copyBytes(data, used, fragment.data);
			used = size;
		}
		if (used == len(data)) { return WebSocketMessage(opcode, data); }
		var result = host.sliceBytes(data, 0, used);
		return WebSocketMessage(opcode, result);
	}

	public func async close(code: int32, reason: string) {
		if (this.socket.closed() || this.closing) { return; }
		if (!closeCodeAllowed(code)) { throw "invalid WebSocket close status"; }
		var textBytes = encoding.encodeUtf8(reason);
		if (len(textBytes) > 123) { throw "WebSocket close reason is too long"; }
		var data = new byte[](len(textBytes) + 2);
		data[0] = frameByte(code >> 8);
		data[1] = frameByte(code & 255);
		foreach (unit, index : textBytes) { data[index + 2] = unit; }
		this.closing = true;
		await this.frame(8, data);
	}

	public func abort() {
		this.closing = true;
		this.socket.close();
	}
}

struct ConnectionTarget {
	scheme: string;
	authority: string;
	hostname: string;
	port: int32;
	resource: string;
}

func byteText(data: byte[], first: int32, last: int32) -> string {
	return host.fromBytes(host.sliceBytes(data, first, last));
}

func parseTarget(url: string) -> ConnectionTarget {
	var data = host.toBytes(url);
	if (len(data) > 8192) { throw "invalid network URL"; }
	foreach (unit : data) {
		if (unit < 33 || unit >= 127 || unit == 92 || unit == 35) { throw "invalid network URL"; }
	}
	var separator = text.find(url, "://");
	if (separator < 1) { throw "network URL requires a scheme"; }
	var scheme = asciiLower(byteText(data, 0, separator));
	if (scheme != "http" && scheme != "https" && scheme != "ws" && scheme != "wss") {
		throw "invalid network URL scheme";
	}
	var start = separator + 3;
	var end = start;
	while (end < len(data) && data[end] != 47 && data[end] != 63) { end++; }
	if (end <= start) { throw "network URL requires a host"; }
	var authority = byteText(data, start, end);
	var hostname = "";
	var portStart = end;
	if (data[start] == 91) {
		var bracket = start + 1;
		while (bracket < end && data[bracket] != 93) { bracket++; }
		if (bracket == end || bracket == start + 1) { throw "invalid IPv6 address in network URL"; }
		hostname = byteText(data, start + 1, bracket);
		portStart = bracket + 1;
	} else {
		while (start < portStart && data[start] != 58) {
			var unit = data[start];
			if (!((unit >= 48 && unit <= 57) || (unit >= 65 && unit <= 90) ||
				(unit >= 97 && unit <= 122) || unit == 45 || unit == 46 || unit == 95)) {
				throw "invalid hostname in network URL";
			}
			start++;
		}
		hostname = byteText(data, separator + 3, start);
		portStart = start;
	}
	if (hostname == "") { throw "network URL requires a host"; }
	var port = (scheme == "https" || scheme == "wss") ? 443 : 80;
	if (portStart != end) {
		if (data[portStart] != 58) { throw "invalid port in network URL"; }
		var explicitPort = parseLength(byteText(data, portStart + 1, end), 10);
		if (explicitPort < 1 || explicitPort > 65535) { throw "invalid port in network URL"; }
		port = cast<int32>(explicitPort);
	}
	var resource = "/";
	if (end < len(data)) {
		resource = byteText(data, end, len(data));
		if (data[end] == 63) { resource = "/" + resource; }
	}
	return ConnectionTarget(scheme, authority, hostname, port, resource);
}

func async connectTransport(target: ConnectionTarget, options: Options) -> net.ByteStream {
	if (options.timeoutMs < 1 || options.timeoutMs > 60000) { throw "network timeout must be 1 to 60000 milliseconds"; }
	if (target.scheme == "https" || target.scheme == "wss") {
		var pending = net.connectTlsAsync(target.hostname, target.port, options.timeoutMs, options.caFile);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
			}
		}
		var socket = await pending;
		transferred = true;
		return socket;
	}
	var pending = net.connectAsync(target.hostname, target.port, options.timeoutMs);
	var transferred = false;
	defer {
		if (!transferred && !tasks.cancel(pending)) {
			try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
		}
	}
	var socket = await pending;
	socket.setTimeout(options.timeoutMs);
	transferred = true;
	return socket;
}

struct ResponseHead {
	version: string;
	status: int32;
	headers: Header[];
}

func async readResponseHead(input: SocketReader) -> ResponseHead {
	var line = await input.line();
	var bytes = host.toBytes(line);
	if (len(bytes) < 12 || bytes[8] != 32 || (len(bytes) > 12 && bytes[12] != 32) || !validField(line)) {
		throw "invalid HTTP response status line";
	}
	var version = byteText(bytes, 0, 8);
	if (version != "HTTP/1.1" && version != "HTTP/1.0") { throw "unsupported HTTP response version"; }
	var code = parseLength(byteText(bytes, 9, 12), 10);
	if (code < 100 || code > 599) { throw "invalid HTTP response status"; }
	var fields = containers.List<Header>();
	var size = 0;
	while (true) {
		line = await input.line();
		if (line == "") { break; }
		size += len(host.toBytes(line)) + 2;
		if (size > 32768 || fields.length() == 128) { throw "HTTP response headers are too large"; }
		fields.push(parseHeader(line));
	}
	return ResponseHead(version, cast<int32>(code), fields.toArray());
}

struct WebSocketUpgrade { protocol: string; compressed: bool; }

func websocketUpgrade(reply: ResponseHead, expected: string, requested: string, compression: bool) -> WebSocketUpgrade {
	if (reply.version != "HTTP/1.1" || reply.status != 101) { throw "WebSocket server rejected the upgrade"; }
	var accepted = false;
	var connection = false;
	var upgrade = false;
	var protocol = "";
	var compressed = false;
	foreach (field : reply.headers) {
		var name = asciiLower(field.name);
		if (name == "sec-websocket-accept") {
			if (accepted || field.value != expected) { throw "invalid WebSocket accept header"; }
			accepted = true;
		} else if (name == "connection") {
			if (hasToken(field.value, "upgrade", true)) { connection = true; }
		} else if (name == "upgrade") {
			if (hasToken(field.value, "websocket", true)) { upgrade = true; }
		} else if (name == "sec-websocket-protocol") {
			if (protocol != "" || requested == "" || field.value != requested) { throw "unexpected WebSocket subprotocol"; }
			protocol = field.value;
		} else if (name == "sec-websocket-extensions") {
			if (!compression || compressed || !acceptsWebSocketDeflate(field.value, true)) {
				throw "unexpected WebSocket extension";
			}
			compressed = true;
		}
	}
	if (!accepted || !connection || !upgrade) { throw "incomplete WebSocket upgrade response"; }
	return WebSocketUpgrade(protocol, compressed);
}

public func connectWebSocket(url: string, protocol: string, headers: Header[], options: Options) -> task<WebSocket> {
	return connectWebSocket(url, protocol, headers, options, false);
}

public func async connectWebSocket(url: string, protocol: string, headers: Header[], options: Options, compression: bool) -> WebSocket {
	var target = parseTarget(url);
	if (target.scheme != "ws" && target.scheme != "wss") { throw "WebSocket URL must use ws or wss"; }
	if (protocol != "" && !isToken(protocol)) { throw "invalid WebSocket subprotocol"; }
	var key = base64(host.randomBytes(16));
	var request = "GET " + target.resource + " HTTP/1.1\r\nHost: " + target.authority +
		"\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key + "\r\n";
	if (protocol != "") { request += "Sec-WebSocket-Protocol: " + protocol + "\r\n"; }
	if (compression) { request += webSocketDeflateHeader(); }
	foreach (field : headers) {
		var name = asciiLower(field.name);
		if (!isToken(field.name) || !validField(field.value) || name == "host" || name == "upgrade" ||
			name == "connection" || name == "content-length" || name == "transfer-encoding" ||
			name == "expect" || text.startsWith(name, "sec-websocket-")) {
			throw "invalid WebSocket request header";
		}
		request += field.name + ": " + field.value + "\r\n";
		if (len(host.toBytes(request)) > 32768) { throw "WebSocket request headers are too large"; }
	}
	var pending = connectTransport(target, options);
	var connected = false;
	defer {
		if (!connected && !tasks.cancel(pending)) {
			try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
		}
	}
	var socket = await pending;
	await sendBytes(socket, host.toBytes(request + "\r\n"));
	var input = SocketReader(socket);
	var selected = websocketUpgrade(await readResponseHead(input), websocketAccept(key), protocol, compression);
	var result = WebSocket(socket, input, selected.protocol, true, selected.compressed);
	connected = true;
	return result;
}

public func connectWebSocket(url: string, protocol: string) -> task<WebSocket> {
	return connectWebSocket(url, protocol, [], Options(5000, ""));
}

public func connectWebSocket(url: string) -> task<WebSocket> { return connectWebSocket(url, ""); }

func responseLength(head: ResponseHead, requestMethod: string) -> int64 {
	if (requestMethod == "HEAD" || head.status == 204 || head.status == 304) { return 0; }
	var framing: int64 = -2;
	foreach (field : head.headers) {
		var name = asciiLower(field.name);
		if (name == "content-length") {
			if (framing != -2) { throw "ambiguous HTTP response body framing"; }
			framing = parseLength(field.value, 10);
		} else if (name == "transfer-encoding") {
			if (framing != -2 || head.version != "HTTP/1.1" || asciiLower(field.value) != "chunked") {
				throw "invalid HTTP response transfer coding";
			}
			framing = -1;
		}
	}
	return framing;
}

public class ClientResponseStream {
	var socket: net.ByteStream;
	var response: ResponseHead;
	var body: BodyReader;
	var reading: bool;

	construct(socket: net.ByteStream, response: ResponseHead, body: BodyReader) {
		this.socket = socket;
		this.response = response;
		this.body = body;
		if (body.finished()) { socket.close(); }
	}

	public func status() -> int32 { return this.response.status; }
	public func headers() -> Header[] {
		var result = new Header[](len(this.response.headers));
		foreach (field, index : this.response.headers) { result[index] = Header(asciiLower(field.name), field.value); }
		return result;
	}

	public func async read(maximum: int32) -> byte[] {
		if (maximum <= 0 || maximum > 1048576) { throw "invalid HTTP read size"; }
		if (this.reading) { throw "another HTTP response read is pending"; }
		if (this.body.finished()) { return []; }
		if (this.socket.closed()) { throw "HTTP response stream is closed"; }
		this.reading = true;
		var success = false;
		defer {
			this.reading = false;
			if (!success || this.body.finished()) { this.socket.close(); }
		}
		var result = await this.body.read(maximum);
		success = true;
		return result;
	}

	public func close() { this.socket.close(); }
}

public class ClientRequestStream {
	var socket: net.ByteStream;
	var requestMethod: string;
	var remaining: int64;
	var busy: bool;
	var released: bool;

	construct(socket: net.ByteStream, method: string, length: int64) {
		this.socket = socket;
		this.requestMethod = method;
		this.remaining = length;
	}

	public func async write(data: byte[]) {
		if (this.busy || this.released || this.socket.closed()) { throw "HTTP request stream is unavailable"; }
		var count = len(data);
		if (count == 0) { return; }
		var chunked = this.remaining < 0;
		if (!chunked && cast<int64>(count) > this.remaining) { throw "HTTP request body exceeds its declared length"; }
		this.busy = true;
		var success = false;
		defer {
			this.busy = false;
			if (!success) { this.close(); }
		}
		await writeBody(this.socket, data, chunked);
		if (!chunked) { this.remaining -= cast<int64>(count); }
		success = true;
	}

	public func async finish() -> ClientResponseStream {
		if (this.busy || this.released || this.socket.closed()) { throw "HTTP request stream is unavailable"; }
		this.busy = true;
		defer {
			this.busy = false;
			if (!this.released) { this.close(); }
		}
		if (this.remaining > 0) { throw "HTTP request body is shorter than its declared length"; }
		if (this.remaining < 0) { await sendBytes(this.socket, host.toBytes("0\r\n\r\n")); }

		var input = SocketReader(this.socket);
		var head = await readResponseHead(input);
		var interim = 0;
		while (head.status < 200) {
			if (head.status == 101) { throw "unexpected HTTP protocol upgrade"; }
			interim++;
			if (interim > 16) { throw "too many informational HTTP responses"; }
			head = await readResponseHead(input);
		}
		var reader = BodyReader(input, responseLength(head, this.requestMethod));
		var result = ClientResponseStream(this.socket, head, reader);
		this.released = true;
		return result;
	}

	public func close() { if (!this.released) { this.socket.close(); } }
}

public func async openStream(method: string, url: string, headers: Header[], length: int64, options: Options) -> ClientRequestStream {
	if (!isToken(method) || method == "CONNECT" || length < -1 || len(headers) > 128) {
		throw "invalid HTTP request metadata";
	}
	var target = parseTarget(url);
	if (target.scheme != "http" && target.scheme != "https") { throw "HTTP URL must use http or https"; }
	var head = method + " " + target.resource + " HTTP/1.1\r\nHost: " + target.authority + "\r\nConnection: close\r\n";
	if (length < 0) { head += "Transfer-Encoding: chunked\r\n"; }
	else { head += $"Content-Length: {length}\r\n"; }
	foreach (field : headers) {
		var name = asciiLower(field.name);
		if (!isToken(field.name) || !validField(field.value) || name == "host" || name == "connection" ||
			name == "content-length" || name == "transfer-encoding" || name == "expect" || name == "upgrade") {
			throw "invalid streaming HTTP request header";
		}
		head += field.name + ": " + field.value + "\r\n";
		if (len(host.toBytes(head)) > 32768) { throw "HTTP request headers are too large"; }
	}
	var pending = connectTransport(target, options);
	var released = false;
	defer {
		if (!released && !tasks.cancel(pending)) {
			try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
		}
	}
	var socket = await pending;
	await sendBytes(socket, host.toBytes(head + "\r\n"));
	var result = ClientRequestStream(socket, method, length);
	released = true;
	return result;
}

public func openStream(method: string, url: string, headers: Header[], length: int64) -> task<ClientRequestStream> {
	return openStream(method, url, headers, length, Options(5000, ""));
}
