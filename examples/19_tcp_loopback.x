import "std.encoding" as encoding;
import "std.io" as io;
import "std.net" as net;

func async receiveFrame(socket: net.TcpSocket, length: int32) -> byte[] {
	var frame = new byte[](length);
	var received = 0;
	while (received < length) {
		var chunk = await socket.receiveAsync(length - received);
		if (len(chunk) == 0) {
			throw "connection closed before the complete frame arrived";
		}
		foreach (value, index : chunk) {
			frame[received + index] = value;
		}
		received += len(chunk);
	}
	return frame;
}

func async serve(listener: net.TcpSocket) {
	var peer = await listener.acceptAsync();
	defer { peer.close(); }
	var request = encoding.decodeUtf8(await receiveFrame(peer, 4));
	if (request != "ping") {
		throw "unexpected message";
	}
	await peer.sendAllAsync(encoding.encodeUtf8("pong"));
}

func async main() {
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var server = serve(listener);
	var client = await net.connectAsync("127.0.0.1", listener.localPort());
	defer { client.close(); }
	await client.sendAllAsync(encoding.encodeUtf8("ping"));
	var response = encoding.decodeUtf8(await receiveFrame(client, 4));
	await server;
	io.println($"Server replied: {response}");
}
