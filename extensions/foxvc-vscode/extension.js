/**
 * FoxVC VS Code / VSCodium Extension Controller (extension.js)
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

function activate(context) {
    const foxvc = getFoxvcBin();

    const runDisposable = vscode.commands.registerCommand('foxvc.run', async (uri) => {
        const filePath = await resolveTargetFile(uri);
        if (!filePath) return;
        runInFoxTerminal(`"${foxvc}" run "${filePath}"`, path.dirname(filePath));
    });

    const buildDisposable = vscode.commands.registerCommand('foxvc.build', async (uri) => {
        const filePath = await resolveTargetFile(uri);
        if (!filePath) return;
        runInFoxTerminal(`"${foxvc}" build "${filePath}"`, path.dirname(filePath));
    });

    const lintDisposable = vscode.commands.registerCommand('foxvc.lint', async (uri) => {
        const filePath = await resolveTargetFile(uri);
        if (!filePath) return;
        runInFoxTerminal(`"${foxvc}" lint "${filePath}"`, path.dirname(filePath));
    });

    const formatDisposable = vscode.commands.registerCommand('foxvc.format', async (uri) => {
        const filePath = await resolveTargetFile(uri);
        if (!filePath) return;
        const proc = spawn(foxvc, ['fmt', filePath, '-w']);
        let stderr = '';
        proc.stderr.on('data', (d) => { stderr += d.toString(); });
        proc.on('close', (code) => {
            if (code === 0) {
                vscode.window.showInformationMessage('FoxVC: Formatted cleanly.');
            } else {
                vscode.window.showErrorMessage(`FoxVC fmt failed: ${stderr || `exit ${code}`}`);
            }
        });
    });

    const testDisposable = vscode.commands.registerCommand('foxvc.test', (uri) => {
        const wsFolder = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
        const cwd = uri && uri.fsPath ? path.dirname(uri.fsPath) : (wsFolder ? wsFolder.uri.fsPath : os.homedir());
        runInFoxTerminal(`"${foxvc}" test`, cwd);
    });

    const replDisposable = vscode.commands.registerCommand('foxvc.repl', () => {
        const wsFolder = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
        const cwd = wsFolder ? wsFolder.uri.fsPath : os.homedir();
        runInFoxTerminal(`"${foxvc}"`, cwd);
    });

    context.subscriptions.push(
        runDisposable,
        buildDisposable,
        lintDisposable,
        formatDisposable,
        testDisposable,
        replDisposable
    );
}

function deactivate() {}

module.exports = { activate, deactivate };
