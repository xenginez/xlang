'use strict';

const path = require('node:path');
const vscode = require('vscode');
const { LanguageClient } = require('vscode-languageclient/node');

const { XlangDebugSession } = require('./debug-session');
const { findTool } = require('./toolchain');

let activeLanguageServer;

function activate(context) {
	const output = vscode.window.createOutputChannel('xlang Language Server');
	const languageServer = new LanguageServer(output);
	activeLanguageServer = languageServer;
	context.subscriptions.push(output, languageServer);
	context.subscriptions.push(vscode.workspace.onDidOpenTextDocument(document => {
		if (document.languageId === 'xlang') {
			languageServer.start(document.uri);
		}
	}));
	context.subscriptions.push(vscode.workspace.onDidChangeConfiguration(event => {
		if (event.affectsConfiguration('xlang.xlPath')) {
			languageServer.restart();
		}
	}));
	const current = vscode.window.activeTextEditor?.document;
	const source = current?.languageId === 'xlang' ? current :
		vscode.workspace.textDocuments.find(document => document.languageId === 'xlang');
	if (source) {
		languageServer.start(source.uri);
	}

	context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider('xlang', {
		resolveDebugConfiguration(folder, config) {
			if (config.program) {
				return config;
			}
			const document = vscode.window.activeTextEditor?.document;
			if (document?.uri.scheme === 'file' && ['.x', '.xmod'].includes(path.extname(document.fileName).toLowerCase())) {
				return { name: 'Debug xlang', type: 'xlang', request: 'launch', ...config, program: document.fileName };
			}
			void vscode.window.showErrorMessage('Open an xlang source file or set program in launch.json.');
			return undefined;
		},
	}));
	context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory('xlang', {
		createDebugAdapterDescriptor(session) {
			const scope = session.workspaceFolder?.uri;
			const getTool = name => findTool(name,
				vscode.workspace.getConfiguration('xlang', scope).get(name + 'Path'), scope?.fsPath);
			return new vscode.DebugAdapterInlineImplementation(new XlangDebugSession(scope?.fsPath, getTool));
		},
	}));
}

class LanguageServer {
	constructor(output) {
		this.output = output;
		this.operation = Promise.resolve();
	}

	start(uri) {
		if (this.disposed || this.uri) {
			return;
		}
		this.uri = uri;
		this.enqueue(() => this.launch());
	}

	async launch() {
		if (this.disposed) {
			return;
		}
		const folder = vscode.workspace.getWorkspaceFolder(this.uri) ?? vscode.workspace.workspaceFolders?.[0];
		const scope = folder?.uri ?? this.uri;
		try {
			const executable = findTool('xl', vscode.workspace.getConfiguration('xlang', scope).get('xlPath'), folder?.uri.fsPath);
			this.watcher = vscode.workspace.createFileSystemWatcher('**/*.{x,xmod}');
			this.client = new LanguageClient('xlang', 'xlang Language Server',
				{ command: executable, args: ['--stdio'], options: { cwd: folder?.uri.fsPath } },
				{ documentSelector: [{ scheme: 'file', language: 'xlang' }, { scheme: 'untitled', language: 'xlang' }],
					synchronize: { fileEvents: this.watcher },
					outputChannel: this.output });
			await this.client.start();
		} catch (error) {
			this.watcher?.dispose();
			this.watcher = undefined;
			this.output.appendLine(error.message);
			if (!this.disposed) {
				void vscode.window.showWarningMessage('xlang language server: ' + error.message);
			}
		}
	}

	enqueue(action) {
		this.operation = this.operation.then(action).catch(error => this.output.appendLine(error.message));
	}

	async stopClient() {
		try {
			if (this.client) {
				const client = this.client;
				this.client = undefined;
				await client.dispose();
			}
		} finally {
			this.watcher?.dispose();
			this.watcher = undefined;
		}
	}

	restart() {
		if (!this.disposed && this.uri) {
			this.enqueue(async () => {
				await this.stopClient();
				await this.launch();
			});
		}
	}

	dispose() {
		if (!this.disposed) {
			this.disposed = true;
			this.enqueue(() => this.stopClient());
		}
		return this.operation;
	}
}

function deactivate() {
	return activeLanguageServer?.dispose();
}

module.exports = { activate, deactivate };
