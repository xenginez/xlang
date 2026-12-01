'use strict';

const { spawn } = require('node:child_process');
const { EventEmitter } = require('node:events');
const readline = require('node:readline');

const VERSION = 1;
const EVENT_PREFIX = '@xd ';

class XdConnection extends EventEmitter {
	constructor(executable, modulePath, cwd) {
		super();
		this.executable = executable;
		this.modulePath = modulePath;
		this.cwd = cwd;
		this.pending = new Map();
		this.sequence = 0;
		this.closed = false;
	}

	connect() {
		this.process = spawn(this.executable, ['debug', '--machine', this.modulePath], {
			cwd: this.cwd, stdio: ['pipe', 'pipe', 'pipe'], windowsHide: true,
		});
		this.process.stdout.setEncoding('utf8').on('data', text => this.emit('output', 'stdout', text));
		this.process.stdin.on('error', () => {
			// Child termination rejects outstanding requests from the close handler.
		});
		const input = readline.createInterface({ input: this.process.stderr, crlfDelay: Infinity });
		input.on('line', line => this.receive(line));

		return new Promise((resolve, reject) => {
			let startupOutput = '';
			const timer = setTimeout(() => {
				reject(new Error('xd did not start its machine protocol.' + startupOutput));
				this.stop();
			}, 15000);
			this.on('output', (category, text) => {
				if (category === 'stderr' && startupOutput.length < 4096) {
					startupOutput += '\n' + text.trimEnd();
				}
			});
			this.once('ready', version => {
				clearTimeout(timer);
				if (version === VERSION) {
					resolve();
				} else {
					reject(new Error('Unsupported xd machine protocol version ' + version + '.'));
					this.stop();
				}
			});
			this.process.once('error', error => {
				clearTimeout(timer);
				reject(error);
			});
			this.process.once('close', (code, signal) => {
				clearTimeout(timer);
				this.closed = true;
				const failure = new Error('xd exited (' + (signal ?? code) + ').' + startupOutput);
				reject(failure);
				for (const item of this.pending.values()) {
					clearTimeout(item.timer);
					item.reject(failure);
				}
				this.pending.clear();
				this.emit('exit', code, signal);
			});
		});
	}

	receive(line) {
		if (!line.startsWith(EVENT_PREFIX)) {
			this.emit('output', 'stderr', line + '\n');
			return;
		}
		let message;
		try {
			message = JSON.parse(line.slice(EVENT_PREFIX.length));
		} catch {
			this.emit('output', 'stderr', line + '\n');
			return;
		}
		if (message.event === 'ready') {
			this.emit('ready', message.version);
		} else if (message.event === 'stopped') {
			this.emit('stopped', message);
		} else if (this.pending.has(message.id)) {
			const item = this.pending.get(message.id);
			this.pending.delete(message.id);
			clearTimeout(item.timer);
			if (message.error) {
				item.reject(new Error(message.error));
			} else {
				item.resolve(message.body);
			}
		}
	}

	request(command, args = {}) {
		if (!this.process || this.closed || !this.process.stdin.writable) {
			return Promise.reject(new Error('The xlang debug process is no longer running.'));
		}
		const id = ++this.sequence;
		return new Promise((resolve, reject) => {
			const timer = setTimeout(() => {
				this.pending.delete(id);
				reject(new Error('xd did not answer ' + command + '.'));
			}, 10000);
			this.pending.set(id, { resolve, reject, timer });
			this.process.stdin.write(JSON.stringify({ ...args, id, command }) + '\n', error => {
				if (error && this.pending.delete(id)) {
					clearTimeout(timer);
					reject(error);
				}
			});
		});
	}

	stop() {
		if (this.process && !this.closed) {
			this.process.stdin.end();
			this.process.kill();
		}
	}
}

module.exports = { XdConnection };
