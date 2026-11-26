import "std.net" as net;
import "std.http" as http;
import "std.fs" as fs;
import "std.encoding" as encoding;
import "std.async" as tasks;
import "std.text" as text;

func async raw(listener: net.TlsServerSocket) -> int32 {
	try { await listener.acceptAsync(5000); return 1; }
	catch (error: string) { if (!text.startsWith(error, "TLS handshake failed")) { return 2; } }
	try { await listener.acceptAsync(5000); return 12; }
	catch (error: string) { if (!text.startsWith(error, "TLS handshake failed")) { return 13; } }
	var legacy = await listener.acceptAsync(5000);
	defer { legacy.close(); }
	if (legacy.applicationProtocol() != "") { return 17; }
	await legacy.sendAllAsync([7]);
	legacy.close();
	var socket = await listener.acceptAsync(5000);
	defer { socket.close(); }
	if (socket.applicationProtocol() != "wire-primary") { return 14; }
	var request = socket.receiveAsync(3);
	await socket.sendAllAsync([0, 255, 42]);
	var total = 0;
	var bytes = await request;
	while (len(bytes) != 0) {
		foreach (unit : bytes) { total += cast<int32>(unit); }
		if (total == 42) { break; }
		bytes = await socket.receiveAsync(3);
	}
	if (total != 42) { return 3; }
	await socket.sendAllAsync([42]);
	var cancelled = socket.receiveAsync(1);
	if (!tasks.cancel(cancelled) || !socket.closed()) { return 4; }
	try { await cancelled; return 5; }
	catch (error: string) { return error == "task cancelled" ? 42 : 6; }
}

func async serve(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	if (request.target() != "/secure?protocol=https") { return 7; }
	var response = await request.startResponse(200, "OK", [], -1);
	await response.write(encoding.bytes("encrypted"));
	await response.write(encoding.bytes(" stream"));
	await response.finish();
	var upgrade = await server.accept(5000);
	defer { upgrade.close(); }
	var socket = await upgrade.upgradeWebSocket("");
	defer { socket.abort(); }
	await socket.sendText("secure");
	var closing = await socket.receive();
	return closing.opcode == 8 ? 42 : 8;
}

func async main() -> int32 {
	if (!net.tlsServerAvailable()) { return 9; }
	try { net.listenTls("127.0.0.1", 0, "cert.pem", "missing.pem"); return 10; }
	catch (error: string) { if (!text.startsWith(error, "cannot load matching TLS server private key")) { return 11; } }
	try { net.listenTls("127.0.0.1", 0, "cert.pem", "key.pem", [""]); return 15; }
	catch (error: string) { if (error != "invalid TLS application protocol list") { return 16; } }
	var listener = net.listenTls("127.0.0.1", 0, "cert.pem", "key.pem", ["wire-primary", "wire-backup"]);
	defer { listener.close(); }
	var server = http.listenTls("127.0.0.1", 0, "cert.pem", "key.pem");
	defer { server.close(); }
	fs.writeText("ports", $"{listener.localPort()} {server.port()}\n");
	var echo = raw(listener);
	var web = serve(server);
	var result = await echo;
	return result == 42 ? await web : result;
}
