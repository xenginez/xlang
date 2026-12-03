'use strict';

const assert = require('node:assert/strict');
const { setTimeout: delay } = require('node:timers/promises');
const vscode = require('vscode');

async function until(check, message) {
	const deadline = Date.now() + 15000;
	while (Date.now() < deadline) {
		const result = check();
		if (result) {
			return result;
		}
		await delay(100);
	}
	throw new Error(message);
}

exports.run = async function run() {
	const folder = vscode.workspace.workspaceFolders[0];
	const source = vscode.Uri.joinPath(folder.uri, 'debug.x');
	const document = await vscode.workspace.openTextDocument(source);
	assert.equal(document.languageId, 'xlang');
	const editor = await vscode.window.showTextDocument(document);
	const extension = vscode.extensions.getExtension('xenginez.xlang');
	await extension.activate();

	const last = document.lineCount - 1;
	const end = document.lineAt(last).range.end;
	await editor.edit(edit => edit.insert(end, '\n@'));
	await until(() => vscode.languages.getDiagnostics(source).some(diagnostic => diagnostic.source === 'xl'),
		'xl did not publish diagnostics for the unsaved file.');
	await editor.edit(edit => edit.delete(new vscode.Range(end, document.lineAt(last + 1).range.end)));
	await until(() => !vscode.languages.getDiagnostics(source).some(diagnostic => diagnostic.source === 'xl'),
		'xl did not clear its diagnostics.');
	const lines = document.getText().split(/\r?\n/);
	const printLine = lines.findIndex(line => line.includes('io.println'));
	const definitions = await vscode.commands.executeCommand('vscode.executeDefinitionProvider',
		source, new vscode.Position(printLine, lines[printLine].indexOf('println')));
	assert.ok(definitions.some(location => (location.targetUri ?? location.uri).path.endsWith('/io.x')),
		'Go to Definition did not resolve std.io.println.');
	const callLine = lines.findIndex(line => line.includes('runner.run('));
	const method = await vscode.commands.executeCommand('vscode.executeDefinitionProvider',
		source, new vscode.Position(callLine, lines[callLine].indexOf('run(')));
	assert.ok(method.some(location => (location.targetUri ?? location.uri).fsPath === source.fsPath &&
		(location.targetSelectionRange ?? location.range).start.line === 3),
		'Go to Definition did not resolve the class method.');
	const hover = await vscode.commands.executeCommand('vscode.executeHoverProvider',
		source, new vscode.Position(callLine, lines[callLine].indexOf('run(')));
	assert.ok(hover.some(item => item.contents.some(content => content.value.includes('Runner.run'))),
		'Hover did not show the resolved method signature.');
	const symbols = await vscode.commands.executeCommand('vscode.executeDocumentSymbolProvider', source);
	assert.ok(symbols.some(item => item.name === 'sample'), 'The document outline did not include the namespace.');

	const messages = [];
	const tracker = vscode.debug.registerDebugAdapterTrackerFactory('xlang', {
		createDebugAdapterTracker() {
			return { onDidSendMessage(message) { messages.push(message); } };
		},
	});
	const breakpoint = new vscode.SourceBreakpoint(new vscode.Location(source, new vscode.Position(printLine, 0)));
	vscode.debug.addBreakpoints([breakpoint]);
	try {
		assert.ok(await vscode.debug.startDebugging(folder, {
			name: 'xlang integration test', type: 'xlang', request: 'launch', program: source.fsPath,
		}));
		await until(() => messages.some(message => message.event === 'stopped' && message.body.reason === 'breakpoint'),
			'VS Code did not stop at the source breakpoint.\n' + JSON.stringify(messages));
		const session = vscode.debug.activeDebugSession;
		assert.equal(session.type, 'xlang');
		const { stackFrames } = await session.customRequest('stackTrace', { threadId: 1, levels: 1 });
		assert.equal(stackFrames[0].line, printLine + 1);
		assert.equal(stackFrames[0].name, 'sample.Runner.run');
		const { scopes } = await session.customRequest('scopes', { frameId: stackFrames[0].id });
		const locals = scopes.find(scope => scope.name === 'Locals');
		const { variables } = await session.customRequest('variables', { variablesReference: locals.variablesReference });
		assert.equal(variables.find(variable => variable.name === 'total').value, '42');
		await session.customRequest('continue', { threadId: 1 });
		await until(() => messages.find(message => message.event === 'terminated'), 'The xlang debug session did not finish.');
		assert.ok(messages.some(message => message.event === 'output' && message.body.output.includes('smoke')));
	} finally {
		vscode.debug.removeBreakpoints([breakpoint]);
		await vscode.debug.stopDebugging();
		tracker.dispose();
	}
	console.log('VS Code extension host verified xl diagnostics, navigation, hover, outline and xd source debugging.');
};
