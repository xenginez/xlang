import asyncio
import subprocess
import sys
from pathlib import Path

from aioquic.asyncio import QuicConnectionProtocol, connect
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import DataReceived, HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from aioquic.quic.events import ConnectionTerminated, StreamReset


class Client(QuicConnectionProtocol):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.http = H3Connection(self._quic)
        self.requests = {}

    async def request(self, path, body=None):
        stream = self._quic.get_next_available_stream_id()
        future = asyncio.get_running_loop().create_future()
        headers = [
            (b":method", b"POST" if body is not None else b"GET"),
            (b":scheme", b"https"),
            (b":authority", b"localhost"),
            (b":path", path),
        ]
        if body is not None:
            headers.extend([(b"x-upload", b"test"), (b"content-length", str(len(body)).encode())])
        self.requests[stream] = (future, {}, bytearray())
        self.http.send_headers(stream, headers, end_stream=body is None)
        if body is not None:
            self.http.send_data(stream, body, end_stream=True)
        self.transmit()
        return await asyncio.wait_for(future, 10)

    def quic_event_received(self, event):
        if isinstance(event, ConnectionTerminated):
            for future, _, _ in self.requests.values():
                if not future.done():
                    future.set_exception(RuntimeError(f"QUIC connection closed with {event.error_code:#x}"))
            self.requests.clear()
        if isinstance(event, StreamReset):
            request = self.requests.pop(event.stream_id, None)
            if request and not request[0].done():
                request[0].set_result(event.error_code)
        for message in self.http.handle_event(event):
            if not isinstance(message, (HeadersReceived, DataReceived)):
                continue
            request = self.requests.get(message.stream_id)
            if request is None:
                continue
            future, headers, body = request
            if isinstance(message, HeadersReceived):
                headers.update(message.headers)
            else:
                body.extend(message.data)
            if message.stream_ended:
                self.requests.pop(message.stream_id)
                if not future.done():
                    future.set_result((headers, bytes(body)))


async def exchange(port, certificate, server):
    configuration = QuicConfiguration(
        alpn_protocols=H3_ALPN, is_client=True, server_name="localhost", cafile=str(certificate),
        max_stream_data=16384,
    )
    async with connect("127.0.0.1", port, configuration=configuration, create_protocol=Client) as client:
        order = []

        async def request(path, body=None):
            result = await client.request(path, body)
            order.append(path)
            return result

        upload = bytes([42]) + bytes(131070) + bytes([7])
        (slow_headers, slow), (fast_headers, fast) = await asyncio.gather(
            request(b"/upload", upload), request(b"/fast"),
        )
        assert order == [b"/fast", b"/upload"]
        assert slow_headers[b":status"] == b"201" and slow_headers[b"x-stream"] == b"slow"
        assert slow == bytes([19]) + bytes(196606) + bytes([23])
        assert fast_headers[b":status"] == b"200" and fast == bytes([42])
        assert await client.request(b"/oversized", bytes(1048577)) == 0x107
        headers, body = await client.request(b"/after-reset")
        assert headers[b":status"] == b"204" and body == b""
        assert await asyncio.wait_for(server.wait(), 5) == 42


async def test():
    compiler, runtime, openssl = sys.argv[1:]
    fixture = Path(__file__).with_suffix(".x").resolve()
    work = Path("http3_server").resolve()
    work.mkdir(exist_ok=True)
    port_file = work / "port"
    port_file.unlink(missing_ok=True)
    subprocess.run([compiler, str(fixture), "-o", "server.xmod"], cwd=work, check=True, timeout=10)
    subprocess.run(
        [openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
         "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
         "-keyout", "key.pem", "-out", "cert.pem"],
        cwd=work, check=True, timeout=10, capture_output=True,
    )
    process = await asyncio.create_subprocess_exec(runtime, "run", "server.xmod", cwd=work)
    try:
        for _ in range(500):
            if process.returncode is not None:
                raise RuntimeError(f"HTTP/3 server exited with {process.returncode}")
            if port_file.exists():
                content = port_file.read_text()
                if content.endswith("\n"):
                    break
            await asyncio.sleep(0.01)
        else:
            raise RuntimeError("HTTP/3 listen port was not reported")
        await asyncio.wait_for(exchange(int(content), work / "cert.pem", process), 20)
    finally:
        if process.returncode is None:
            process.kill()
            await process.wait()


if __name__ == "__main__":
    asyncio.run(test())
