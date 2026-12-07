'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { StringDecoder } = require('node:string_decoder');
const { compilerPath, stopTree } = require('./diagnostics.cjs');
const { toPath } = require('./model.cjs');
const { parse } = require('./syntax.cjs');
const { offsetAt, position } = require('./services.cjs');

function hash(text) {
  let value = 14695981039346656037n;
  for (const byte of Buffer.from(text.replace(/^\uFEFF/, ''), 'utf8')) value = BigInt.asUintN(64, (value ^ BigInt(byte)) * 1099511628211n);
  return value.toString(16).padStart(16, '0');
}
function samePosition(a, b) { return a.line === b.line && a.character === b.character; }
class SemanticIndex {
  constructor(workspace) { this.workspace = workspace; this.snapshots = new Map(); }
  clear() { this.snapshots.clear(); }
  accept(root, data) {
    if (data.schemaVersion !== 1 || data.positionEncoding !== 'utf-16' || !Array.isArray(data.files) || !Array.isArray(data.symbols) || !Array.isArray(data.expressions)) return false;
    for (const source of data.files) {
      const uri = this.workspace.uriForPath(source.path);
      let file = this.workspace.files.get(uri);
      if (!file) {
        try { file = parse(fs.readFileSync(source.path, 'utf8').replace(/^\uFEFF/, ''), uri); } catch { return false; }
        this.workspace.files.set(uri, file);
      }
      if (hash(file.text) !== source.contentHash) return false;
    }
    const symbols = new Map(data.symbols.map(s => [s.id, s]));
    this.snapshots.set(root, { ...data, symbols });
    return true;
  }
  occurrence(file, offset) {
    if (!Number.isFinite(offset)) return null;
    const pos = position(file, offset);
    for (const snapshot of [...this.snapshots.values()].reverse()) {
      const found = snapshot.expressions.find(e => this.workspace.uriForPath(e.path) === file.uri && samePosition(e.range.start, pos) && !e.deferred);
      if (found) return { ...found, declaration: snapshot.symbols.get(found.target) };
    }
    return null;
  }
  symbol(file, symbol) {
    const pos = position(file, symbol.nameStart);
    for (const snapshot of [...this.snapshots.values()].reverse()) for (const candidate of snapshot.symbols.values())
      if (this.workspace.uriForPath(candidate.path) === file.uri && samePosition(candidate.range.start, pos) && candidate.type?.name !== 'unknown') return candidate;
    return null;
  }
  binding(file, offset) {
    const occurrence = this.occurrence(file, offset), d = occurrence?.declaration;
    if (!d) return null;
    const uri = this.workspace.uriForPath(d.path), target = this.workspace.files.get(uri);
    if (!target) return null;
    const start = offsetAt(target, d.range.start);
    const parsed = target.symbols.find(s => s.nameStart === start);
    return parsed ? { ...parsed, type: occurrence.type, compilerSignature: occurrence.signature || d.signature,
      modifiers: d.static && !parsed.modifiers?.includes('static') ? [...(parsed.modifiers || []), 'static'] : parsed.modifiers,
      params: occurrence.parameters ? occurrence.parameters.map(p => ({ name: p.name, type: p.type, default: p.optional ? '...' : undefined })) : parsed.params,
      declaration: parsed } : null;
  }
}
class CompilerAnalysis {
  constructor(workspace, documents, publish, log) {
    this.workspace = workspace; this.documents = documents; this.publish = publish; this.log = log;
    this.index = workspace.semantic = new SemanticIndex(workspace);
    this.config = {}; this.trusted = false; this.queue = new Map(); this.timers = new Map(); this.epoch = 0;
  }
  configure(config, trusted) {
    this.config = config; this.trusted = trusted;
    this.invalidate();
    if (trusted) for (const document of this.documents.all()) this.schedule(document.uri);
  }
  invalidate() {
    this.epoch++; this.index.clear(); this.queue.clear();
    for (const timer of this.timers.values()) clearTimeout(timer);
    this.timers.clear(); stopTree(this.running);
    this.publish(null, null);
  }
  schedule(uri) {
    if (this.disposed || !this.trusted || !toPath(uri)) return;
    clearTimeout(this.timers.get(uri));
    this.timers.set(uri, setTimeout(() => { this.timers.delete(uri); const doc = this.documents.get(uri); if (doc) this.queue.set(uri, doc.version); this.drain(); }, 300));
  }
  drain() {
    if (this.running || !this.queue.size || this.disposed || !this.trusted) return;
    const [uri, version] = this.queue.entries().next().value; this.queue.delete(uri);
    const document = this.documents.get(uri), filename = toPath(uri), epoch = this.epoch;
    if (!document || document.version !== version) return this.drain();
    const args = [filename, '--analyze-json', '--source-stdin'];
    for (const root of [...this.workspace.libraryRoots, ...this.workspace.roots]) args.push('-I', root);
    const child = this.running = spawn(compilerPath(this.config, this.workspace.roots, uri), args, { cwd: path.dirname(filename), windowsHide: true, shell: false, stdio: ['pipe', 'pipe', 'pipe'] });
    let output = '', failed = false; const decoder = new StringDecoder('utf8');
    const timer = setTimeout(() => { failed = true; stopTree(child); }, Math.max(1000, Math.min(60000, this.config.diagnostics?.timeout || 15000)));
    child.stdout.on('data', chunk => { output += decoder.write(chunk); if (output.length > 16 * 1024 * 1024) { failed = true; stopTree(child); } });
    child.stderr.resume(); child.stdin.on('error', () => {});
    child.on('error', error => { failed = true; this.log(`Less semantic analysis unavailable: ${error.message}`); });
    child.on('close', () => {
      clearTimeout(timer); this.running = null;
      if (!failed && !this.disposed && this.trusted && epoch === this.epoch && this.documents.get(uri)?.version === version) {
        try { const data = JSON.parse(output + decoder.end()); if (this.index.accept(uri, data)) this.publish(uri, data.diagnostics || []); }
        catch { /* Older compilers and incomplete JSON retain the tolerant parser. */ }
      }
      this.drain();
    });
    child.stdin.end(document.getText());
  }
  dispose() { this.disposed = true; this.invalidate(); }
}
module.exports = { CompilerAnalysis, SemanticIndex, hash };
