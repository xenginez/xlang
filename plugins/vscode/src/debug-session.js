'use strict';

const { spawn } = require('node:child_process');
const { randomUUID } = require('node:crypto');
const fs = require('node:fs/promises');
const path = require('node:path');
const {
	DebugSession, ExitedEvent, InitializedEvent, OutputEvent, StoppedEvent, TerminatedEvent,
} = require('@vscode/debugadapter');

const { XdConnection } = require('./xd-connection');

const VM_THREAD = 1;

class XlangDebugSession extends DebugSession {
	constructor(root, tool) {
		super();
		this.setRunAsServer(true);
		this.setDebuggerLinesStartAt1(true);
		this.setDebuggerColumnsStartAt1(true);
		this.root = root;
		this.tool = tool;
		this.frameHandles = new Map();
		this.frames = new Map();
		this.scopes = new Map();
		this.variableHandles = new Map();
		this.nextHandle = 1;
		this.stopVersion = 0;
	}

	initializeRequest(response, args) {
		this.variableTypes = Boolean(args?.supportsVariableType);
		response.body = {
			supportsConfigurationDoneRequest: true,
			supportsFunctionBreakpoints: true,
			supportsSteppingGranularity: true,
			supportsDelayedStackTraceLoading: true,
		};
		this.sendResponse(response);
	}

	async launchRequest(response, args) {
		try {
			if (typeof args.program !== 'string' || !args.program) {
				throw new Error('Set program to an xlang .x source or .xmod module.');
			}
			const program = this.absolutePath(args.program);
			const type = path.extname(program).toLowerCase();
			if (type !== '.x' && type !== '.xmod') {
				throw new Error('Set program to an xlang .x source or .xmod module.');
			}
			const stat = await fs.stat(program);
			if (!stat.isFile()) {
				throw new Error('The debug program must be a file: ' + program);
			}
			const cwd = args.cwd ? this.absolutePath(args.cwd) : this.root ?? path.dirname(program);
			const debuggerPath = this.tool('xd');
			this.noDebug = Boolean(args.noDebug);
			this.stopOnEntry = !this.noDebug && Boolean(args.stopOnEntry);
			const modulePath = type === '.x' ? await this.compile(program) : program;
			if (this.cancelled) {
				throw new Error('Launch cancelled.');
			}

			this.xd = new XdConnection(debuggerPath, modulePath, cwd);
			this.xd.on('output', (category, output) => this.sendEvent(new OutputEvent(output, category)));
			this.xd.on('stopped', event => {
				this.clearHandles();
				this.stopped = true;
				const stopped = new StoppedEvent(event.reason, VM_THREAD);
				stopped.body.allThreadsStopped = true;
				this.sendEvent(stopped);
			});
			this.xd.on('exit', (code, signal) => void this.programExited(code, signal));
			await this.xd.connect();
			if (this.cancelled) {
				throw new Error('Launch cancelled.');
			}
			this.launched = true;
			this.sendResponse(response);
			this.sendEvent(new InitializedEvent());
		} catch (error) {
			this.xd?.stop();
			if (!this.xd || this.xd.closed) {
				await this.removeModule();
			}
			this.fail(response, error);
		}
	}

	absolutePath(filename) {
		return path.resolve(this.root ?? process.cwd(), filename);
	}

	async compile(program) {
		if (this.cancelled) {
			throw new Error('Launch cancelled.');
		}
		const executable = this.tool('xc');
		const directory = path.dirname(program);
		// Binary imports are relative to the module, so build beside the source.
		const modulePath = path.join(directory, '.xlang-vscode-' + randomUUID() + '.xmod');
		this.temporaryModule = modulePath;
		try {
			await new Promise((resolve, reject) => {
				const process = spawn(executable, ['--debug', program, '-o', modulePath], {
					cwd: directory, stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true,
				});
				this.compiler = process;
				let diagnostic = '';
				process.stdout.setEncoding('utf8').on('data', output => this.sendEvent(new OutputEvent(output, 'stdout')));
				process.stderr.setEncoding('utf8').on('data', output => {
					diagnostic = (diagnostic + output).slice(-4096);
					this.sendEvent(new OutputEvent(output, 'stderr'));
				});
				process.once('error', reject);
				process.once('close', code => {
					if (code === 0) {
						resolve();
					} else {
						reject(new Error(this.cancelled ? 'Launch cancelled.' :
							diagnostic.trim() || 'xc exited with code ' + code + '.'));
					}
				});
			});
			return modulePath;
		} finally {
			this.compiler = undefined;
		}
	}

	async removeModule() {
		if (this.temporaryModule) {
			const filename = this.temporaryModule;
			this.temporaryModule = undefined;
			try {
				await fs.rm(filename, { force: true });
			} catch (error) {
				this.sendEvent(new OutputEvent('Unable to remove ' + filename + ': ' + error.message + '\n', 'stderr'));
			}
		}
	}

	async programExited(code, signal) {
		this.stopped = false;
		this.clearHandles();
		await this.removeModule();
		if (this.launched) {
			if (code !== null) {
				this.sendEvent(new ExitedEvent(code));
			} else if (signal && !this.cancelled) {
				this.sendEvent(new OutputEvent('xd exited with signal ' + signal + '.\n', 'stderr'));
			}
			this.sendEvent(new TerminatedEvent());
		}
	}

	configurationDoneRequest(response) {
		this.sendResponse(response);
		this.xd.request('run', { stopOnEntry: this.stopOnEntry }).catch(error => {
			if (!this.cancelled) {
				this.sendEvent(new OutputEvent(error.message + '\n', 'stderr'));
				this.xd.stop();
			}
		});
	}

	async setBreakPointsRequest(response, args) {
		try {
			const requested = args.breakpoints ?? (args.lines ?? []).map(line => ({ line }));
			const sourcePath = args.source.path && this.convertClientPathToDebugger(args.source.path);
			const supported = bp => !this.noDebug && sourcePath && !bp.condition && !bp.hitCondition && !bp.logMessage;
			const lines = requested.filter(supported).map(bp => this.convertClientLineToDebugger(bp.line));
			const { verified } = sourcePath ? await this.xd.request('setBreakpoints', { path: sourcePath, lines }) : { verified: [] };
			let index = 0;
			response.body = { breakpoints: requested.map(bp => {
				const accepted = Boolean(supported(bp) && verified[index++]);
				return { verified: accepted, line: bp.line, source: args.source,
					...(accepted ? {} : { message: 'No executable source location for this breakpoint.' }) };
			}) };
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	async setFunctionBreakPointsRequest(response, args) {
		try {
			const requested = args.breakpoints;
			const supported = bp => !this.noDebug && !bp.condition && !bp.hitCondition;
			const names = requested.filter(supported).map(bp => bp.name);
			const { verified } = await this.xd.request('setFunctionBreakpoints', { names });
			let index = 0;
			response.body = { breakpoints: requested.map(bp => ({ verified: Boolean(supported(bp) && verified[index++]) })) };
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	setExceptionBreakPointsRequest(response) {
		response.body = { breakpoints: [] };
		this.sendResponse(response);
	}

	threadsRequest(response) {
		response.body = { threads: this.xd && !this.xd.closed ? [{ id: VM_THREAD, name: 'xlang VM' }] : [] };
		this.sendResponse(response);
	}

	async stackTraceRequest(response, args) {
		try {
			const version = this.stopVersion;
			const result = await this.xd.request('stack', { start: args.startFrame ?? 0, count: args.levels ?? 0 });
			if (version !== this.stopVersion) {
				throw new Error('The debug stack is no longer available.');
			}
			response.body = {
				totalFrames: result.total,
				stackFrames: result.frames.map(frame => this.stackFrame(frame)),
			};
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	stackFrame(frame) {
		let id = this.frameHandles.get(frame.index);
		if (!id) {
			id = this.nextHandle++;
			this.frameHandles.set(frame.index, id);
			this.frames.set(id, frame);
		}
		const hasSource = frame.path && path.isAbsolute(frame.path);
		return {
			id, name: frame.name,
			line: hasSource ? this.convertDebuggerLineToClient(frame.line) : 0,
			column: hasSource ? this.convertDebuggerColumnToClient(frame.column || 1) : 0,
			...(hasSource ? { source: { name: path.basename(frame.path), path: this.convertDebuggerPathToClient(frame.path) } } : {}),
		};
	}

	scopesRequest(response, args) {
		const frame = this.frames.get(args.frameId);
		if (!frame) {
			this.fail(response, new Error('The debug stack frame is no longer available.'));
			return;
		}
		response.body = { scopes: ['arguments', 'locals'].map(kind => {
			const reference = this.nextHandle++;
			this.scopes.set(reference, { frame: frame.index, kind });
			return { name: kind === 'arguments' ? 'Arguments' : 'Locals', presentationHint: kind,
				variablesReference: reference, namedVariables: frame[kind], expensive: false };
		}) };
		this.sendResponse(response);
	}

	async variablesRequest(response, args) {
		try {
			const scope = this.scopes.get(args.variablesReference);
			if (!scope) {
				throw new Error('The debug variable is no longer available.');
			}
			const { variables } = await this.xd.request('variables', {
				...scope, filter: args.filter, start: args.start ?? 0, count: args.count ?? 0,
			});
			if (this.scopes.get(args.variablesReference) !== scope) {
				throw new Error('The debug variable is no longer available.');
			}
			response.body = { variables: variables.map(({ reference, type, ...variable }) => ({
				...variable, ...(this.variableTypes && type ? { type } : {}),
				variablesReference: reference ? this.variableHandle(reference) : 0,
			})) };
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	variableHandle(reference) {
		let handle = this.variableHandles.get(reference);
		if (!handle) {
			handle = this.nextHandle++;
			this.variableHandles.set(reference, handle);
			this.scopes.set(handle, { reference });
		}
		return handle;
	}

	continueRequest(response, args) { return this.resume(response, 'continue', args); }
	nextRequest(response, args) { return this.resume(response, 'next', args); }
	stepInRequest(response, args) { return this.resume(response, 'stepIn', args); }
	stepOutRequest(response, args) { return this.resume(response, 'stepOut', args); }

	async resume(response, command, args) {
		if (!this.stopped) {
			this.fail(response, new Error('The xlang program is not stopped.'));
			return;
		}
		try {
			this.stopped = false;
			this.clearHandles();
			await this.xd.request(command, { instruction: args?.granularity === 'instruction' });
			if (command === 'continue') {
				response.body = { allThreadsContinued: true };
			}
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	async pauseRequest(response) {
		try {
			await this.xd.request('pause');
			this.sendResponse(response);
		} catch (error) {
			this.fail(response, error);
		}
	}

	disconnectRequest(response) {
		this.stop();
		this.sendResponse(response);
	}

	dispose() {
		this.stop();
		super.dispose();
	}

	stop() {
		this.cancelled = true;
		this.compiler?.kill();
		this.xd?.stop();
	}

	clearHandles() {
		++this.stopVersion;
		this.frameHandles.clear();
		this.frames.clear();
		this.scopes.clear();
		this.variableHandles.clear();
	}

	fail(response, error) {
		this.sendErrorResponse(response, 1001, '{message}', { message: error.message ?? String(error) });
	}
}

module.exports = { XlangDebugSession };
