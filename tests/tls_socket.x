import "std.net" as net;
import "std.os" as os;
import "std.encoding" as encoding;
import "std.text" as text;
import "std.async" as tasks;
import "std.http" as http;

func port() -> int32 {
	var value = 0;
	foreach (unit : encoding.bytes(os.getEnv("XLANG_TLS_TEST_PORT"))) {
		value = value * 10 + cast<int32>(unit) - 48;
	}
	return value;
}

func async main() -> int32 {
	if (!net.tlsAvailable()) { return 1; }
	var address = port();
	var socket = await net.connectTlsAsync("localhost", address, 5000, "ca.pem");
	defer { socket.close(); }
	var supplied: byte[] = [0, 255, 42, 13, 10];
	var read = socket.receiveAsync(5);
	await socket.sendAllAsync(supplied);
	var received = await read;
	var count = 0;
	while (true) {
		foreach (unit : received) {
			if (count == len(supplied) || unit != supplied[count]) { return 2; }
			count++;
		}
		if (count == len(supplied)) { break; }
		received = await socket.receiveAsync(5 - count);
		if (len(received) == 0) { return 3; }
	}
	socket.setTimeout(15);
	try { await socket.receiveAsync(1); return 4; }
	catch (error: string) { if (error != "TLS receive timed out") { return 5; } }
	socket.setTimeout(5000);
	var cancelled = socket.receiveAsync(1);
	if (!tasks.cancel(cancelled)) { return 6; }
	try { await cancelled; return 7; }
	catch (error: string) { if (error != "task cancelled") { return 8; } }
	var closing = socket.receiveAsync(1);
	socket.close();
	try { await closing; return 9; }
	catch (error: string) { if (error != "TLS socket is closed") { return 10; } }
	try { await net.connectTlsAsync("localhost", address); return 11; }
	catch (error: string) { if (!text.startsWith(error, "TLS connection failed:")) { return 12; } }
	try { await net.connectTlsAsync("127.0.0.1", address, 5000, "ca.pem"); return 13; }
	catch (error: string) { if (!text.startsWith(error, "TLS connection failed:")) { return 14; } }
	var wsAddress = os.getEnv("XLANG_WSS_TEST_PORT");
	var ws = await http.connectWebSocket($"wss://localhost:{wsAddress}/secure", "", [], http.Options(5000, "ca.pem"));
	defer { ws.abort(); }
	var message = await ws.receive();
	if (message.opcode != 1 || encoding.decodeUtf8(message.data) != "secure") { return 15; }
	return 42;
}
