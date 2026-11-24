import "std.async" as tasks;
import "std.internal" as host;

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
