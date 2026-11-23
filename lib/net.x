import "std.internal" as host;

public class TcpSocket {
	var handle: int32;

	private construct(handle: int32) { this.handle = handle; }

	public func static listen(address: string, port: int32) -> TcpSocket {
		return TcpSocket(host.tcpListen(address, port));
	}
	public func static connect(address: string, port: int32, timeoutMs: int32) -> TcpSocket {
		return TcpSocket(host.tcpConnect(address, port, timeoutMs));
	}
	public func accept() -> TcpSocket {
		return TcpSocket(host.tcpAccept(this.handle));
	}
	public func localPort() -> int32 { return host.tcpPort(this.handle); }
	public func setTimeout(milliseconds: int32) { host.tcpTimeout(this.handle, milliseconds); }
	public func sendAll(data: byte[]) { host.tcpSend(this.handle, data); }
	public func receive(maximum: int32) -> byte[] { return host.tcpReceive(this.handle, maximum); }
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
