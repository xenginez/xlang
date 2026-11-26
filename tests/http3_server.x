import "std.http" as http;
import "std.http3" as http3;
import "std.fs" as fs;
import "std.sync" as sync;

func async serveSlow(request: http3.Request, ready: sync.CountDownLatch) -> int32 {
	if (request.method() != "POST" || request.target() != "/upload" ||
		request.scheme() != "https" || request.authority() == "") { return 1; }
	var body = request.body();
	if (len(body) != 131072 || body[0] != 42 || body[131071] != 7 || request.header("x-upload") != "test") { return 2; }
	await sync.wait(ready);
	var reply = new byte[](196608);
	reply[0] = 19;
	reply[196607] = 23;
	await request.respond(201, [http.Header("X-Stream", "slow")], reply);
	return 42;
}

func async main() -> int32 {
	if (!http3.available()) { return 3; }
	var server = http3.listen("127.0.0.1", 0, "cert.pem", "key.pem");
	defer { server.close(); }
	try { await server.accept(0); return 4; }
	catch (error: string) { if (error != "HTTP/3 accept timed out") { return 5; } }
	fs.writeText("port", $"{server.port()}\n");
	var connection = await server.accept(10000);
	defer { connection.close(); }
	var first = await connection.accept();
	var second = await connection.accept();
	if (first == null || second == null) { return 6; }
	var slow = first.target() == "/fast" ? second : first;
	var fast = first.target() == "/fast" ? first : second;
	if (fast.target() != "/fast" || len(fast.body()) != 0) { return 7; }
	var ready = sync.CountDownLatch(1);
	var task = serveSlow(slow, ready);
	try { await fast.respond(200, [http.Header("Connection", "close")], []); return 8; }
	catch (error: string) { if (error != "invalid HTTP/3 response header") { return 9; } }
	await fast.respond(200, [http.Header("x-stream", "fast")], [42]);
	ready.countDown();
	if (await task != 42) { return 10; }
	var after = await connection.accept();
	if (after == null || after.target() != "/after-reset") { return 11; }
	await after.respond(204, [], []);
	return 42;
}
