const assert = require('node:assert/strict');
const { spawn, spawnSync } = require('node:child_process');
const { existsSync, mkdirSync, readFileSync, rmSync } = require('node:fs');
const https = require('node:https');
const net = require('node:net');
const { resolve } = require('node:path');
const tls = require('node:tls');

const [compiler, runtime, openssl] = process.argv.slice(2);
const work = resolve('tls_server');
mkdirSync(work, { recursive: true });

function run(program, ...args) {
	const result = spawnSync(program, args, { cwd: work, encoding: 'utf8', timeout: 10000 });
	if (result.status !== 0) throw new Error(result.error || result.stderr || `command exited with ${result.status}`);
}

function waitFor(socket, ready, consume) {
	return new Promise((resolve, reject) => {
		socket.once('error', reject);
		socket.once('close', () => reject(new Error('incomplete TLS exchange')));
		socket.on('data', (bytes) => {
			try { if (consume(bytes)) resolve(); } catch (error) { reject(error); }
		});
		if (ready) socket.once('secureConnect', ready);
	}).finally(() => socket.destroy());
}

async function raw(port, options) {
	const invalid = net.connect(port, '127.0.0.1', () => invalid.end('not a TLS record\r\n'));
	await new Promise((resolve, reject) => {
		invalid.once('close', resolve);
		invalid.once('error', (error) => { if (error.code !== 'ECONNRESET') reject(error); });
	});
	const unsupported = tls.connect({ ...options, port, ALPNProtocols: ['unknown-protocol'] });
	await new Promise((resolve, reject) => {
		unsupported.once('secureConnect', () => reject(new Error('unmatched ALPN protocol accepted')));
		unsupported.once('error', resolve);
	}).finally(() => unsupported.destroy());
	const legacy = tls.connect({ ...options, port });
	await waitFor(legacy, null, (bytes) => {
		assert.equal(legacy.alpnProtocol, false);
		assert.deepEqual(bytes, Buffer.from([7]));
		return true;
	});
	const socket = tls.connect({ ...options, port, ALPNProtocols: ['wire-backup', 'wire-primary'] });
	let reply = Buffer.alloc(0);
	let sent = false;
	await waitFor(socket, null, (bytes) => {
		reply = Buffer.concat([reply, bytes]);
		if (!sent && reply.length >= 3) {
			assert.equal(socket.alpnProtocol, 'wire-primary');
			assert.deepEqual(reply.subarray(0, 3), Buffer.from([0, 255, 42]));
			sent = true;
			socket.write(Buffer.from([0, 1, 41]));
		}
		if (reply.length < 4) return false;
		assert.deepEqual(reply, Buffer.from([0, 255, 42, 42]));
		return true;
	});
}

function request(port, options) {
	return new Promise((resolve, reject) => {
		https.get({ ...options, port, path: '/secure?protocol=https', agent: false }, (response) => {
			const chunks = [];
			response.on('data', (chunk) => chunks.push(chunk));
			response.on('error', reject);
			response.on('end', () => {
				try {
					assert.equal(response.statusCode, 200);
					assert.equal(Buffer.concat(chunks).toString(), 'encrypted stream');
					resolve();
				} catch (error) { reject(error); }
			});
		}).on('error', reject);
	});
}

async function websocket(port, options) {
	const socket = tls.connect({ ...options, port });
	let wire = Buffer.alloc(0);
	let sentClose = false;
	await waitFor(socket, () => socket.write('GET /chat HTTP/1.1\r\nHost: localhost\r\n' +
		'Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n' +
		'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n'), (bytes) => {
		wire = Buffer.concat([wire, bytes]);
		const head = wire.indexOf('\r\n\r\n');
		if (head === -1 || wire.length < head + 12) return false;
		assert.match(wire.subarray(0, head).toString(), /^HTTP\/1.1 101 Switching Protocols\r\n/);
		assert.deepEqual(wire.subarray(head + 4, head + 12), Buffer.from('\x81\x06secure', 'latin1'));
		if (!sentClose) {
			sentClose = true;
			socket.write(Buffer.from([136, 130, 1, 2, 3, 4, 2, 234]));
		}
		if (wire.length < head + 16) return false;
		assert.deepEqual(wire.subarray(head + 12), Buffer.from([136, 2, 3, 232]));
		return true;
	});
}

async function test() {
	run(compiler, resolve(__dirname, 'tls_server.x'), '-o', 'test.xmod');
	run(openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=localhost',
		'-addext', 'subjectAltName=DNS:localhost', '-keyout', 'key.pem', '-out', 'cert.pem');
	const portFile = resolve(work, 'ports');
	rmSync(portFile, { force: true });
	const child = spawn(runtime, ['run', 'test.xmod'], { cwd: work, stdio: 'inherit' });
	const exited = new Promise((resolve, reject) => {
		child.once('error', reject);
		child.once('exit', (code) => code === 42 ? resolve() : reject(new Error(`TLS server exited with ${code}`)));
	});
	const timer = setTimeout(() => child.kill(), 18000);
	let portPoll;
	try {
		const [rawPort, httpPort] = await Promise.race([exited, new Promise((resolve) => {
			portPoll = setInterval(() => {
				if (!existsSync(portFile)) return;
				const line = /^(\d+) (\d+)\r?\n$/.exec(readFileSync(portFile, 'utf8'));
				if (line) { clearInterval(portPoll); resolve([Number(line[1]), Number(line[2])]); }
			}, 10);
		})]);
		const options = { host: '127.0.0.1', servername: 'localhost', ca: readFileSync(resolve(work, 'cert.pem')) };
		await Promise.race([Promise.all([raw(rawPort, options), request(httpPort, options).then(() => websocket(httpPort, options))]),
			exited.then(() => new Promise(() => {}))]);
		await exited;
	} finally {
		clearTimeout(timer);
		clearInterval(portPoll);
		child.kill();
	}
}

test().catch((error) => {
	console.error(error.message);
	process.exitCode = 1;
});
