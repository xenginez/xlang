import "std.internal" as host;
import "std.async" as tasks;

public struct Endpoint {
	address: string;
	port: int32;
}

public struct Datagram {
	data: byte[];
	peer: Endpoint;
}

public interface ByteStream {
	func receiveAsync(maximum: int32) -> task<byte[]>;
	func sendAllAsync(data: byte[]) -> task<void>;
	func closed() -> bool;
	func close();
}

public interface StreamListener {
	func localPort() -> int32;
	func async acceptStream(timeoutMs: int32) -> ByteStream;
	func close();
}

public func resolve(hostname: string) -> string[] { return host.netResolve(hostname); }
public func resolveAsync(hostname: string) -> task<string[]> { return host.netResolveAsync(hostname, 5000); }
public func resolveAsync(hostname: string, timeoutMs: int32) -> task<string[]> {
	return host.netResolveAsync(hostname, timeoutMs);
}

func async wrapSocket(start: func() -> task<int32>, wrap: func(int32) -> TcpSocket) -> TcpSocket {
	var pending = start();
	var transferred = false;
	defer {
		if (!transferred && !tasks.cancel(pending)) {
			try { host.tcpClose(await pending); } catch (error: string) {}
		}
	}
	var socket = wrap(await pending);
	transferred = true;
	return socket;
}

func datagramFrom(packet: (byte[], string, int32)) -> Datagram {
	var data: byte[] = [];
	var address = "";
	var port = 0;
	tuple(data, address, port) = packet;
	return Datagram(data, Endpoint(address, port));
}

func async receiveDatagram(handle: int32) -> Datagram {
	var pending = host.udpReceiveAsync(handle);
	defer { tasks.cancel(pending); }
	return datagramFrom(await pending);
}

public class TcpSocket : ByteStream, StreamListener {
	var handle: int32;

	private construct(handle: int32) { this.handle = handle; }

	public func static listen(address: string, port: int32) -> TcpSocket {
		return TcpSocket(host.tcpListen(address, port));
	}
	public func static connect(address: string, port: int32, timeoutMs: int32) -> TcpSocket {
		return TcpSocket(host.tcpConnect(address, port, timeoutMs));
	}
	public func static connectAsync(address: string, port: int32, timeoutMs: int32) -> task<TcpSocket> {
		return wrapSocket(func([address, port, timeoutMs]) -> task<int32> {
			return host.tcpConnectAsync(address, port, timeoutMs);
		}, func(handle: int32) -> TcpSocket { return TcpSocket(handle); });
	}
	public func accept() -> TcpSocket {
		return TcpSocket(host.tcpAccept(this.handle));
	}
	public func acceptAsync() -> task<TcpSocket> {
		var listener = this.handle;
		return wrapSocket(func([listener]) -> task<int32> { return host.tcpAcceptAsync(listener); },
			func(handle: int32) -> TcpSocket { return TcpSocket(handle); });
	}
	public func async acceptStream(timeoutMs: int32) -> ByteStream {
		var pending = this.acceptAsync();
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { var abandoned = await pending; abandoned.close(); } catch (ignored: string) {}
			}
		}
		var socket = await pending;
		socket.setTimeout(timeoutMs);
		transferred = true;
		return socket;
	}
	public func localPort() -> int32 { return host.tcpPort(this.handle); }
	public func setTimeout(milliseconds: int32) { host.tcpTimeout(this.handle, milliseconds); }
	public func sendAll(data: byte[]) { host.tcpSend(this.handle, data); }
	public func sendAllAsync(data: byte[]) -> task<void> { return host.tcpSendAsync(this.handle, data); }
	public func shutdownWrite() { host.tcpShutdownWrite(this.handle); }
	public func receive(maximum: int32) -> byte[] { return host.tcpReceive(this.handle, maximum); }
	public func receiveAsync(maximum: int32) -> task<byte[]> { return host.tcpReceiveAsync(this.handle, maximum); }
	public func receiveExactly(length: int32) -> byte[] {
		if (length < 0 || length > 1048576) { throw "invalid TCP receive size"; }
		var result = new byte[](length);
		var offset = 0;
		while (offset < length) {
			var remaining = length - offset;
			var part = this.receive(remaining > 8192 ? 8192 : remaining);
			if (len(part) == 0) { throw "TCP connection ended before the requested data arrived"; }
			foreach (value, index : part) { result[offset + index] = value; }
			offset += len(part);
		}
		return result;
	}
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		host.tcpClose(this.handle);
		this.handle = 0;
	}
}

public func listen(address: string, port: int32) -> TcpSocket { return TcpSocket.listen(address, port); }
public func connect(address: string, port: int32) -> TcpSocket { return TcpSocket.connect(address, port, 5000); }
public func connect(address: string, port: int32, timeoutMs: int32) -> TcpSocket {
	return TcpSocket.connect(address, port, timeoutMs);
}
public func connectAsync(address: string, port: int32) -> task<TcpSocket> {
	return TcpSocket.connectAsync(address, port, 5000);
}
public func connectAsync(address: string, port: int32, timeoutMs: int32) -> task<TcpSocket> {
	return TcpSocket.connectAsync(address, port, timeoutMs);
}

public class UdpSocket {
	var handle: int32;

	private construct(handle: int32) { this.handle = handle; }

	public func static bind(address: string, port: int32) -> UdpSocket {
		return UdpSocket(host.udpBind(address, port));
	}
	public func localPort() -> int32 { return host.tcpPort(this.handle); }
	public func setTimeout(milliseconds: int32) { host.tcpTimeout(this.handle, milliseconds); }
	public func sendTo(peer: Endpoint, data: byte[]) {
		host.udpSend(this.handle, peer.address, peer.port, data);
	}
	public func sendToAsync(peer: Endpoint, data: byte[]) -> task<void> {
		return host.udpSendAsync(this.handle, peer.address, peer.port, data);
	}
	public func receive() -> Datagram { return datagramFrom(host.udpReceive(this.handle)); }
	public func receiveAsync() -> task<Datagram> { return receiveDatagram(this.handle); }
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		host.tcpClose(this.handle);
		this.handle = 0;
	}
}

public func bindUdp(address: string, port: int32) -> UdpSocket { return UdpSocket.bind(address, port); }

public class TlsSocket : ByteStream {
	var handle: int32;
	var timeoutMs: int32;

	private construct(handle: int32, timeoutMs: int32) {
		this.handle = handle;
		this.timeoutMs = timeoutMs;
	}

	public func static async connect(hostname: string, port: int32, timeoutMs: int32, caFile: string) -> TlsSocket {
		var pending = host.tlsConnect(hostname, port, timeoutMs, caFile);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { host.tlsClose(await pending); } catch (error: string) {}
			}
		}
		var socket = TlsSocket(await pending, timeoutMs);
		transferred = true;
		return socket;
	}

	public func setTimeout(milliseconds: int32) {
		if (milliseconds < 1 || milliseconds > 60000) { throw "TLS timeout must be 1 to 60000 milliseconds"; }
		this.timeoutMs = milliseconds;
	}
	public func receiveAsync(maximum: int32) -> task<byte[]> {
		return host.tlsRead(this.handle, maximum, this.timeoutMs);
	}
	public func sendAllAsync(data: byte[]) -> task<void> {
		return host.tlsWrite(this.handle, data, this.timeoutMs);
	}
	public func receive(maximum: int32) -> byte[] { return await this.receiveAsync(maximum); }
	public func sendAll(data: byte[]) { await this.sendAllAsync(data); }
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		host.tlsClose(this.handle);
		this.handle = 0;
	}
}

public func tlsAvailable() -> bool { return host.httpAvailable(); }

public func connectTlsAsync(hostname: string, port: int32, timeoutMs: int32, caFile: string) -> task<TlsSocket> {
	return TlsSocket.connect(hostname, port, timeoutMs, caFile);
}

public func connectTlsAsync(hostname: string, port: int32) -> task<TlsSocket> {
	return connectTlsAsync(hostname, port, 5000, "");
}

public func connectTls(hostname: string, port: int32, timeoutMs: int32, caFile: string) -> TlsSocket {
	return await connectTlsAsync(hostname, port, timeoutMs, caFile);
}

public func connectTls(hostname: string, port: int32) -> TlsSocket {
	return await connectTlsAsync(hostname, port);
}

public class TlsServerSocket : ByteStream, StreamListener {
	var handle: int32;

	private construct(handle: int32) { this.handle = handle; }

	public func static listen(address: string, port: int32, certificateFile: string, keyFile: string) -> TlsServerSocket {
		return TlsServerSocket(host.tlsListen(address, port, certificateFile, keyFile));
	}

	public func static listen(address: string, port: int32, certificateFile: string, keyFile: string,
		protocols: string[]) -> TlsServerSocket {
		return TlsServerSocket(host.tlsListenProtocols(address, port, certificateFile, keyFile, protocols));
	}

	public func async acceptAsync(timeoutMs: int32) -> TlsServerSocket {
		var pending = host.tlsAccept(this.handle, timeoutMs);
		var transferred = false;
		defer {
			if (!transferred && !tasks.cancel(pending)) {
				try { host.tcpClose(await pending); } catch (ignored: string) {}
			}
		}
		var socket = TlsServerSocket(await pending);
		socket.setTimeout(timeoutMs);
		transferred = true;
		return socket;
	}

	public func async acceptStream(timeoutMs: int32) -> ByteStream {
		var pending = this.acceptAsync(timeoutMs);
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

	public func localPort() -> int32 { return host.tcpPort(this.handle); }
	public func setTimeout(milliseconds: int32) { host.tcpTimeout(this.handle, milliseconds); }
	public func receiveAsync(maximum: int32) -> task<byte[]> { return host.tlsServerRead(this.handle, maximum); }
	public func applicationProtocol() -> string { return host.tlsServerProtocol(this.handle); }
	public func sendAllAsync(data: byte[]) -> task<void> { return host.tlsServerWrite(this.handle, data); }
	public func closed() -> bool { return this.handle == 0 || !host.tlsServerOpen(this.handle); }
	public func close() {
		host.tcpClose(this.handle);
		this.handle = 0;
	}
}

public func tlsServerAvailable() -> bool { return host.tlsServerAvailable(); }

public func listenTls(address: string, port: int32, certificateFile: string, keyFile: string) -> TlsServerSocket {
	return TlsServerSocket.listen(address, port, certificateFile, keyFile);
}

public func listenTls(address: string, port: int32, certificateFile: string, keyFile: string,
	protocols: string[]) -> TlsServerSocket {
	return TlsServerSocket.listen(address, port, certificateFile, keyFile, protocols);
}
