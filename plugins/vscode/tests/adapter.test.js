'use strict';

const assert = require('node:assert/strict');
const { spawnSync } = require('node:child_process');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const { XlangDebugSession } = require('../src/debug-session');
const { findTool } = require('../src/toolchain');

const root = path.resolve(__dirname, '../../..');

function tool(name) {
	return findTool(name, process.env['XLANG_TEST_' + name.toUpperCase()], root);
}

class Client {
	constructor(session) {
		this.session = session;
		this.sequence = 0;
		this.messages = [];
		this.listeners = new Set();
		session.onDidSendMessage(message => {
			this.messages.push(message);
			for (const listener of this.listeners) {
				listener();
			}
		});
	}

	wait(predicate, after = 0) {
		return new Promise((resolve, reject) => {
			const check = () => {
				const message = this.messages.slice(after).find(predicate);
				if (message) {
					clearTimeout(timer);
					this.listeners.delete(check);
					resolve(message);
				}
			};
			const timer = setTimeout(() => {
				this.listeners.delete(check);
				reject(new Error('Timed out waiting for debugger messages.\n' + JSON.stringify(this.messages)));
			}, 10000);
			this.listeners.add(check);
			check();
		});
	}

	event(name, after) {
		return this.wait(message => message.type === 'event' && message.event === name, after);
	}

	reply(command, args = {}) {
		const seq = ++this.sequence;
		const reply = this.wait(message => message.type === 'response' && message.request_seq === seq);
		this.session.handleMessage({ type: 'request', seq, command, arguments: args });
		return reply;
	}

	async request(command, args = {}) {
		const result = await this.reply(command, args);
		assert.ok(result.success, command + ': ' + (result.body?.error?.variables?.message ?? result.message));
		return result.body;
	}

	async launch(program, options = {}) {
		const capability = await this.request('initialize', { adapterID: 'xlang', pathFormat: 'path',
			linesStartAt1: true, columnsStartAt1: true, supportsVariableType: true, supportsVariablePaging: true });
		assert.equal(capability.supportsConfigurationDoneRequest, true);
		await this.request('launch', { program, ...options });
		await this.event('initialized');
	}

	async frame() {
		const { stackFrames } = await this.request('stackTrace', { threadId: 1, startFrame: 0, levels: 1 });
		assert.equal(stackFrames.length, 1);
		return stackFrames[0];
	}
}

async function fixture(t, text) {
	const folder = await fs.mkdtemp(path.join(os.tmpdir(), 'xlang-vscode-'));
	const program = path.join(folder, 'source with spaces 測試.x');
	await fs.writeFile(program, text);
	const session = new XlangDebugSession(folder, tool);
	t.after(async () => {
		session.dispose();
		for (const file of await fs.readdir(folder)) {
			await fs.rm(path.join(folder, file), { force: true });
		}
		await fs.rmdir(folder);
	});
	return { folder, program, client: new Client(session) };
}

test('VS Code debug adapter builds source, shows source variables and qualified stack frames and removes the temporary module', async t => {
	const { folder, program, client } = await fixture(t, [
		'import "std.io" as io;',
		'namespace numbers {',
		'    class Adder {',
		'        public func add(n: int32) -> int32 {',
		'            var answer = n + 2;',
		'            return answer;',
		'        }',
		'    }',
		'}',
		'func main() -> int32 {',
		'    var adder = numbers.Adder();',
		'    var result = adder.add(40);',
		'    io.println("done");',
		'    return result;',
		'}',
	].join('\n'));
	await client.launch(program);
	const source = { path: program };
	const { breakpoints } = await client.request('setBreakpoints', { source, breakpoints: [{ line: 12 }, { line: 999 }] });
	assert.deepEqual(breakpoints.map(bp => bp.verified), [true, false]);
	await client.request('configurationDone');
	assert.equal((await client.event('stopped')).body.reason, 'breakpoint');
	assert.equal((await client.frame()).line, 12);

	let after = client.messages.length;
	await client.request('stepIn', { threadId: 1 });
	assert.equal((await client.event('stopped', after)).body.reason, 'step');
	let frame = await client.frame();
	assert.equal(frame.name, 'numbers.Adder.add');
	assert.equal(frame.line, 5);

	const args = (await client.request('scopes', { frameId: frame.id })).scopes[0];
	const { variables: parameters } = await client.request('variables', { variablesReference: args.variablesReference });
	assert.deepEqual(parameters.map(variable => variable.name), ['this', 'n']);
	assert.equal(parameters.find(variable => variable.name === 'n').value, '40');

	after = client.messages.length;
	await client.request('next', { threadId: 1 });
	await client.event('stopped', after);
	frame = await client.frame();
	assert.equal(frame.line, 6);
	const locals = (await client.request('scopes', { frameId: frame.id })).scopes[1];
	const { variables } = await client.request('variables', { variablesReference: locals.variablesReference });
	assert.deepEqual(variables.map(({ name, value }) => ({ name, value })), [{ name: 'answer', value: '42' }]);

	after = client.messages.length;
	await client.request('stepOut', { threadId: 1 });
	await client.event('stopped', after);
	assert.equal((await client.frame()).name, 'main');
	await client.request('continue', { threadId: 1 });
	assert.equal((await client.event('exited')).body.exitCode, 42);
	await client.event('terminated');
	assert.ok(client.messages.some(message => message.event === 'output' && message.body.output.includes('done')));
	assert.deepEqual(await fs.readdir(folder), [path.basename(program)]);
});

test('VS Code debug adapter launches a precompiled module and can pause a running VM', async t => {
	const { folder, program, client } = await fixture(t, [
		'func main() -> int32 {',
		'    while (true) {',
		'        var n = 1;',
		'    }',
		'    return 0;',
		'}',
	].join('\n'));
	const binary = path.join(folder, 'prepared.xmod');
	const xc = spawnSync(tool('xc'), ['--debug', program, '-o', binary], { encoding: 'utf8' });
	assert.ifError(xc.error);
	assert.equal(xc.status, 0, xc.stderr);
	await client.launch(binary);
	await client.request('configurationDone');
	await client.request('pause', { threadId: 1 });
	assert.equal((await client.event('stopped')).body.reason, 'pause');
	const frame = await client.frame();
	assert.equal(frame.name, 'main');
	const { breakpoints } = await client.request('setFunctionBreakpoints', { breakpoints: [{ name: 'main' }] });
	assert.equal(breakpoints[0].verified, true);
	await client.request('disconnect');
	await client.event('terminated');
	await fs.access(binary);
});

test('VS Code can pause a waiting VM and inspect its suspended frame', async t => {
	const { program, client } = await fixture(t, [
		'import "std.async" as tasks;',
		'func async main() -> int32 {',
		'    var answer = 42;',
		'    await tasks.sleep(1200);',
		'    return answer;',
		'}',
	].join('\n'));
	await client.launch(program);
	const { breakpoints } = await client.request('setBreakpoints', { source: { path: program }, breakpoints: [{ line: 4 }] });
	assert.equal(breakpoints[0].verified, true);
	await client.request('configurationDone');
	assert.equal((await client.event('stopped')).body.reason, 'breakpoint');
	const running = client.messages.length;
	await client.request('continue', { threadId: 1 });
	await new Promise(resolve => setTimeout(resolve, 100));
	await client.request('pause', { threadId: 1 });
	assert.equal((await client.event('stopped', running)).body.reason, 'pause');
	const frame = await client.frame();
	assert.equal(frame.name, 'main');
	assert.equal(frame.line, 4);
	const locals = (await client.request('scopes', { frameId: frame.id })).scopes[1];
	const { variables } = await client.request('variables', { variablesReference: locals.variablesReference });
	assert.equal(variables.find(variable => variable.name === 'answer')?.value, '42');
	await client.request('continue', { threadId: 1 });
	assert.equal((await client.event('exited')).body.exitCode, 42);
	await client.event('terminated');
});

test('VS Code expands nested values, pages array elements and invalidates references when stepping', async t => {
	const lines = [
		'struct Point { x: int32; y: int32; }',
		'class Parent { public var inherited: int32 = 12; }',
		'class Node : Parent {',
		'    public var next: Node = null;',
		'    public var data: int32[] = [10, 20, 30];',
		'}',
		'func main() -> int32 {',
		'    var node = Node();',
		'    node.next = node;',
		'    var alias = node;',
		'    var pair = (Point(2, 3), node.data);',
		'    var empty = new int32[](0);',
		'    var absent: Node = null;',
		'    var saved = 41;',
		'    var callback = func([saved]) -> int32 { return saved; };',
		'    node.data[1] = 90;',
		'    return callback();',
		'}',
	];
	const { program, client } = await fixture(t, lines.join('\n'));
	await client.launch(program);
	const { breakpoints } = await client.request('setBreakpoints', { source: { path: program }, breakpoints: [{ line: 16 }] });
	assert.equal(breakpoints[0].verified, true);
	await client.request('configurationDone');
	assert.equal((await client.event('stopped')).body.reason, 'breakpoint');

	const members = async (variablesReference, page = {}) =>
		(await client.request('variables', { variablesReference, ...page })).variables;
	const locals = async () => {
		const frame = await client.frame();
		const scopes = (await client.request('scopes', { frameId: frame.id })).scopes;
		return Object.fromEntries((await members(scopes[1].variablesReference)).map(variable => [variable.name, variable]));
	};
	const values = await locals();
	const { variablesReference: object } = values.node;
	assert.ok(object > 0);
	assert.equal(values.node.type, 'Node');
	assert.equal(values.node.namedVariables, 3);
	assert.equal(values.alias.variablesReference, object);
	assert.equal(values.empty.value, 'Array(0)');
	assert.equal(values.empty.variablesReference, 0);
	assert.equal(values.absent.value, 'null');
	assert.equal(values.absent.variablesReference, 0);
	assert.equal(values.saved.type, 'int32');
	const fields = Object.fromEntries((await members(object, { filter: 'named' })).map(variable => [variable.name, variable]));
	assert.equal(fields.inherited.value, '12');
	assert.equal(fields.next.variablesReference, object);
	assert.deepEqual(await members(object, { filter: 'indexed' }), []);
	assert.equal(fields.data.indexedVariables, 3);
	const array = fields.data.variablesReference;
	const page = await members(array, { filter: 'indexed', start: 1, count: 1 });
	assert.deepEqual(page.map(({ name, value }) => ({ name, value })), [{ name: '[1]', value: '20' }]);
	assert.deepEqual(await members(array, { start: 100, count: 5 }), []);
	assert.equal(values.pair.indexedVariables, 2);
	const tuple = await members(values.pair.variablesReference);
	assert.equal(tuple[1].variablesReference, array);
	assert.equal(tuple[0].type, 'Point');
	assert.equal(tuple[0].namedVariables, 2);
	assert.deepEqual((await members(tuple[0].variablesReference)).map(({ name, value }) => ({ name, value })),
		[{ name: 'x', value: '2' }, { name: 'y', value: '3' }]);
	assert.deepEqual((await members(values.callback.variablesReference)).map(({ name, value }) => ({ name, value })),
		[{ name: '[0]', value: '41' }]);

	const after = client.messages.length;
	await client.request('next', { threadId: 1 });
	await client.event('stopped', after);
	const stale = await client.reply('variables', { variablesReference: array });
	assert.equal(stale.success, false);
	assert.match(stale.body.error.variables.message, /no longer available/);
	const current = await locals();
	assert.notEqual(current.node.variablesReference, object);
	const updatedFields = await members(current.node.variablesReference);
	const updatedArray = updatedFields.find(field => field.name === 'data').variablesReference;
	assert.equal((await members(updatedArray, { start: 1, count: 1 }))[0].value, '90');
	await client.request('continue', { threadId: 1 });
	assert.equal((await client.event('exited')).body.exitCode, 41);
	await client.event('terminated');
});
