const assert = require('node:assert/strict');
const { spawn, spawnSync } = require('node:child_process');
const { createHash } = require('node:crypto');
const { existsSync, mkdirSync, readFileSync, rmSync } = require('node:fs');
const net = require('node:net');
const { resolve } = require('node:path');
const zlib = require('node:zlib');

const [compiler, runtime] = process.argv.slice(2);
const work = resolve('websocket_compression');
const extension = 'permessage-deflate; server_no_context_takeover; client_no_context_takeover';
const tail = Buffer.from([0, 0, 255, 255]);
const flush = { finishFlush: zlib.constants.Z_SYNC_FLUSH };

function compress(data) {
	const encoded = zlib.deflateRawSync(data, flush);
	assert.deepEqual(encoded.subarray(-4), tail);
	return encoded.subarray(0, -4);
}

function frame(flags, payload, masked = false) {
	assert(payload.length < 126);
	if (!masked) return Buffer.concat([Buffer.from([flags, payload.length]), payload]);
	const mask = Buffer.from([1, 35, 69, 103]);
	const body = Buffer.from(payload.map((byte, i) => byte ^ mask[i % 4]));
	return Buffer.concat([Buffer.from([flags, 128 | payload.length]), mask, body]);
}

function reader(socket) {
	const source = socket.iterator({ destroyOnReturn: false });
	let buffered = Buffer.alloc(0);
	async function fill() {
		const read = await source.next();
		assert(!read.done, 'unexpected WebSocket EOF');
		buffered = Buffer.concat([buffered, read.value]);
	}
	async function take(length) {
		while (buffered.length < length) await fill();
		const selected = buffered.subarray(0, length);
		buffered = buffered.subarray(length);
		return selected;
	}
	return {
		async head() {
			while (buffered.indexOf('\r\n\r\n') < 0) await fill();
			return (await take(buffered.indexOf('\r\n\r\n') + 4)).toString();
		},
		async frame() {
			const [flags, length] = await take(2);
			const code = length & 127;
			assert(code !== 127, 'unexpected 64-bit frame length');
			const size = code === 126 ? (await take(2)).readUInt16BE() : code;
			const mask = (length & 128) ? await take(4) : undefined;
			const bytes = await take(size);
			return { flags, masked: !!mask, data: mask ? bytes.map((value, i) => value ^ mask[i % 4]) : bytes };
		},
	};
}

function childProcess(env = process.env) {
	const child = spawn(runtime, ['run', 'websocket.xmod'], { cwd: work, env, stdio: 'inherit' });
	const exited = new Promise((resolve, reject) => {
		child.once('error', reject);
		child.once('exit', (code) => code === 42 ? resolve() : reject(new Error(`x exited with ${code}`)));
	});
	return { child, exited };
}

async function talkToServer() {
	const portFile = resolve(work, 'port');
	rmSync(portFile, { force: true });
	const { child, exited } = childProcess({ ...process.env, XLANG_WEBSOCKET_PORT: 'server' });
	let socket;
	let polling;
	try {
		const port = await Promise.race([exited, new Promise((resolve) => {
			polling = setInterval(() => {
				if (!existsSync(portFile)) return;
				const line = /^(\d+)\r?\n$/.exec(readFileSync(portFile, 'utf8'));
				if (line) resolve(Number(line[1]));
			}, 10);
		})]);
		socket = net.createConnection({ host: '127.0.0.1', port });
		const remote = reader(socket);
		socket.write('GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
			'Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n' +
			'Sec-WebSocket-Extensions: other, permessage-deflate; client_max_window_bits\r\n\r\n');
		const reply = await remote.head();
		assert.match(reply, /^HTTP\/1\.1 101 /);
		assert(reply.includes(`Sec-WebSocket-Extensions: ${extension}\r\n`));
		const compressed = compress(Buffer.alloc(131072, 42));
		socket.write(frame(0x42, compressed.subarray(0, 60), true));
		socket.write(frame(0x89, Buffer.from('ping'), true));
		socket.write(frame(0x80, compressed.subarray(60), true));
		assert.deepEqual(await remote.frame(), { flags: 0x8a, masked: false, data: Buffer.from('ping') });
		// The two encodings in RFC 7692 sections 7.2.3.1 and 7.2.3.4.
		socket.write(frame(0xc1, Buffer.from('f248cdc9c90700', 'hex'), true));
		socket.write(frame(0xc1, Buffer.from('f348cdc9c9070000', 'hex'), true));
		const message = await remote.frame();
		assert.equal(message.flags, 0xc2);
		const decoded = zlib.inflateRawSync(Buffer.concat([message.data, tail]), flush);
		const expected = Buffer.alloc(131072);
		expected[0] = 7;
		expected[expected.length - 1] = 19;
		assert.deepEqual(decoded, expected);
		socket.write(frame(0xc1, Buffer.from([255, 255]), true));
		assert.deepEqual(await remote.frame(), { flags: 0x88, masked: false, data: Buffer.from([3, 234]) });
		await exited;
	} finally {
		clearInterval(polling);
		socket?.destroy();
		child.kill();
	}
}

async function talkToClient() {
	let connections = 0;
	const sockets = new Set();
	const server = net.createServer((socket) => { sockets.add(socket); socket.once('close', () => sockets.delete(socket)); });
	const message = Buffer.from('文本'.repeat(2000));
	const peer = new Promise((resolve, reject) => {
		server.on('connection', async (socket) => {
			try {
				const attempt = ++connections;
				const remote = reader(socket);
				const head = await remote.head();
				assert.equal(head.includes(`Sec-WebSocket-Extensions: ${extension}\r\n`), attempt <= 2);
				const key = /^Sec-WebSocket-Key: (.+)\r$/m.exec(head)[1];
				const accept = createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
				const selected = attempt === 2 ? '' : `Sec-WebSocket-Extensions: ${extension}\r\n`;
				socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n` +
					`Sec-WebSocket-Accept: ${accept}\r\n${selected}\r\n`);
				if (attempt === 1) {
					socket.write(frame(0xc1, compress(message)));
					const data = await remote.frame();
					assert.equal(data.flags, 0xc2);
					assert(data.masked);
					assert.deepEqual(zlib.inflateRawSync(Buffer.concat([data.data, tail]), flush), message);
				}
				if (attempt === 3) resolve();
			} catch (error) { reject(error); }
		});
	});
	await new Promise((resolve, reject) => server.once('error', reject).listen(0, '127.0.0.1', resolve));
	const { child, exited } = childProcess({ ...process.env, XLANG_WEBSOCKET_PORT: String(server.address().port) });
	try { await Promise.all([exited, peer]); }
	finally {
		for (const socket of sockets) socket.destroy();
		server.close();
		child.kill();
	}
}

async function test() {
	mkdirSync(work, { recursive: true });
	const built = spawnSync(compiler, [resolve(__dirname, 'websocket_compression.x'), '-o', 'websocket.xmod'],
		{ cwd: work, encoding: 'utf8', timeout: 10000 });
	assert.equal(built.status, 0, built.error || built.stderr);
	await talkToServer();
	await talkToClient();
}

const timeout = setTimeout(() => { console.error('WebSocket compression test timed out'); process.exit(1); }, 25000);
test().catch((error) => { console.error(error); process.exitCode = 1; }).finally(() => clearTimeout(timeout));
