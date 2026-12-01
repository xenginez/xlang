const assert = require('node:assert/strict');
const { spawnSync } = require('node:child_process');

function frame(message) {
	const body = typeof message === 'string' ? message : JSON.stringify(message);
	return Buffer.from('Content-Length: ' + Buffer.byteLength(body) + '\r\n\r\n' + body);
}

function notification(method, params) {
	return { jsonrpc: '2.0', method, params };
}

function decode(buffer) {
	const messages = [];
	while (buffer.length) {
		const split = buffer.indexOf('\r\n\r\n');
		assert.ok(split >= 0, buffer.toString());
		const header = /^Content-Length: (\d+)$/.exec(buffer.subarray(0, split).toString());
		assert.ok(header);
		const end = split + 4 + Number(header[1]);
		assert.ok(end <= buffer.length);
		messages.push(JSON.parse(buffer.subarray(split + 4, end).toString('utf8')));
		buffer = buffer.subarray(end);
	}
	return messages;
}

const uri = 'file:///not-on-disk/%E6%B5%8B%E8%AF%95.x';
const valid = 'func main() { var text = "😀"; }';
const invalid = valid.replace(';', '; @');
const change = (version, text) => notification('textDocument/didChange', {
	textDocument: { uri, version },
	contentChanges: [{ text }],
});
const messages = [
	'{"jsonrpc":',
	{ jsonrpc: '2.0', id: 0, method: 'initialize', params: { capabilities: {} } },
	notification('initialized', {}),
	JSON.stringify(notification('textDocument/didOpen', {
		textDocument: { uri, languageId: 'xlang', version: 1, text: invalid },
	})).replace('😀', '\\ud83d\\ude00'),
	change(2, valid),
	change(1, invalid),
	change(3, 'func main() { return }'),
	notification('textDocument/didClose', { textDocument: { uri } }),
	change(4, invalid),
	{ jsonrpc: '2.0', id: 'unknown', method: 'textDocument/references', params: {} },
	{ jsonrpc: '2.0', id: 1, method: 'shutdown' },
	notification('exit'),
];

const run = spawnSync(process.argv[2], ['--stdio'], { input: Buffer.concat(messages.map(frame)), timeout: 10000 });
assert.ifError(run.error);
assert.equal(run.status, 0, run.stderr.toString());
assert.equal(run.stderr.length, 0, run.stderr.toString());
const output = decode(run.stdout);
assert.equal(output.length, 8);
assert.equal(output[0].error.code, -32700);
assert.equal(output[1].id, 0);
assert.equal(output[1].result.capabilities.textDocumentSync.change, 1);
assert.equal(output[1].result.capabilities.definitionProvider, true);
const publications = output.slice(2, 6);
for (const message of publications) {
	assert.equal(message.method, 'textDocument/publishDiagnostics');
	assert.equal(message.params.uri, uri);
}
assert.deepEqual(publications.map(({params}) => params.version), [1, 2, 3, 3]);
const [scan] = publications[0].params.diagnostics;
assert.equal(scan.code, 'scan');
assert.match(scan.message, /unexpected character/);
assert.deepEqual(scan.range, {
	start: { line: 0, character: invalid.indexOf('@') },
	end: { line: 0, character: invalid.indexOf('@') + 1 },
});
assert.deepEqual(publications[1].params.diagnostics, []);
assert.ok(publications[2].params.diagnostics.some(item => item.code === 'parse'));
assert.deepEqual(publications[3].params.diagnostics, []);
assert.equal(output[6].id, 'unknown');
assert.equal(output[6].error.code, -32601);
assert.deepEqual(output[7], { jsonrpc: '2.0', id: 1, result: null });

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'xlang-definitions-'));
const root = pathToFileURL(path.join(directory, 'example.x')).href;
const dependencyPath = path.join(directory, 'helper file.x');
const dependency = pathToFileURL(dependencyPath).href;
const helper = 'public func extra(n: int32) -> int32 { return n; }';
const source = [
	'import "./helper file.x" as dep;',
	'namespace numbers {',
	'    class Counter {',
	'        public func value() -> int32 { return 3; }',
	'    }',
	'    func baseline() -> int32 { return 4; }',
	'}',
	'func pick(n: int32) -> int32 { return n; }',
	'func pick(n: string) -> int32 { return 0; }',
	'func main() -> int32 {',
	'    var box = numbers.Counter();',
	'    var emoji = "😀"; return pick(40) + box.value() + numbers.baseline() + dep.extra(1);',
	'}',
];
const open = (uri, text) => notification('textDocument/didOpen', {
	textDocument: { uri, languageId: 'xlang', version: 1, text },
});
const definition = (id, name) => ({
	jsonrpc: '2.0', id, method: 'textDocument/definition',
	params: { textDocument: { uri: root }, position: { line: 11, character: source[11].indexOf(name) } },
});
const location = (uri, line, start, name) => ({
	uri, range: { start: { line, character: start }, end: { line, character: start + name.length } },
});
try {
	fs.writeFileSync(dependencyPath, helper);
	const requests = [
		messages[1], open(root, source.join('\n')), open(dependency, '\n\n' + helper),
		definition(10, 'pick'), definition(11, 'value'), definition(12, 'baseline'), definition(13, 'extra'),
		notification('textDocument/didClose', { textDocument: { uri: dependency } }),
		definition(14, 'extra'), definition(15, 'emoji'), messages.at(-2), messages.at(-1),
	];
	const result = spawnSync(process.argv[2], ['--stdio'], { input: Buffer.concat(requests.map(frame)), timeout: 10000 });
	assert.ifError(result.error);
	assert.equal(result.status, 0, result.stderr.toString());
	assert.equal(result.stderr.length, 0, result.stderr.toString());
	const replies = new Map(decode(result.stdout).filter(item => 'id' in item).map(item => [item.id, item.result]));
	assert.deepEqual(replies.get(10), location(root, 7, source[7].indexOf('pick'), 'pick'));
	assert.deepEqual(replies.get(11), location(root, 3, source[3].indexOf('value'), 'value'));
	assert.deepEqual(replies.get(12), location(root, 5, source[5].indexOf('baseline'), 'baseline'));
	assert.deepEqual(replies.get(13), location(dependency, 2, helper.indexOf('extra'), 'extra'));
	assert.deepEqual(replies.get(14), location(dependency, 0, helper.indexOf('extra'), 'extra'));
	assert.equal(replies.get(15), null);
} finally {
	fs.rmSync(dependencyPath, { force: true });
	fs.rmdirSync(directory);
}
