import "std.encoding" as encoding;
import "std.http" as http;
import "std.io" as io;
import "std.json" as json;
import "std.net" as net;
import "std.text" as text;

func async serveOnce(listener: net.TcpSocket) {
	var peer = await listener.acceptAsync();
	defer { peer.close(); }
	var request = "";
	var received = 0;
	while (!text.contains(request, "\r\n\r\n")) {
		var chunk = await peer.receiveAsync(512);
		if (len(chunk) == 0) { throw "incomplete HTTP request"; }
		received += len(chunk);
		if (received > 4096) { throw "HTTP request is too large"; }
		request += encoding.decodeUtf8(chunk);
	}
	if (!text.startsWith(request, "GET /status ")) { throw "unexpected HTTP request"; }
	var body = encoding.encodeUtf8('{"status":"ready"}');
	var headers = $"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n";
	await peer.sendAllAsync(encoding.encodeUtf8(headers));
	await peer.sendAllAsync(body);
}

func async main() {
	if (!http.available()) {
		io.println("HTTP backend unavailable");
		return;
	}
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var server = serveOnce(listener);
	var response = await http.getAsync($"http://127.0.0.1:{listener.localPort()}/status");
	await server;
	var payload = json.parse(encoding.decodeUtf8(response.body));
	io.println($"HTTP {response.status}: {payload.get("status").asString()}");
}
