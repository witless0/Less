'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { StringDecoder } = require('node:string_decoder');
const { pathToFileURL } = require('node:url');
const { toPath, inside } = require('./model.cjs');
const { range } = require('./services.cjs');

function compilerPath(config, roots, uri) {
  const filename = toPath(uri), root = roots.find(root => filename && inside(filename, root)) || roots[0];
  if (config.compilerPath) {
    const expanded = config.compilerPath.replaceAll('${workspaceFolder}', root || '');
    if (path.isAbsolute(expanded)) return path.normalize(expanded);
    if (expanded.includes('/') || expanded.includes('\\')) return root ? path.resolve(root, expanded) : expanded;
    return expanded;
  }
  for (const folder of roots) for (const relative of ['build/lessc.exe', 'cmake-build-debug/lessc.exe', 'lessc.exe', 'build/lessc', 'lessc']) {
    const candidate = path.resolve(folder, relative); if (fs.existsSync(candidate)) return candidate;
  }
  return process.platform === 'win32' ? 'lessc.exe' : 'lessc';
}
function parseDiagnostics(stderr, fallbackUri, files, reportUnparsed = true) {
  const result = new Map(); let current;
  for (const line of stderr.split(/\r?\n/)) {
    const match = /^(.*?):(\d+):(\d+):\s*(?:fatal )?(error|warning|note):\s*(.*)$/.exec(line);
    if (match) {
      const filename = match[1]; let uri;
      try { uri = pathToFileURL(path.resolve(filename)).href; } catch { uri = fallbackUri; }
      const resolvedPath = toPath(uri);
      if (resolvedPath) for (const [candidateUri] of files) {
        const candidatePath = toPath(candidateUri);
        if (candidatePath && (process.platform === 'win32' ? candidatePath.toLowerCase() === resolvedPath.toLowerCase() : candidatePath === resolvedPath)) { uri = candidateUri; break; }
      }
      const file = files.get(uri), row = Math.max(0, +match[2] - 1), rawColumn = Math.max(0, +match[3] - 1);
      // lessc locations are UTF-8 byte columns; LSP uses UTF-16 code units.
      const sourceLine = file?.text.split(/\r?\n/)[row] || '';
      const bytes = Buffer.from(sourceLine, 'utf8');
      const character = sourceLine ? bytes.subarray(0, Math.min(rawColumn, bytes.length)).toString('utf8').length : rawColumn;
      current = { range: { start: { line: row, character }, end: { line: row, character: character + 1 } }, severity: match[4] === 'warning' ? 2 : match[4] === 'note' ? 3 : 1, source: 'lessc', message: match[5] };
      if (match[4] === 'note') { current = null; continue; }
      const list = result.get(uri) || []; list.push(current); result.set(uri, list);
    } else if (current && /^\s+[^|^]/.test(line) && !/^\s*\d+\s*\|/.test(line)) current.message += '\n' + line.trim();
  }
  if (reportUnparsed && !result.size && stderr.trim()) result.set(fallbackUri, [{ range: { start: { line: 0, character: 0 }, end: { line: 0, character: 1 } }, severity: 1, source: 'lessc', message: stderr.trim().slice(0, 4000) }]);
  return result;
}
function stopTree(child) {
  if (!child?.pid || child.exitCode !== null) return;
  if (process.platform === 'win32') {
    const killer = spawn('taskkill.exe', ['/PID', String(child.pid), '/T', '/F'], { windowsHide: true, stdio: 'ignore', shell: false });
    killer.on('error', () => child.kill());
  } else child.kill('SIGTERM');
}
class CompilerChecks {
  constructor(workspace, documents, publish, log) { this.workspace = workspace; this.documents = documents; this.publish = publish; this.log = log; this.running = null; this.busy = false; this.queue = new Map(); this.config = {}; this.trusted = false; this.disposed = false; }
  configure(config, trusted) { this.config = config; this.trusted = trusted; if (!trusted || config.diagnostics?.mode === 'off') { this.queue.clear(); stopTree(this.running?.child); } }
  invalidate(uri) { this.queue.delete(uri); if (this.running?.uri === uri) stopTree(this.running.child); }
  check(uri, force = false) { if (this.disposed || !this.trusted || (!force && this.config.diagnostics?.mode === 'off')) return; const document = this.documents.get(uri); if (!document || !toPath(uri)) return; this.queue.set(uri, document.version); this.drain(); }
  async drain() {
    if (this.busy || !this.queue.size || this.disposed) return;
    this.busy = true;
    const [uri, version] = this.queue.entries().next().value; this.queue.delete(uri);
    const document = this.documents.get(uri), filename = toPath(uri);
    const again = () => { this.busy = false; return this.drain(); };
    if (!document || document.version !== version || !filename) return again();
    try { if ((await fs.promises.readFile(filename, 'utf8')).replace(/^\uFEFF/, '') !== document.getText().replace(/^\uFEFF/, '')) { this.log('Save the file to run lessc diagnostics.'); return again(); } } catch { return again(); }
    if (this.disposed || !this.trusted || this.documents.get(uri)?.version !== version) return again();
    const compiler = compilerPath(this.config, this.workspace.roots, uri);
    const args = [filename, '--check'];
    for (const root of [...this.workspace.libraryRoots, ...this.workspace.roots]) args.push('-I', root);
    if (this.config.backendPath) args.push('--backend', this.config.backendPath);
    const child = spawn(compiler, args, { cwd: path.dirname(filename), windowsHide: true, shell: false, stdio: ['ignore', 'ignore', 'pipe'] });
    this.running = { uri, child }; let stderr = '', timedOut = false, failed = false;
    const decoder = new StringDecoder('utf8');
    const timer = setTimeout(() => { timedOut = true; stopTree(child); }, Math.max(1000, Math.min(60000, this.config.diagnostics?.timeout || 15000)));
    child.stderr.on('data', buffer => { stderr += decoder.write(buffer); if (stderr.length > 1024 * 1024) stopTree(child); });
    child.on('error', error => { failed = true; this.log(`Cannot run ${compiler}: ${error.message}. Configure lessLanguage.compilerPath.`); });
    child.on('close', code => {
      clearTimeout(timer); this.running = null; this.busy = false;
      stderr += decoder.end();
      if (!this.disposed && this.documents.get(uri)?.version === version && this.trusted && !failed) {
        if (timedOut) this.log(`lessc check timed out for ${filename}; increase lessLanguage.diagnostics.timeout if needed.`);
        else if (code !== null) this.publish(uri, parseDiagnostics(stderr || (code ? 'lessc check failed.' : ''), uri, this.workspace.files, code !== 0));
      }
      this.drain();
    });
  }
  dispose() { this.disposed = true; this.queue.clear(); stopTree(this.running?.child); }
}
function syntaxDiagnostics(file) {
  return file.errors.slice(0, 80).map(error => ({ range: range(file, error.start, Math.max(error.start + 1, error.end)), message: error.message, severity: 1, source: 'Less syntax' }));
}
module.exports = { CompilerChecks, compilerPath, parseDiagnostics, syntaxDiagnostics, stopTree };
