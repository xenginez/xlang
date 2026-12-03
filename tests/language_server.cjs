const assert = require('node:assert/strict');
const { spawn, spawnSync } = require('node:child_process');
const { once } = require('node:events');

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
	{ jsonrpc: '2.0', id: 'unknown', method: 'textDocument/unknown', params: {} },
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
assert.equal(output[1].result.capabilities.textDocumentSync.change, 2);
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
function exchange(requests, status = 0) {
	const result = spawnSync(process.argv[2], ['--stdio'], { input: Buffer.concat(requests.map(frame)), timeout: 10000 });
	assert.ifError(result.error);
	assert.equal(result.status, status, result.stderr.toString());
	const messages = decode(result.stdout);
	return { messages, stderr: result.stderr.toString(), replies: new Map(messages.filter(item => 'id' in item).map(item => [item.id, item])) };
}
const request = (id, method, params) => ({ jsonrpc: '2.0', id, method, params });
const position = (line, character) => ({ line, character });
const span = (line, from, to) => ({ start: position(line, from), end: position(line, to) });
const onDocument = (id, method, uri, params = {}) => request(id, 'textDocument/' + method, { textDocument: { uri }, ...params });
const changeDocument = (uri, version, ...contentChanges) => notification('textDocument/didChange', {
	textDocument: { uri, version }, contentChanges,
});
try {
	fs.writeFileSync(dependencyPath, helper);
	const requests = [
		messages[1], open(root, source.join('\n')), open(dependency, '\n\n' + helper),
		definition(10, 'pick'), definition(11, 'value'), definition(12, 'baseline'), definition(13, 'extra'),
		notification('textDocument/didClose', { textDocument: { uri: dependency } }),
		definition(14, 'extra'), definition(15, 'emoji'),
		onDocument(16, 'typeDefinition', root, { position: position(11, source[11].indexOf('box')) }),
		onDocument(17, 'definition', root, { position: position(10, source[10].indexOf('Counter')) }),
		messages.at(-2), messages.at(-1),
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
	assert.deepEqual(replies.get(15), location(root, 11, source[11].indexOf('emoji'), 'emoji'));
	assert.deepEqual(replies.get(16), location(root, 2, source[2].indexOf('Counter'), 'Counter'));
	assert.deepEqual(replies.get(17), replies.get(16));

	const folder = pathToFileURL(directory).href;
	const untitled = 'untitled:Untitled-1';
	const outline = [
		'import "./helper file.x" as dep;',
		'/* Comment 😀',
		'   second line */',
		'namespace utilities {',
		'    func sum(a: int32, b: int32) -> int32 {',
		'        return a + b;',
		'    }',
		'}',
		'func main() -> int32 {',
		'    var count = dep.extra(4);',
		'    return utilities.sum(count, 2);',
		'}',
	];
	const call = outline[10].indexOf('sum');
	const count = outline[10].indexOf('count');
	const declaration = outline[9].indexOf('count');
	const signature = outline[10].indexOf(',') + 1;
	const features = exchange([
		request('early', 'textDocument/hover', {}),
		request('init', 'initialize', { capabilities: { textDocument: {
			documentSymbol: { hierarchicalDocumentSymbolSupport: true }, foldingRange: { lineFoldingOnly: true },
		} }, workspaceFolders: [{ uri: folder, name: 'test' }] }),
		notification('initialized', {}),
		open(root, outline.join('\r\n')),
		onDocument('hover', 'hover', root, { position: position(10, count) }),
		onDocument('definition', 'definition', root, { position: position(10, count) }),
		onDocument('refs', 'references', root, { position: position(10, call), context: { includeDeclaration: true } }),
		onDocument('highlights', 'documentHighlight', root, { position: position(10, count) }),
		onDocument('prepare', 'prepareRename', root, { position: position(10, count) }),
		onDocument('rename', 'rename', root, { position: position(10, count), newName: 'total' }),
		onDocument('conflict', 'rename', root, { position: position(10, count), newName: 'a' }),
		onDocument('rename-function', 'prepareRename', root, { position: position(10, call) }),
		onDocument('hints', 'inlayHint', root, { range: { start: position(9, 0), end: position(10, 0) } }),
		onDocument('outline', 'documentSymbol', root),
		request('workspace', 'workspace/symbol', { query: 'extra' }),
		onDocument('folding', 'foldingRange', root),
		onDocument('selection', 'selectionRange', root, { positions: [position(10, count)] }),
		onDocument('link', 'documentLink', root),
		onDocument('signatures', 'signatureHelp', root, { position: position(10, signature) }),
		onDocument('completion', 'completion', root, { position: position(9, outline[9].indexOf('extra') + 2) }),
		onDocument('semantic', 'semanticTokens/full', root),
		onDocument('semantic-range', 'semanticTokens/range', root, { range: span(10, count, count + 5) }),
		onDocument('format', 'formatting', root, { options: { tabSize: 2, insertSpaces: true } }),
		onDocument('format-range', 'rangeFormatting', root, { options: { tabSize: 2, insertSpaces: true }, range: span(4, 0, outline[4].length) }),
		onDocument('params', 'definition', root, { position: position(-1, 0) }),
		changeDocument(root, 2, { range: span(10, count, count + 5), text: 'unknown' }),
		changeDocument(root, 3, { range: span(10, count, count + 7), text: 'count' }),
		open(dependency, 'public func extra(n: int32) -> int32 { return missing; }'),
		notification('textDocument/didClose', { textDocument: { uri: dependency } }),
		open(untitled, '\uFEFFfunc main() { var text = "😀"; }\rfunc helper() {}'),
		changeDocument(untitled, 2, { range: span(0, 27, 29), text: 'ab' }, { range: span(1, 5, 11), text: 'renamed' }),
		onDocument('untitled', 'documentSymbol', untitled),
		request('end', 'shutdown'), request('after', 'workspace/symbol', { query: '' }), notification('exit'),
	]);
	assert.equal(features.stderr, '');
	const item = id => features.replies.get(id).result;
	assert.equal(features.replies.get('early').error.code, -32002);
	assert.equal(features.replies.get('params').error.code, -32602);
	assert.equal(features.replies.get('after').error.code, -32600);
	assert.equal(item('hover').contents.value, 'var count: int32');
	assert.deepEqual(item('definition'), location(root, 9, declaration, 'count'));
	assert.deepEqual(item('refs'), [location(root, 4, outline[4].indexOf('sum'), 'sum'), location(root, 10, call, 'sum')]);
	assert.deepEqual(item('highlights').map(entry => entry.range), [span(9, declaration, declaration + 5), span(10, count, count + 5)]);
	assert.deepEqual(item('prepare'), { range: span(10, count, count + 5), placeholder: 'count' });
	assert.deepEqual(item('rename').changes[root], [span(9, declaration, declaration + 5), span(10, count, count + 5)]
		.map(range => ({ range, newText: 'total' })));
	assert.equal(features.replies.get('conflict').error.code, -32602);
	assert.deepEqual(item('rename-function'), { range: span(10, call, call + 3), placeholder: 'sum' });
	assert.deepEqual(item('hints'), [{ position: position(9, declaration + 5), kind: 1, label: ': int32' }]);
	assert.deepEqual(item('outline').map(entry => entry.name), ['utilities', 'main']);
	assert.equal(item('outline')[0].children[0].name, 'sum');
	assert.deepEqual(item('outline')[0].children[0].selectionRange, item('refs')[0].range);
	assert.deepEqual(item('workspace').map(entry => entry.location), [location(dependency, 0, helper.indexOf('extra'), 'extra')]);
	assert.ok(item('folding').some(entry => entry.kind === 'comment' && entry.startLine === 1 && entry.endLine === 2));
	assert.ok(item('folding').every(entry => entry.startCharacter === undefined));
	assert.deepEqual(item('selection')[0].range, span(10, count, count + 5));
	assert.ok(item('selection')[0].parent);
	assert.equal(item('link')[0].target, dependency);
	assert.equal(item('signatures').activeParameter, 1);
	assert.deepEqual(item('signatures').signatures[0].parameters.map(entry => entry.label), ['a: int32', 'b: int32']);
	assert.deepEqual(item('completion').items.map(entry => entry.label), ['extra']);
	assert.ok(item('semantic').data.length > 100);
	assert.deepEqual(item('semantic-range').data, [10, count, 5, 8, 0]);
	assert.match(item('format')[0].newText, /\r\n {2}func sum.*\r\n {4}return a \+ b;/);
	assert.deepEqual(item('format-range'), [{ range: span(4, 2, 4), newText: '' }]);
	assert.deepEqual(item('untitled').map(entry => entry.name), ['main', 'renamed']);
	assert.equal(item('untitled')[0].selectionRange.start.character, 6);
	assert.equal(item('untitled')[1].selectionRange.start.line, 1);
	const rootPublications = features.messages.filter(message => message.params?.uri === root).map(message => message.params);
	assert.deepEqual(rootPublications.map(entry => entry.version), [1, 2, 3, 3, 3]);
	assert.match(rootPublications[1].diagnostics[0].message, /unknown variable 'unknown'/);
	assert.equal(rootPublications[1].diagnostics[0].code, 'semantic');
	assert.deepEqual(rootPublications[1].diagnostics[0].range, span(10, count, count + 7));
	assert.deepEqual(rootPublications[2].diagnostics, []);
	assert.match(rootPublications[3].diagnostics[0].message, /unknown variable 'missing'/);
	assert.deepEqual(rootPublications[4].diagnostics, []);

	const consumerPath = path.join(directory, 'unopened consumer.x');
	const consumer = pathToFileURL(consumerPath).href;
	const use = ['import "./helper file.x" as dep;', 'func consume() -> int32 { return dep.extra(7); }'];
	const useColumn = use[1].indexOf('extra');
	fs.writeFileSync(consumerPath, use.join('\n'));
	try {
		const extra = outline[9].indexOf('extra');
		const ref = { position: position(9, extra), context: { includeDeclaration: true } };
		const rename = { position: position(9, extra), newName: 'calculate' };
		const project = exchange([
			request('project-init', 'initialize', { capabilities: {}, workspaceFolders: [{ uri: folder, name: 'test' }] }),
			notification('initialized', {}), open(root, outline.join('\n')),
			onDocument('project-refs', 'references', root, ref),
			onDocument('project-rename', 'rename', root, rename),
			open(consumer, use.join('\n').replace('extra(7)', 'extra(calculate)').replace('return', 'var calculate = 7; return')),
			onDocument('project-conflict', 'rename', root, rename),
			changeDocument(consumer, 2, { text: use.join('\n').replace('extra(7)', 'extra(unknown)') }),
			onDocument('project-incomplete', 'rename', root, rename),
			notification('textDocument/didClose', { textDocument: { uri: consumer } }),
			onDocument('project-restored', 'rename', root, rename),
			request('end', 'shutdown'), notification('exit'),
		]);
		assert.deepEqual(project.replies.get('project-refs').result, [
			location(root, 9, extra, 'extra'),
			location(dependency, 0, helper.indexOf('extra'), 'extra'),
			location(consumer, 1, useColumn, 'extra'),
		]);
		const changes = Object.fromEntries([
			[dependency, 0, helper.indexOf('extra')], [root, 9, extra], [consumer, 1, useColumn],
		].map(([uri, line, column]) => [uri, [{ range: span(line, column, column + 5), newText: 'calculate' }]]));
		assert.deepEqual(project.replies.get('project-rename').result, { changes });
		assert.equal(project.replies.get('project-conflict').error.code, -32602);
		assert.equal(project.replies.get('project-incomplete').result, null);
		assert.deepEqual(project.replies.get('project-restored').result, { changes });
	} finally {
		fs.rmSync(consumerPath, { force: true });
	}

	const scopedPath = path.join(directory, 'scoped');
	const providerPath = path.join(scopedPath, 'provider.x');
	const importerPath = path.join(scopedPath, 'importer.x');
	const externalPath = path.join(directory, 'external.x');
	const provider = pathToFileURL(providerPath).href;
	const external = pathToFileURL(externalPath).href;
	const declarationText = 'public func answer() -> int32 { return 42; }';
	const externalText = 'import "./scoped/provider.x" as p; public func consume() -> int32 { return p.answer(); }';
	fs.mkdirSync(scopedPath);
	try {
		fs.writeFileSync(providerPath, declarationText);
		fs.writeFileSync(importerPath, 'import "../external.x" as ext; func main() -> int32 { return ext.consume(); }');
		fs.writeFileSync(externalPath, externalText);
		const positionAtName = position(0, declarationText.indexOf('answer'));
		const boundary = exchange([
			request('scope-init', 'initialize', { capabilities: {}, rootUri: pathToFileURL(scopedPath).href }),
			notification('initialized', {}), open(provider, declarationText),
			onDocument('outside-refs', 'references', provider, { position: positionAtName, context: { includeDeclaration: false } }),
			onDocument('outside-prepare', 'prepareRename', provider, { position: positionAtName }),
			onDocument('outside-rename', 'rename', provider, { position: positionAtName, newName: 'calculate' }),
			open(external, externalText),
			onDocument('opened-rename', 'rename', provider, { position: positionAtName, newName: 'calculate' }),
			request('end', 'shutdown'), notification('exit'),
		]);
		const outside = location(external, 0, externalText.indexOf('answer'), 'answer');
		assert.deepEqual(boundary.replies.get('outside-refs').result, [outside]);
		assert.equal(boundary.replies.get('outside-prepare').result, null);
		assert.equal(boundary.replies.get('outside-rename').result, null);
		assert.deepEqual(boundary.replies.get('opened-rename').result.changes[external], [
			{ range: outside.range, newText: 'calculate' },
		]);
	} finally {
		for (const file of [providerPath, importerPath, externalPath]) fs.rmSync(file, { force: true });
		fs.rmdirSync(scopedPath);
	}

	const editSource = 'func main() { var s = "😀"; }';
	const emoji = editSource.indexOf('😀');
	const transaction = exchange([
		messages[1], open(untitled, editSource),
		changeDocument(untitled, 2, { range: span(0, 0, 4), text: 'oops' }, { range: span(0, emoji + 1, emoji + 2), text: 'x' }),
		changeDocument(untitled, 2, { range: span(0, emoji, emoji + 2), rangeLength: 2, text: 'x' }),
		messages.at(-2), messages.at(-1),
	]);
	assert.match(transaction.stderr, /invalid incremental edit range/);
	assert.deepEqual(transaction.messages.filter(message => message.params?.uri === untitled)
		.map(message => [message.params.version, message.params.diagnostics]), [[1, []], [2, []]]);
	assert.equal(exchange([notification('exit')], 1).messages.length, 0);

	const emptyDiagnostics = require('node:crypto').createHash('sha256').update('[]').digest('hex');
	const pull = exchange([
		request('pull-init', 'initialize', { capabilities: { textDocument: { diagnostic: {} },
			workspace: { diagnostics: { refreshSupport: true } } } }),
		notification('initialized', {}), open(root, outline.join('\n')),
		onDocument('pull-first', 'diagnostic', root), onDocument('pull-unchanged', 'diagnostic', root, { previousResultId: emptyDiagnostics }),
		open(dependency, 'public func extra(n: int32) -> int32 { return bad; }'),
		onDocument('pull-dependency', 'diagnostic', root, { previousResultId: emptyDiagnostics }),
		notification('textDocument/didClose', { textDocument: { uri: dependency } }),
		{ jsonrpc: '2.0', id: 'xl-diagnostics-1', result: null },
		onDocument('pull-clear', 'diagnostic', root), messages.at(-2), messages.at(-1),
	]);
	assert.equal(pull.stderr, '');
	assert.equal(pull.replies.get('pull-init').result.capabilities.diagnosticProvider.interFileDependencies, true);
	assert.deepEqual(pull.replies.get('pull-first').result, { kind: 'full', resultId: emptyDiagnostics, items: [] });
	assert.deepEqual(pull.replies.get('pull-unchanged').result, { kind: 'unchanged', resultId: emptyDiagnostics });
	assert.equal(pull.replies.get('pull-dependency').result.kind, 'full');
	assert.match(pull.replies.get('pull-dependency').result.items[0].message, /unknown variable 'bad'/);
	assert.deepEqual(pull.replies.get('pull-clear').result.items, []);
	assert.deepEqual(pull.messages.filter(message => message.method === 'workspace/diagnostic/refresh').map(message => message.id),
		['xl-diagnostics-1', 'xl-diagnostics-2']);
	assert.ok(pull.messages.every(message => message.method !== 'textDocument/publishDiagnostics'));
} finally {
	fs.rmSync(dependencyPath, { force: true });
	fs.rmdirSync(directory);
}

async function checkDiskChanges() {
	const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'xlang-watched-files-'));
	const providerPath = path.join(folder, 'provider.x');
	const consumerPath = path.join(folder, 'consumer.x');
	const savedPath = path.join(folder, 'saved.x');
	const main = pathToFileURL(path.join(folder, 'main.x')).href;
	const consumer = pathToFileURL(consumerPath).href;
	const saved = pathToFileURL(savedPath).href;
	const source = 'import "./provider.x" as p; func main() -> int32 { return p.answer(); }';
	const consumerSource = 'import "./provider.x" as p; func fromDisk() -> int32 { return p.answer(); }';
	const savedSource = 'func savedSource() {}';
	fs.writeFileSync(providerPath, 'public func answer() -> int32 { return 42; }');

	const child = spawn(process.argv[2], ['--stdio']);
	const closed = once(child, 'close');
	const stdout = child.stdout[Symbol.asyncIterator]();
	const deadline = setTimeout(() => child.kill(), 10000);
	let stderr = '';
	child.stderr.on('data', bytes => { stderr += bytes.toString(); });
	const send = message => child.stdin.write(frame(message));
	const watch = (file, type) => send(notification('workspace/didChangeWatchedFiles', {
		changes: [{ uri: pathToFileURL(file).href, type }],
	}));
	let pending = Buffer.alloc(0);
	async function reply(message) {
		send(message);
		for (;;) {
			const split = pending.indexOf('\r\n\r\n');
			if (split >= 0) {
				const header = /^Content-Length: (\d+)$/.exec(pending.subarray(0, split).toString());
				assert.ok(header);
				const end = split + 4 + Number(header[1]);
				if (pending.length >= end) {
					const [result] = decode(pending.subarray(0, end));
					pending = pending.subarray(end);
					if (result.id === message.id) {
						assert.equal(result.error, undefined);
						return result.result;
					}
					continue;
				}
			}
			const bytes = await stdout.next();
			assert.ok(!bytes.done, stderr || 'Language server exited before replying');
			pending = Buffer.concat([pending, bytes.value]);
		}
	}
	const references = () => reply(onDocument('refs', 'references', main, {
		position: position(0, source.indexOf('answer')), context: { includeDeclaration: false },
	}));
	const symbols = query => reply(request('symbols', 'workspace/symbol', { query }));
	try {
		await reply(request('init', 'initialize', { capabilities: {}, rootUri: pathToFileURL(folder).href }));
		send(notification('initialized', {}));
		send(open(main, source));
		assert.equal((await references()).length, 1);
		assert.deepEqual(await symbols('savedSource'), []);

		send(open(saved, savedSource));
		fs.writeFileSync(savedPath, savedSource);
		send(notification('textDocument/didSave', { textDocument: { uri: saved } }));
		send(notification('textDocument/didClose', { textDocument: { uri: saved } }));
		assert.deepEqual((await symbols('savedSource')).map(item => item.location.uri), [saved]);

		fs.writeFileSync(consumerPath, consumerSource);
		watch(consumerPath, 1);
		assert.ok((await references()).some(item => item.uri === consumer));
		fs.writeFileSync(consumerPath, 'func fromDisk() -> int32 { return 7; }');
		watch(consumerPath, 2);
		assert.deepEqual((await references()).map(item => item.uri), [main]);

		fs.writeFileSync(providerPath, 'public func different() -> int32 { return 42; }');
		watch(providerPath, 2);
		assert.deepEqual(await references(), []);
		fs.unlinkSync(consumerPath);
		watch(consumerPath, 3);
		assert.deepEqual(await symbols('fromDisk'), []);
		await reply(request('finish', 'shutdown'));
		send(notification('exit'));
		child.stdin.end();
		assert.equal((await closed)[0], 0, stderr);
	} finally {
		clearTimeout(deadline);
		child.kill();
		for (const file of [providerPath, consumerPath, savedPath]) fs.rmSync(file, { force: true });
		fs.rmdirSync(folder);
	}
}

checkDiskChanges().catch(error => {
	console.error(error);
	process.exitCode = 1;
});
