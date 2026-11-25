const { spawn, spawnSync } = require('node:child_process');
const { mkdirSync, readFileSync, writeFileSync } = require('node:fs');
const { resolve } = require('node:path');
const http = require('node:http');
const tls = require('node:tls');
const { createHash } = require('node:crypto');

const [compiler, runtime, openssl] = process.argv.slice(2);
const work = resolve('tls_socket');
mkdirSync(work, { recursive: true });

function run(executable, ...args) {
	const result = spawnSync(executable, args, { cwd: work, encoding: 'utf8', timeout: 10000 });
	if (result.status !== 0) {
		throw new Error(result.error || result.stderr || result.stdout || `command exited with ${result.status}`);
	}
}

function write(name, contents) {
	writeFileSync(resolve(work, name), contents);
}

function listen(server) {
	return new Promise((resolve, reject) => {
		server.once('error', reject);
		server.listen(0, '127.0.0.1', () => resolve(server.address().port));
	});
}

async function test() {
	run(compiler, resolve(__dirname, 'tls_socket.x'), '-o', 'test.xmod');
	run(openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=XLang TLS Test CA',
		'-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
		'-keyout', 'ca.key', '-out', 'ca.pem');
	run(openssl, 'req', '-new', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost',
		'-keyout', 'leaf.key', '-out', 'leaf.csr');

	const revocation = http.createServer((request, response) => {
		if (request.url !== '/ca.crl') { response.writeHead(404).end(); return; }
		response.writeHead(200, { 'Content-Type': 'application/pkix-crl' });
		response.end(readFileSync(resolve(work, 'ca.crl')));
	});
	const sockets = new Set();
	let server;
	let websocket;
	try {
		const revocationPort = await listen(revocation);
		write('index.txt', '');
		write('serial', '1000\n');
		write('crlnumber', '2000\n');
		write('authority.cnf', [
			'[ca]', 'default_ca = test', '[test]',
			'database = index.txt', 'new_certs_dir = .', 'serial = serial',
			'crlnumber = crlnumber', 'certificate = ca.pem', 'private_key = ca.key',
			'default_md = sha256', 'default_days = 2', 'default_crl_days = 2',
			'policy = names', 'x509_extensions = leaf',
			'[names]', 'commonName = supplied', '[leaf]',
			'basicConstraints = critical,CA:FALSE', 'keyUsage = critical,digitalSignature,keyEncipherment',
			'extendedKeyUsage = serverAuth', 'subjectAltName = DNS:localhost',
			`crlDistributionPoints = URI:http://127.0.0.1:${revocationPort}/ca.crl\n`,
		].join('\n'));
		run(openssl, 'ca', '-batch', '-config', 'authority.cnf', '-in', 'leaf.csr', '-out', 'leaf.pem', '-notext');
		run(openssl, 'ca', '-gencrl', '-config', 'authority.cnf', '-out', 'ca-crl.pem');
		run(openssl, 'crl', '-in', 'ca-crl.pem', '-outform', 'DER', '-out', 'ca.crl');
		const options = {
			key: readFileSync(resolve(work, 'leaf.key')),
			cert: readFileSync(resolve(work, 'leaf.pem')),
			minVersion: 'TLSv1.2',
		};
		server = tls.createServer(options, (socket) => {
			socket.on('error', () => {});
			socket.on('data', (bytes) => socket.write(bytes));
		});
		websocket = tls.createServer(options, (socket) => {
			socket.on('error', () => {});
			let request = '';
			function handshake(bytes) {
				request += bytes.toString('ascii');
				if (!request.includes('\r\n\r\n')) return;
				socket.removeListener('data', handshake);
				const key = /^Sec-WebSocket-Key: (.+)\r$/m.exec(request);
				if (!key || !request.startsWith('GET /secure HTTP/1.1\r\n')) { socket.destroy(); return; }
				const accept = createHash('sha1').update(key[1] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
				const head = `HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`;
				socket.write(Buffer.concat([Buffer.from(head), Buffer.from([129, 6]), Buffer.from('secure')]));
			}
			socket.on('data', handshake);
		});
		const track = (socket) => {
			sockets.add(socket);
			socket.once('close', () => sockets.delete(socket));
		};
		server.on('connection', track);
		websocket.on('connection', track);
		const port = await listen(server);
		const wsPort = await listen(websocket);
		const child = spawn(runtime, ['run', 'test.xmod'], {
			cwd: work, stdio: 'inherit',
			env: { ...process.env, XLANG_TLS_TEST_PORT: String(port), XLANG_WSS_TEST_PORT: String(wsPort) },
		});
		const timeout = setTimeout(() => child.kill(), 18000);
		try {
			await new Promise((resolve, reject) => {
				child.once('error', reject);
				child.once('exit', (code) => code === 42 ? resolve() : reject(new Error(`TLS test exited with ${code}`)));
			});
		} finally {
			clearTimeout(timeout);
		}
	} finally {
		for (const socket of sockets) socket.destroy();
		server?.close();
		websocket?.close();
		revocation.close();
	}
}

test().catch((error) => {
	console.error(error.message);
	process.exitCode = 1;
});
