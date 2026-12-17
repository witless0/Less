'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');
const { Workspace } = require('../src/model.cjs');
const { Services, position } = require('../src/services.cjs');
const { SemanticIndex, CompilerAnalysis, hash } = require('../src/compiler-analysis.cjs');
const compiler = path.resolve(__dirname, '../../../build/lessc.exe');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

test('semantic hash ignores UTF-8 BOM and handles Unicode', () => {
  assert.equal(hash(''), 'cbf29ce484222325'); assert.equal(hash('\uFEFFПривет🚀'), hash('Привет🚀'));
});
test('real compiler types override heuristic operator inference and bind the selected overload', { skip: !fs.existsSync(compiler) }, () => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'less compiler Юникод '));
  try {
    const filename = path.join(folder, 'main.les'), uri = pathToFileURL(filename).href;
    const text = 'struct P { string operator+(P value) { return "x"; } }; int pick(int value) { return value; } string pick(string value) { return value; } int main() { P a; P b; var text=a+b; var number=pick(7); return text.length() as int; }';
    fs.writeFileSync(filename, 'int main() { return 99; }');
    const workspace = new Workspace([folder]), file = workspace.set(uri, text), services = new Services(workspace);
    const symbol = file.symbols.find(s => s.name === 'text');
    assert.equal(workspace.symbolType(file, symbol, symbol.nameStart).name, 'P');
    const result = spawnSync(compiler, [filename, '--analyze-json', '--source-stdin'], { input: text, encoding: 'utf8', windowsHide: true });
    assert.equal(result.status, 0, result.stderr + result.stdout);
    const index = workspace.semantic = new SemanticIndex(workspace), data = JSON.parse(result.stdout);
    assert.ok(index.accept(uri, data));
    assert.equal(workspace.symbolType(file, symbol, symbol.nameStart).name, 'string');
    const found = services.definitions(uri, position(file, text.indexOf('pick(7)') + 1));
    assert.equal(found.length, 1); assert.equal(found[0].range.start.character, text.indexOf('pick(int'));
    assert.match(services.hover(uri, position(file, text.indexOf('pick(7)') + 1)).contents.value, /int pick\(int value\)/);
    assert.ok(services.completion(uri, position(file, text.indexOf('text.length') + 5)).some(s => s.label === 'length'));
    workspace.set(uri, text + ' '); assert.equal(index.accept(uri, data), false);
    index.clear(); assert.equal(index.snapshots.size, 0);
  } finally { fs.rmSync(folder, { recursive: true, force: true }); }
});
test('dependency buffer hashes reject analysis of outdated imports', () => {
  const workspace = new Workspace(), uri = pathToFileURL(path.resolve('main.les')).href;
  workspace.set(uri, 'int main() { return 0; }');
  const index = new SemanticIndex(workspace);
  const data = { schemaVersion: 1, positionEncoding: 'utf-16', files: [{ path: path.resolve('main.les'), contentHash: hash('old text') }], symbols: [], expressions: [] };
  assert.equal(index.accept(uri, data), false); assert.equal(index.snapshots.size, 0);
});
test('nested canonical types and contextual self references resolve to the local record', () => {
  const workspace = new Workspace(), uri = pathToFileURL(path.resolve('self.les')).href;
  const file = workspace.set(uri, 'class List<T> { struct Node<U> { U value; this* next; &this alias; }; };');
  const nested = workspace.typeSymbol(file, { name: 'List::Node' });
  assert.equal(nested.name, 'Node'); assert.equal(nested.parent.name, 'List');
  const next = nested.members.find(s => s.name === 'next');
  const type = workspace.symbolType(file, next, next.nameStart);
  assert.equal(type.name, 'List::Node'); assert.equal(type.pointer, true); assert.equal(type.args[0].name, 'U');
  assert.equal(workspace.typeSymbol(file, type), nested);
  const alias = nested.members.find(s => s.name === 'alias');
  assert.equal(workspace.symbolType(file, alias, alias.nameStart).reference, true);
});
test('generic member signatures use compiler-instantiated parameter types', { skip: !fs.existsSync(compiler) }, () => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'less generic signature '));
  try {
    const filename = path.join(folder, 'main.les'), uri = pathToFileURL(filename).href;
    const text = 'import std.array; int main() { Array<int> items; items.push(7); return 0; }';
    const workspace = new Workspace([folder]), file = workspace.set(uri, text), services = new Services(workspace);
    const result = spawnSync(compiler, [filename, '--analyze-json', '--source-stdin', '-I', path.resolve(__dirname, '../../../library')], { input: text, encoding: 'utf8', windowsHide: true });
    assert.equal(result.status, 0, result.stderr + result.stdout);
    workspace.semantic = new SemanticIndex(workspace); assert.ok(workspace.semantic.accept(uri, JSON.parse(result.stdout)));
    const signatures = services.signatureHelp(uri, position(file, text.indexOf('push(7') + 5));
    assert.match(signatures.signatures[0].label, /push\(int value\)/);
    assert.match(signatures.signatures[0].parameters[0].label, /int value/);
  } finally { fs.rmSync(folder, { recursive: true, force: true }); }
});
test('compiler resolves generic extension method arguments independently from the receiver', { skip: !fs.existsSync(compiler) }, () => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'less generic extension '));
  try {
    const filename = path.join(folder, 'main.les'), uri = pathToFileURL(filename).href;
    const text = 'class Box<T> {}; extension<T> const Box<T> { U echo<U>(U value) { return value; } }; int main() { Box<string> box; return box.echo<int>(7); }';
    const workspace = new Workspace([folder]), file = workspace.set(uri, text), services = new Services(workspace);
    const result = spawnSync(compiler, [filename, '--analyze-json', '--source-stdin'], { input: text, encoding: 'utf8', windowsHide: true });
    assert.equal(result.status, 0, result.stderr + result.stdout);
    workspace.semantic = new SemanticIndex(workspace); assert.ok(workspace.semantic.accept(uri, JSON.parse(result.stdout)));
    const signatures = services.signatureHelp(uri, position(file, text.indexOf('echo<int>(7') + 10));
    assert.match(signatures.signatures[0].label, /int echo\(int value\)/);
    const definitions = services.definitions(uri, position(file, text.indexOf('echo<int>') + 1));
    assert.equal(definitions[0].range.start.character, text.indexOf('echo<U>'));
  } finally { fs.rmSync(folder, { recursive: true, force: true }); }
});
test('compiler-backed aliases retain source definitions and memory constructor signatures', { skip: !fs.existsSync(compiler) }, () => {
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'less alias memory '));
  try {
    const filename=path.join(folder,'main.les'),uri=pathToFileURL(filename).href;
    const text='import std.memory as memory; struct Vector2<T> { T x; T y; }; export type Vec2f=Vector2<float>; int main() { Vec2f value(3.0f,4.0f); Vec2f* p=unsafe memory.create<Vec2f>(3.0f,4.0f); unsafe memory.dispose(p); return 0; }';
    const workspace=new Workspace([folder]),file=workspace.set(uri,text),services=new Services(workspace);
    const result=spawnSync(compiler,[filename,'--analyze-json','--source-stdin','-I',path.resolve(__dirname,'../../../library')],{input:text,encoding:'utf8',windowsHide:true});
    assert.equal(result.status,0,result.stderr+result.stdout);
    workspace.semantic=new SemanticIndex(workspace);assert.ok(workspace.semantic.accept(uri,JSON.parse(result.stdout)));
    const definitions=services.definitions(uri,position(file,text.indexOf('Vec2f value')+2));
    assert.equal(definitions[0].range.start.character,text.indexOf('Vec2f='));
    const signatures=services.signatureHelp(uri,position(file,text.indexOf('create<Vec2f>(3.0f')+'create<Vec2f>('.length));
    assert.match(signatures.signatures[0].label,/float x, float y/);
  } finally { fs.rmSync(folder,{recursive:true,force:true}); }
});
test('background analysis uses unsaved stdin, respects trust and discards invalidated versions', { skip: !fs.existsSync(compiler), timeout: 10000 }, async () => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'less semantic runner '));
  const filename = path.join(folder, 'main.les'), uri = pathToFileURL(filename).href;
  let version = 1, text = 'int main() { return absent; }', published = [];
  const workspace = new Workspace([folder]); workspace.set(uri, text);
  const document = { uri, get version() { return version; }, getText: () => text };
  const runner = new CompilerAnalysis(workspace, { get: () => document, all: () => [document] }, (root, diagnostics) => { if (root) published.push(diagnostics); }, () => {});
  try {
    runner.configure({ compilerPath: compiler }, false); runner.schedule(uri); await delay(400);
    assert.equal(published.length, 0);
    runner.configure({ compilerPath: compiler }, true);
    for (let i = 0; i < 60 && !published.length; i++) await delay(50);
    assert.match(published[0][0].message, /unknown identifier/);
    runner.invalidate(); text = 'int main() { return 0; }'; version++; workspace.set(uri, text); published = [];
    runner.schedule(uri);
    for (let i = 0; i < 60 && !published.length; i++) await delay(50);
    assert.deepEqual(published, [[]]); assert.equal(fs.existsSync(filename), false);
  } finally { runner.dispose(); fs.rmSync(folder, { recursive: true, force: true }); }
});
