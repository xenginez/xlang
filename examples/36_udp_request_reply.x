import "std.encoding" as encoding;
import "std.io" as io;
import "std.net" as net;

func async reply(socket: net.UdpSocket) {
	var packet = await socket.receiveAsync();
	if (encoding.decodeUtf8(packet.data) != "status?") { throw "unexpected UDP request"; }
	await socket.sendToAsync(packet.peer, encoding.encodeUtf8("ready"));
}

func async main() {
	var server = net.bindUdp("127.0.0.1", 0);
	defer { server.close(); }
	var client = net.bindUdp("127.0.0.1", 0);
	defer { client.close(); }
	var job = reply(server);
	var endpoint = net.Endpoint("127.0.0.1", server.localPort());
	await client.sendToAsync(endpoint, encoding.encodeUtf8("status?"));
	var packet = await client.receiveAsync();
	await job;
	if (packet.peer.port != endpoint.port) { throw "unexpected UDP sender"; }
	io.println("UDP reply: " + encoding.decodeUtf8(packet.data));
}
