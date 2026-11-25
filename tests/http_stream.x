import "std.http" as http;
import "std.net" as net;
import "std.encoding" as encoding;
import "std.text" as text;

func async relay(server: http.Server, length: int64) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	if (request.method() != "POST" || request.target() != "/relay?data=yes" || request.header("X-Stream") != "upload") {
		return 1;
	}
	var total: int64 = 0;
	while (true) {
		var chunk = await request.read(49152);
		if (len(chunk) == 0) { break; }
		if (chunk[0] != 42 || chunk[len(chunk) - 1] != 42) { return 2; }
		total += cast<int64>(len(chunk));
	}
	var response = await request.startResponse(201, "Created", [http.Header("X-Stream", "download")], length);
	var block = new byte[](65536);
	block[0] = 7;
	block[65535] = 9;
	foreach (part : 0..17) { await response.write(block); }
	await response.finish();
	return total == 1114112 ? 42 : 3;
}

func async exchange(server: http.Server, requestLength: int64, replyLength: int64) -> int32 {
	var service = relay(server, replyLength);
	var url = $"http://127.0.0.1:{server.port()}/relay?data=yes";
	var request = await http.openStream("POST", url, [http.Header("X-Stream", "upload")], requestLength);
	defer { request.close(); }
	var block = new byte[](65536);
	foreach (index : 0..len(block)) { block[index] = 42; }
	foreach (part : 0..17) { await request.write(block); }
	var response = await request.finish();
	defer { response.close(); }
	request.close();
	var headers = response.headers();
	if (response.status() != 201 || headers[2].name != "x-stream" || headers[2].value != "download") { return 4; }
	var downloaded = 0;
	while (true) {
		var chunk = await response.read(6917);
		if (len(chunk) == 0) { break; }
		var offset = downloaded % 65536;
		if (chunk[0] != (offset == 0 ? 7 : (offset == 65535 ? 9 : 0))) { return 5; }
		var boundary = 65535 - offset;
		if (boundary < len(chunk) && chunk[boundary] != 9) { return 5; }
		if (boundary + 1 < len(chunk) && chunk[boundary + 1] != 7) { return 5; }
		downloaded += len(chunk);
	}
	return downloaded == 1114112 && await service == 42 ? 42 : 6;
}

func async rawReply(listener: net.TcpSocket, message: string) {
	var socket = await listener.acceptAsync();
	defer { socket.close(); }
	socket.setTimeout(5000);
	var head = "";
	while (!text.endsWith(head, "\r\n\r\n")) {
		var data = await socket.receiveAsync(8192);
		if (len(data) == 0) { throw "missing request"; }
		head += encoding.decodeUtf8(data);
	}
	await socket.sendAllAsync(encoding.bytes(message));
}

func async main() -> int32 {
	var server = http.listen("127.0.0.1", 0);
	defer { server.close(); }
	var fixed = await exchange(server, -1, 1114112);
	if (fixed != 42) { return fixed; }
	var chunked = await exchange(server, 1114112, -1);
	if (chunked != 42) { return chunked; }
	var raw = net.listen("127.0.0.1", 0);
	defer { raw.close(); }
	raw.setTimeout(5000);
	var url = $"http://127.0.0.1:{raw.localPort()}/";
	var other = rawReply(raw, "HTTP/1.1 103 Early Hints\r\nLink: </style.css>\r\n\r\nHTTP/1.0 200 OK\r\n\r\ntail");
	var first = await http.openStream("GET", url, [], 0);
	defer { first.close(); }
	var response = await first.finish();
	defer { response.close(); }
	var tail = "";
	while (true) {
		var bytes = await response.read(2);
		if (len(bytes) == 0) { break; }
		tail += encoding.decodeUtf8(bytes);
	}
	if (response.status() != 200 || tail != "tail") { return 7; }
	await other;
	var truncated = rawReply(raw, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nx");
	var second = await http.openStream("GET", url, [], 0);
	defer { second.close(); }
	var shortReply = await second.finish();
	defer { shortReply.close(); }
	if (encoding.decodeUtf8(await shortReply.read(2)) != "x") { return 8; }
	try { await shortReply.read(1); return 9; }
	catch (error: string) { if (error != "incomplete HTTP message") { return 10; } }
	await truncated;
	var bad = rawReply(raw, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n");
	var third = await http.openStream("GET", url, [], 0);
	defer { third.close(); }
	try { await third.finish(); return 11; }
	catch (error: string) { if (error != "invalid HTTP response transfer coding") { return 12; } }
	await bad;
	return 42;
}
