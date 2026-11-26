import "std.http" as http;
import "std.fs" as fs;
import "std.os" as os;
import "std.encoding" as encoding;

func async serve() -> int32 {
	var server = http.listen("127.0.0.1", 0);
	defer { server.close(); }
	fs.writeText("port", $"{server.port()}\n");
	var request = await server.accept(5000);
	var ws = await request.upgradeWebSocket("", true);
	defer { ws.abort(); }
	if (!ws.compressionEnabled()) { return 1; }
	var count = 0;
	foreach (fragment : ws.receiveFragments()) {
		if (fragment.opcode != 2 || len(fragment.data) > 65536) { return 2; }
		foreach (value : fragment.data) { if (value != 42) { return 3; } }
		count += len(fragment.data);
	}
	if (count != 131072) { return 4; }
	foreach (index : 0..2) {
		var message = await ws.receive();
		if (message.opcode != 1 || encoding.decodeUtf8(message.data) != "Hello") { return 5; }
	}
	var reply = new byte[](131072);
	reply[0] = 7;
	reply[131071] = 19;
	await ws.sendBinary(reply);
	try { await ws.receive(); return 6; }
	catch (error: string) { if (error != "invalid WebSocket compressed message") { return 7; } }
	return 42;
}

func async main() -> int32 {
	var port = os.getEnv("XLANG_WEBSOCKET_PORT");
	if (port == "server") { return await serve(); }
	var url = $"ws://127.0.0.1:{port}/";
	var ws = await http.connectWebSocket(url, "", [], http.Options(5000, ""), true);
	defer { ws.abort(); }
	if (!ws.compressionEnabled()) { return 8; }
	var message = await ws.receive();
	if (message.opcode != 1 || len(message.data) != 12000) { return 9; }
	await ws.sendBinary(message.data);
	var plain = await http.connectWebSocket(url, "", [], http.Options(5000, ""), true);
	defer { plain.abort(); }
	if (plain.compressionEnabled()) { return 10; }
	try { await http.connectWebSocket(url); return 11; }
	catch (error: string) { if (error != "unexpected WebSocket extension") { return 12; } }
	return 42;
}
