/**
 * FoxVC VS Code / VSCodium Extension Controller (extension.js)
 * Features:
 *   - Run, Build, Lint, Format, Test, REPL commands & context menus
 *   - Pure C `foxvc lsp` client (diagnostics, hover, go-to-definition, completion)
 *   - Built-in DAP debugger (`foxvc` debug type)
 */

const vscode = require('vscode');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawn } = require('child_process');

function getFoxvcBin() {
    const localBin = path.join(os.homedir(), '.local', 'bin', 'foxvc');
    return fs.existsSync(localBin) ? localBin : 'foxvc';
}

async function resolveTargetFile(uri) {
    let filePath = uri && uri.fsPath ? uri.fsPath : null;
    if (!filePath && vscode.window.activeTextEditor) {
        filePath = vscode.window.activeTextEditor.document.fileName;
    }
    if (!filePath) {
        vscode.window.showErrorMessage('No FoxVC (.fox) file selected.');
        return null;
    }
    const openDoc = vscode.workspace.textDocuments.find((d) => d.fileName === filePath);
    if (openDoc && openDoc.isDirty) {
        await openDoc.save();
    }
    return filePath;
}

function runInFoxTerminal(cmd, cwd) {
    let terminal = vscode.window.terminals.find((t) => t.name === 'FoxVC');
    if (!terminal) {
        terminal = vscode.window.createTerminal({ name: 'FoxVC', cwd });
    }
    terminal.show(true);
    if (cwd) {
        terminal.sendText(`cd "${cwd}" && ${cmd}`);
    } else {
        terminal.sendText(cmd);
    }
}

class FoxLspClient {
    constructor(foxvcBin, diagnostics) {
        this.foxvcBin = foxvcBin;
        this.diagnostics = diagnostics;
        this.proc = null;
        this.buf = Buffer.alloc(0);
        this.nextId = 1;
        this.pending = new Map();
    }

    start() {
        if (this.proc) return;
        this.proc = spawn(this.foxvcBin, ['lsp'], { stdio: ['pipe', 'pipe', 'ignore'] });
        this.proc.stdout.on('data', (chunk) => this._onData(chunk));
        this.proc.on('exit', () => { this.proc = null; });
        this.request('initialize', { processId: process.pid, rootUri: null, capabilities: {} }).catch(() => {});
    }

    stop() {
        if (this.proc) {
            try { this.notify('exit', {}); } catch {}
            this.proc.kill();
            this.proc = null;
        }
    }

    _send(obj) {
        if (!this.proc || !this.proc.stdin.writable) return;
        const body = Buffer.from(JSON.stringify(obj), 'utf8');
        const hdr = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, 'utf8');
        this.proc.stdin.write(Buffer.concat([hdr, body]));
    }

    notify(method, params) {
        this._send({ jsonrpc: '2.0', method, params });
    }

    request(method, params) {
        const id = this.nextId++;
        return new Promise((resolve) => {
            const timer = setTimeout(() => {
                this.pending.delete(id);
                resolve(null);
            }, 2000);
            this.pending.set(id, (res) => {
                clearTimeout(timer);
                resolve(res);
            });
            this._send({ jsonrpc: '2.0', id, method, params });
        });
    }

    _onData(chunk) {
        this.buf = Buffer.concat([this.buf, chunk]);
        while (true) {
            const sep = this.buf.indexOf('\r\n\r\n');
            if (sep < 0) break;
            const hdr = this.buf.slice(0, sep).toString('utf8');
            const m = hdr.match(/Content-Length:\s*(\d+)/i);
            if (!m) { this.buf = this.buf.slice(sep + 4); continue; }
            const len = parseInt(m[1], 10);
            if (this.buf.length < sep + 4 + len) break;
            const body = this.buf.slice(sep + 4, sep + 4 + len).toString('utf8');
            this.buf = this.buf.slice(sep + 4 + len);
            try {
                const msg = JSON.parse(body);
                if (msg.id !== undefined && this.pending.has(msg.id)) {
                    const cb = this.pending.get(msg.id);
                    this.pending.delete(msg.id);
                    cb(msg.result);
                } else if (msg.method === 'textDocument/publishDiagnostics' && msg.params) {
                    const uri = vscode.Uri.parse(msg.params.uri);
                    const diags = (msg.params.diagnostics || []).map((d) => {
                        const r = new vscode.Range(
                            d.range.start.line, d.range.start.character,
                            d.range.end.line, d.range.end.character
                        );
                        return new vscode.Diagnostic(r, d.message, vscode.DiagnosticSeverity.Error);
                    });
                    this.diagnostics.set(uri, diags);
                }
            } catch {}
        }
    }
}

function activate(context) {
    const foxvc = getFoxvcBin();
    const diagnostics = vscode.languages.createDiagnosticCollection('foxvc');
    const lsp = new FoxLspClient(foxvc, diagnostics);
    lsp.start();

    const syncDoc = (doc) => {
        if (doc && doc.languageId === 'foxvc') {
            lsp.notify('textDocument/didChange', {
                textDocument: { uri: doc.uri.toString(), version: doc.version },
                contentChanges: [{ text: doc.getText() }],
            });
        }
    };

    vscode.workspace.textDocuments.forEach(syncDoc);
    context.subscriptions.push(
        diagnostics,
        vscode.workspace.onDidOpenTextDocument(syncDoc),
        vscode.workspace.onDidChangeTextDocument((e) => syncDoc(e.document)),
        vscode.workspace.onDidSaveTextDocument(syncDoc)
    );

    const selector = { language: 'foxvc', scheme: 'file' };
    context.subscriptions.push(
        vscode.languages.registerHoverProvider(selector, {
            async provideHover(doc, pos) {
                const res = await lsp.request('textDocument/hover', {
                    textDocument: { uri: doc.uri.toString() },
                    position: { line: pos.line, character: pos.character },
                });
                if (!res || !res.contents) return null;
                return new vscode.Hover(new vscode.MarkdownString(res.contents.value));
            },
        }),
        vscode.languages.registerDefinitionProvider(selector, {
            async provideDefinition(doc, pos) {
                const res = await lsp.request('textDocument/definition', {
                    textDocument: { uri: doc.uri.toString() },
                    position: { line: pos.line, character: pos.character },
                });
                if (!res || !res.uri) return null;
                return new vscode.Location(
                    vscode.Uri.parse(res.uri),
                    new vscode.Range(res.range.start.line, res.range.start.character, res.range.end.line, res.range.end.character)
                );
            },
        }),
        vscode.languages.registerCompletionItemProvider(selector, {
            async provideCompletionItems(doc, pos) {
                const res = await lsp.request('textDocument/completion', {
                    textDocument: { uri: doc.uri.toString() },
                    position: { line: pos.line, character: pos.character },
                });
                if (!Array.isArray(res)) return [];
                return res.map((it) => new vscode.CompletionItem(
                    it.label,
                    it.kind === 14 ? vscode.CompletionItemKind.Keyword : vscode.CompletionItemKind.Function
                ));
            },
        })
    );

    // DAP Debugger registration
    context.subscriptions.push(
        vscode.debug.registerDebugAdapterDescriptorFactory('foxvc', {
            createDebugAdapterDescriptor() {
                return new vscode.DebugAdapterExecutable('node', [path.join(__dirname, 'debugAdapter.js')]);
            },
        }),
        vscode.debug.registerDebugConfigurationProvider('foxvc', {
            resolveDebugConfiguration(_folder, config) {
                if (!config.type && !config.request && !config.name) {
                    const ed = vscode.window.activeTextEditor;
                    if (ed && ed.document.languageId === 'foxvc') {
                        config.type = 'foxvc';
                        config.name = 'Debug FoxVC File';
                        config.request = 'launch';
                        config.program = '${file}';
                        config.stopOnEntry = true;
                    }
                }
                return config;
            },
        })
    );

    context.subscriptions.push(
        vscode.commands.registerCommand('foxvc.run', async (uri) => {
            const filePath = await resolveTargetFile(uri);
            if (filePath) runInFoxTerminal(`"${foxvc}" run "${filePath}"`, path.dirname(filePath));
        }),
        vscode.commands.registerCommand('foxvc.debug', async (uri) => {
            const filePath = await resolveTargetFile(uri);
            if (!filePath) return;
            await vscode.debug.startDebugging(undefined, {
                type: 'foxvc',
                name: 'Debug FoxVC File',
                request: 'launch',
                program: filePath,
                stopOnEntry: true,
            });
        }),
        vscode.commands.registerCommand('foxvc.build', async (uri) => {
            const filePath = await resolveTargetFile(uri);
            if (filePath) runInFoxTerminal(`"${foxvc}" build "${filePath}"`, path.dirname(filePath));
        }),
        vscode.commands.registerCommand('foxvc.lint', async (uri) => {
            const filePath = await resolveTargetFile(uri);
            if (filePath) runInFoxTerminal(`"${foxvc}" lint "${filePath}"`, path.dirname(filePath));
        }),
        vscode.commands.registerCommand('foxvc.format', async (uri) => {
            const filePath = await resolveTargetFile(uri);
            if (!filePath) return;
            const proc = spawn(foxvc, ['fmt', filePath, '-w']);
            let stderr = '';
            proc.stderr.on('data', (d) => { stderr += d.toString(); });
            proc.on('close', (code) => {
                if (code === 0) vscode.window.showInformationMessage('FoxVC: Formatted cleanly.');
                else vscode.window.showErrorMessage(`FoxVC fmt failed: ${stderr || `exit ${code}`}`);
            });
        }),
        vscode.commands.registerCommand('foxvc.test', (uri) => {
            const ws = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
            const cwd = uri && uri.fsPath ? path.dirname(uri.fsPath) : (ws ? ws.uri.fsPath : os.homedir());
            runInFoxTerminal(`"${foxvc}" test`, cwd);
        }),
        vscode.commands.registerCommand('foxvc.repl', () => {
            const ws = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
            runInFoxTerminal(`"${foxvc}"`, ws ? ws.uri.fsPath : os.homedir());
        }),
        { dispose: () => lsp.stop() }
    );
}

function deactivate() {}

module.exports = { activate, deactivate };
