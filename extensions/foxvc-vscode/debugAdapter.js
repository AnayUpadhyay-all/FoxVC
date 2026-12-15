#!/usr/bin/env node
/**
 * FoxVC Debug Adapter Protocol (DAP) Server (debugAdapter.js)
 * Zero-dependency DAP implementation supporting breakpoints, step-over,
 * continue, call stack, and live variable inspection via `foxvc`.
 */

const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');

let seq = 1;
let buf = Buffer.alloc(0);

function sendMsg(obj) {
    obj.seq = seq++;
    const body = Buffer.from(JSON.stringify(obj), 'utf8');
    const hdr = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, 'utf8');
    process.stdout.write(Buffer.concat([hdr, body]));
}

function sendResponse(req, body = {}, success = true, message = undefined) {
    const resp = { type: 'response', request_seq: req.seq, command: req.command, success, body };
    if (message) resp.message = message;
    sendMsg(resp);
}

function sendEvent(event, body = {}) {
    sendMsg({ type: 'event', event, body });
}

function getFoxvcBin() {
    const localBin = path.join(os.homedir(), '.local', 'bin', 'foxvc');
    return fs.existsSync(localBin) ? localBin : 'foxvc';
}

const state = {
    program: '',
    lines: [],
    breakpoints: new Set(),
    pc: 1, // 1-based line number
    vars: {},
    stopOnEntry: false,
    terminated: false,
    foxvc: getFoxvcBin(),
};

function findNextExecLine(fromLine) {
    let l = fromLine;
    while (l <= state.lines.length) {
        const raw = state.lines[l - 1];
        const trimmed = raw.trim();
        if (trimmed && !trimmed.startsWith('#') && !trimmed.startsWith('//') &&
            !/^act\s+/.test(trimmed) && !/^fuse\s+/.test(trimmed) && !/^mold\s+/.test(trimmed)) {
            return l;
        }
        l++;
    }
    return -1;
}

function runProgramUpTo(targetLine) {
    // Execute program prefix up to targetLine (including top-level defs) to capture stdout & vars
    const prefix = state.lines.slice(0, targetLine).join('\n');
    const varNames = new Set();
    for (let i = 0; i < targetLine; i++) {
        const m = state.lines[i].match(/^\s*(?:lock\s+|shift\s+)?([A-Za-z_]\w*)(?:\s*:\s*\w+)?\s*=/);
        if (m) varNames.add(m[1]);
    }
    const probes = [...varNames].map((v) => `say "__FOX_VAR__${v}=" + ${v}`).join('\n');
    const tmpFile = path.join(os.tmpdir(), `foxvc_dap_${process.pid}.fox`);
    fs.writeFileSync(tmpFile, prefix + '\n' + probes + '\n', 'utf8');
    const res = spawnSync(state.foxvc, ['run', tmpFile], {
        cwd: path.dirname(state.program),
        encoding: 'utf8',
    });
    try { fs.unlinkSync(tmpFile); } catch {}

    const outLines = (res.stdout || '').split('\n');
    const newVars = {};
    const userOut = [];
    for (const line of outLines) {
        if (line.startsWith('__FOX_VAR__')) {
            const eq = line.indexOf('=');
            if (eq > 11) newVars[line.slice(11, eq)] = line.slice(eq + 1);
        } else if (line !== '') {
            userOut.push(line);
        }
    }
    state.vars = newVars;
    if (res.stderr && res.stderr.trim()) {
        sendEvent('output', { category: 'stderr', output: res.stderr });
    }
    return userOut;
}

function finishRun() {
    if (state.terminated) return;
    state.terminated = true;
    const res = spawnSync(state.foxvc, ['run', state.program], {
        cwd: path.dirname(state.program),
        encoding: 'utf8',
    });
    if (res.stdout) sendEvent('output', { category: 'stdout', output: res.stdout });
    if (res.stderr) sendEvent('output', { category: 'stderr', output: res.stderr });
    sendEvent('terminated');
}

function stepOrContinue(singleStep) {
    if (state.terminated) return;
    let next = findNextExecLine(state.pc);
    if (next < 0) {
        finishRun();
        return;
    }
    if (!singleStep) {
        while (next > 0 && !state.breakpoints.has(next)) {
            next = findNextExecLine(next + 1);
        }
        if (next < 0) {
            finishRun();
            return;
        }
    }
    state.pc = next;
    runProgramUpTo(state.pc);
    sendEvent('stopped', { reason: singleStep ? 'step' : 'breakpoint', threadId: 1 });
}

function handleRequest(req) {
    switch (req.command) {
        case 'initialize':
            sendResponse(req, {
                supportsConfigurationDoneRequest: true,
                supportsEvaluateForHovers: true,
            });
            sendEvent('initialized');
            break;

        case 'launch':
            state.program = (req.arguments && req.arguments.program) || '';
            state.stopOnEntry = !!(req.arguments && req.arguments.stopOnEntry);
            if (!state.program || !fs.existsSync(state.program)) {
                sendResponse(req, {}, false, `Program not found: ${state.program}`);
                sendEvent('terminated');
                return;
            }
            state.lines = fs.readFileSync(state.program, 'utf8').split(/\r?\n/);
            state.pc = 1;
            sendResponse(req);
            break;

        case 'setBreakpoints': {
            const bps = (req.arguments && req.arguments.breakpoints) || [];
            state.breakpoints = new Set(bps.map((b) => b.line));
            sendResponse(req, {
                breakpoints: bps.map((b) => ({ verified: true, line: b.line })),
            });
            break;
        }

        case 'configurationDone':
            sendResponse(req);
            if (state.stopOnEntry) {
                const first = findNextExecLine(1);
                if (first > 0) {
                    state.pc = first;
                    sendEvent('stopped', { reason: 'entry', threadId: 1 });
                } else {
                    finishRun();
                }
            } else {
                stepOrContinue(false);
            }
            break;

        case 'threads':
            sendResponse(req, { threads: [{ id: 1, name: 'FoxVM Main Thread' }] });
            break;

        case 'stackTrace':
            sendResponse(req, {
                stackFrames: [{
                    id: 1,
                    name: path.basename(state.program),
                    source: { name: path.basename(state.program), path: state.program },
                    line: state.pc,
                    column: 1,
                }],
                totalFrames: 1,
            });
            break;

        case 'scopes':
            sendResponse(req, {
                scopes: [{ name: 'Locals', variablesReference: 1, expensive: false }],
            });
            break;

        case 'variables':
            sendResponse(req, {
                variables: Object.entries(state.vars).map(([name, value]) => ({
                    name,
                    value: String(value),
                    variablesReference: 0,
                })),
            });
            break;

        case 'evaluate': {
            const expr = (req.arguments && req.arguments.expression) || '';
            const val = Object.prototype.hasOwnProperty.call(state.vars, expr) ? state.vars[expr] : '';
            sendResponse(req, { result: String(val), variablesReference: 0 });
            break;
        }

        case 'next':
            sendResponse(req);
            state.pc++;
            stepOrContinue(true);
            break;

        case 'continue':
            sendResponse(req, { allThreadsContinued: true });
            state.pc++;
            stepOrContinue(false);
            break;

        case 'disconnect':
            state.terminated = true;
            sendResponse(req);
            process.exit(0);
            break;

        default:
            sendResponse(req);
            break;
    }
}

process.stdin.on('data', (chunk) => {
    buf = Buffer.concat([buf, chunk]);
    while (true) {
        const sep = buf.indexOf('\r\n\r\n');
        if (sep < 0) break;
        const hdr = buf.slice(0, sep).toString('utf8');
        const m = hdr.match(/Content-Length:\s*(\d+)/i);
        if (!m) { buf = buf.slice(sep + 4); continue; }
        const len = parseInt(m[1], 10);
        if (buf.length < sep + 4 + len) break;
        const body = buf.slice(sep + 4, sep + 4 + len).toString('utf8');
        buf = buf.slice(sep + 4 + len);
        try {
            handleRequest(JSON.parse(body));
        } catch {}
    }
});
