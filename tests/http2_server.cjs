const assert = require('node:assert/strict');
const { spawn, spawnSync } = require('node:child_process');
const { existsSync, mkdirSync, readFileSync, rmSync } = require('node:fs');
const http2 = require('node:http2');
const { resolve } = require('node:path');

const [compiler, runtime, mode, openssl] = process.argv.slice(2);
const secure = mode === 'tls';
const work = resolve(`http2_server_${mode}`);
mkdirSync(work, { recursive: true });

function run(program, ...args) {
	const result = spawnSync(program, args, { cwd: work, encoding: 'utf8', timeout: 10000 });
	if (result.status !== 0) throw new Error(result.error || result.stderr || `command exited with ${result.status}`);
}

function exchange(session, request, body) {
	const stream = session.request(request);
	return new Promise((resolve, reject) => {
		const chunks = [];
		stream.once('error', reject);
		stream.once('aborted', () => reject(new Error('request aborted')));
		let headers;
		stream.once('response', (response) => { headers = response; });
		stream.on('data', (chunk) => chunks.push(chunk));
		stream.once('end', () => resolve({ headers, body: Buffer.concat(chunks) }));
		stream.end(body);
	});
}

function oversized(session) {
	const stream = session.request({ ':method': 'POST', ':path': '/too-large' });
	return new Promise((resolve, reject) => {
		stream.on('error', () => {});
		stream.once('response', () => reject(new Error('oversized request reached the handler')));
		stream.once('close', () => {
			try {
				assert.equal(stream.rstCode, http2.constants.NGHTTP2_ENHANCE_YOUR_CALM);
				resolve();
			} catch (error) { reject(error); }
		});
		stream.end(Buffer.alloc(1024 * 1024 + 1));
	});
}

async function test() {
	run(compiler, resolve(__dirname, 'http2_server.x'), '-o', 'server.xmod');
	if (secure) {
		run(openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=localhost',
			'-addext', 'subjectAltName=DNS:localhost', '-keyout', 'key.pem', '-out', 'cert.pem');
	}
	const portFile = resolve(work, 'port');
	rmSync(portFile, { force: true });
	const child = spawn(runtime, ['run', 'server.xmod'], { cwd: work, stdio: 'inherit' });
	const exited = new Promise((resolve, reject) => {
		child.once('error', reject);
		child.once('exit', (code) => code === 42 ? resolve() : reject(new Error(`HTTP/2 server exited with ${code}`)));
	});
	let polling;
	const timer = setTimeout(() => child.kill(), 20000);
	let session;
	try {
		const port = await Promise.race([exited, new Promise((resolve) => {
			polling = setInterval(() => {
				if (!existsSync(portFile)) return;
				const port = /^(\d+)\r?\n$/.exec(readFileSync(portFile, 'utf8'));
				if (port) { clearInterval(polling); resolve(Number(port[1])); }
			}, 10);
		})]);
		const options = { settings: { initialWindowSize: 16384 } };
		if (secure) Object.assign(options, { ca: readFileSync(resolve(work, 'cert.pem')), servername: 'localhost' });
		session = http2.connect(`${secure ? 'https' : 'http'}://127.0.0.1:${port}`, options);
		const failed = new Promise((_, reject) => session.once('error', reject));
		await Promise.race([exited, failed, new Promise((resolve) => session.once('connect', resolve))]);
		if (secure) assert.equal(session.alpnProtocol, 'h2');
		const upload = Buffer.alloc(131072);
		upload[0] = 42;
		upload[131071] = 7;
		const order = [];
		const slow = exchange(session, { ':method': 'POST', ':path': '/upload?mode=slow', 'x-upload': 'test' }, upload)
			.then((response) => { order.push('slow'); return response; });
		const fast = exchange(session, { ':path': '/fast' }).then((response) => { order.push('fast'); return response; });
		const [a, b] = await Promise.race([exited, failed, Promise.all([slow, fast])]);
		assert.deepEqual(order, ['fast', 'slow']);
		assert.equal(a.headers[':status'], 201);
		assert.equal(a.headers['x-stream'], 'slow');
		assert.equal(a.body.length, 196608);
		assert.equal(a.body[0], 19);
		assert.equal(a.body[196607], 23);
		assert.equal(b.headers['x-stream'], 'fast');
		assert.deepEqual(b.body, Buffer.from([42]));
		await Promise.race([exited, failed, oversized(session)]);
		const after = await Promise.race([failed, exchange(session, { ':path': '/after-reset' })]);
		assert.equal(after.headers[':status'], 204);
		assert.equal(after.body.length, 0);
		await exited;
	} finally {
		clearInterval(polling);
		clearTimeout(timer);
		if (session) session.destroy();
		child.kill();
	}
}

test().catch((error) => {
	console.error(error.message);
	process.exitCode = 1;
});
