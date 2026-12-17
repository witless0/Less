'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn, spawnSync } = require('node:child_process');
const { position, offsetAt } = require('../src/services.cjs');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
test('real stdio LSP lifecycle, index, incremental edits, providers and close', { timeout: 20000 }, async () => {
  const folder = await fs.mkdtemp(path.join(os.tmpdir(), 'less lsp Юникод '));
  const serverPath = process.env.LESS_TEST_SERVER || path.resolve(__dirname, '../dist/server.cjs');
  const child = spawn(process.execPath, [serverPath, '--stdio'], { windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'] });
  let buffer = Buffer.alloc(0), sequence = 0, stderr = ''; const pending = new Map(), notifications = [];
  child.stderr.on('data', value => { stderr += value; });
  const exit = new Promise(resolve => child.on('exit', code => resolve(code)));
  child.stdout.on('data', bytes => {
    buffer = Buffer.concat([buffer, bytes]);
    while (true) {
      const end = buffer.indexOf('\r\n\r\n'); if (end < 0) break;
      const length = /Content-Length:\s*(\d+)/i.exec(buffer.subarray(0, end).toString())?.[1];
      assert.ok(length, buffer.toString()); const size = Number(length); if (buffer.length < end + 4 + size) break;
      const value = JSON.parse(buffer.subarray(end + 4, end + 4 + size).toString('utf8')); buffer = buffer.subarray(end + 4 + size);
      if (value.id !== undefined && pending.has(value.id)) { const handler = pending.get(value.id); pending.delete(value.id); clearTimeout(handler.timer); value.error ? handler.reject(new Error(JSON.stringify(value.error))) : handler.resolve(value.result); }
      else notifications.push(value);
    }
  });
  const send = value => { const body = Buffer.from(JSON.stringify({ jsonrpc: '2.0', ...value })); child.stdin.write(`Content-Length: ${body.length}\r\n\r\n`); child.stdin.write(body); };
  const request = (method, params) => new Promise((resolve, reject) => { const id = ++sequence; const timer = setTimeout(() => reject(new Error(`Timeout ${method}: ${stderr}`)), 7000); pending.set(id, { resolve, reject, timer }); send({ id, method, params }); });
  const notify = (method, params) => send({ method, params });
  try {
    const uri = pathToFileURL(path.join(folder, 'main.les')).href;
    const initialized = await request('initialize', { processId: process.pid, rootUri: pathToFileURL(folder).href, capabilities: { workspace: { workspaceFolders: true }, textDocument: { completion: { completionItem: { snippetSupport: true } } } }, workspaceFolders: [{ uri: pathToFileURL(folder).href, name: 'test' }], initializationOptions: { stdlibPath: path.resolve(path.dirname(serverPath), '../stdlib'), settings: { trusted: false } } });
    assert.equal(initialized.capabilities.hoverProvider, true); assert.equal(initialized.capabilities.renameProvider.prepareProvider, true);
    notify('initialized', {});
    for (let i = 0; i < 50; i++) { if ((await request('workspace/symbol', { query: 'uString' })).length) break; await delay(40); }
    let source = 'import std.array;\nint main(){ string emoji="🚀"; Array<int> numbers; numbers. }';
    await fs.writeFile(path.join(folder, 'main.les'), source);
    notify('textDocument/didOpen', { textDocument: { uri, languageId: 'less-lang', version: 1, text: source } });
    const at = source.lastIndexOf('numbers.') + 'numbers.'.length;
    const completions = await request('textDocument/completion', { textDocument: { uri }, position: position({ text: source }, at) });
    assert.ok(completions.some(item => item.label === 'push' && item.detail.includes('int value')));
    const definition = await request('textDocument/definition', { textDocument: { uri }, position: position({ text: source }, at - 3) }); assert.equal(definition[0].uri, uri);
    const symbols = await request('textDocument/documentSymbol', { textDocument: { uri } }); assert.ok(symbols.some(s => s.name === 'main'));
    const semantics = await request('textDocument/semanticTokens/full', { textDocument: { uri } }); assert.ok(semantics.data.length);
    const hints = await request('textDocument/inlayHint', { textDocument: { uri }, range: { start: { line: 0, character: 0 }, end: { line: 10, character: 0 } } }); assert.ok(Array.isArray(hints));
    const editOffset = source.indexOf('string emoji');
    notify('textDocument/didChange', { textDocument: { uri, version: 2 }, contentChanges: [{ range: { start: position({ text: source }, editOffset), end: position({ text: source }, editOffset + 6) }, text: 'var' }] });
    source = source.slice(0, editOffset) + 'var' + source.slice(editOffset + 6);
    const hover = await request('textDocument/hover', { textDocument: { uri }, position: position({ text: source }, source.indexOf('emoji') + 2) }); assert.match(hover.contents.value, /string emoji/);
    const check = await request('less/check', { uri }); assert.equal(check.enabled, false);
    const compilerPath = process.env.LESS_TEST_COMPILER || path.resolve(__dirname, '../../../build/lessc.exe');
    if (await fs.access(compilerPath).then(() => true, () => false)) {
      assert.deepEqual(initialized.capabilities.codeActionProvider.codeActionKinds, ['quickfix']);
      notify('workspace/didChangeConfiguration', { settings: { lessLanguage: { trusted: true, compilerPath,
        diagnostics: { mode: 'off' } } } });
      source = [
        'exception ReadError<T> { T value; }; exception Other {};',
        'int read() throws (ReadError<int>, Other) { throw ReadError<int>(7); }',
        'int load() throws Other { # 🚀',
        '    return read();',
        '}'
      ].join('\r\n');
      notify('textDocument/didChange', { textDocument: { uri, version: 3 }, contentChanges: [{ text: source }] });
      const waitForProblem = async (version, code = 'S_UNHANDLED_ERROR') => {
        for (let i = 0; i < 100; i++) {
          const problem = notifications.flatMap(n => n.params?.version === version ? n.params.diagnostics || [] : [])
            .find(item => item.code === code);
          if (problem) return problem;
          await delay(40);
        }
        assert.fail(JSON.stringify(notifications.slice(-10).filter(n => n.method === 'textDocument/publishDiagnostics')));
      };
      const diagnostic = await waitForProblem(3);
      assert.deepEqual(diagnostic.data.errorTypes, ['ReadError<int>']);
      const params = { textDocument: { uri }, range: diagnostic.range, context: { diagnostics: [diagnostic] } };
      const actions = await request('textDocument/codeAction', params);
      assert.deepEqual(actions.map(action => action.title), ['Handle with catch (panic stub)', 'Propagate with throws']);
      const verifyEdit = (action, version) => {
        const [change] = action.edit.documentChanges;
        assert.deepEqual(change.textDocument, { uri, version });
        const edits = change.edits.map(edit => ({ ...edit, from: offsetAt({ text: source }, edit.range.start),
          to: offsetAt({ text: source }, edit.range.end) })).sort((a, b) => b.from - a.from);
        const fixed = edits.reduce((text, edit) => text.slice(0, edit.from) + edit.newText + text.slice(edit.to), source);
        const result = spawnSync(compilerPath, [path.join(folder, 'main.les'), '--analyze-json', '--source-stdin',
          '-I', path.resolve(__dirname, '../../../library')], { input: fixed, encoding: 'utf8', windowsHide: true,
          maxBuffer: 16 * 1024 * 1024 });
        if (result.status !== 0) {
          const details = result.error || (result.stdout ? JSON.parse(result.stdout).diagnostics : result.stderr);
          assert.fail(fixed + '\n' + JSON.stringify(details));
        }
        return fixed;
      };
      const handled = verifyEdit(actions[0], 3);
      assert.match(handled, /extern "runtime\.core" \{ void ___panic/);
      assert.doesNotMatch(handled, /import std\.internal\.core/);
      verifyEdit(actions[1], 3);
      notify('textDocument/didChange', { textDocument: { uri, version: 4 }, contentChanges: [{ text: 'int main(){return 0;}' }] });
      assert.deepEqual(await request('textDocument/codeAction', params), []);
      source = 'import { readSaveChecked } from std.save;\nstring load() { return readSaveChecked("slot.sav", 1); }';
      notify('textDocument/didChange', { textDocument: { uri, version: 5 }, contentChanges: [{ text: source }] });
      const indirect = await waitForProblem(5);
      assert.deepEqual(indirect.data.imports, { 'std.io': ['FileNotFound', 'FileReadError'], 'std.save': ['InvalidSave'] });
      const withImports = await request('textDocument/codeAction', { ...params, range: indirect.range, context: { diagnostics: [indirect] } });
      assert.equal(withImports.length, 2);
      withImports.forEach(action => verifyEdit(action, 5));
      source = 'exception E {}; exception Other {}; struct Box { int operator+=(int n) throws E { throw E(); } }; ' +
        'int run() { Box b; try { return b += 1; } catch (Other e) { return 0; } }';
      notify('textDocument/didChange', { textDocument: { uri, version: 6 }, contentChanges: [{ text: source }] });
      const operatorError = await waitForProblem(6);
      assert.match(operatorError.message, /operator \+=/);
      const chain = await request('textDocument/codeAction', { ...params, range: operatorError.range, context: { diagnostics: [operatorError] } });
      assert.equal(chain[0].title, 'Add catch to try (panic stub)');
      chain.forEach(action => verifyEdit(action, 6));
      source = 'unsafe int read() { return 7; } int main() { return read(); }';
      notify('textDocument/didChange', { textDocument: { uri, version: 7 }, contentChanges: [{ text: source }] });
      const unsafe = await waitForProblem(7, 'S_UNSAFE_REQUIRED');
      const unsafeFix = await request('textDocument/codeAction', { ...params, range: unsafe.range, context: { diagnostics: [unsafe] } });
      assert.equal(unsafeFix[0].title, 'Mark statement unsafe');
      verifyEdit(unsafeFix[0], 7);
      source = 'async int answer() { return 7; } async int main() { var job = answer(); return job.get() + 1; }';
      notify('textDocument/didChange', { textDocument: { uri, version: 8 }, contentChanges: [{ text: source }] });
      const blocking = await waitForProblem(8, 'W_BLOCKING_TASK_GET');
      const awaitFix = await request('textDocument/codeAction', { ...params, range: blocking.range,
        context: { diagnostics: [blocking] } });
      assert.equal(awaitFix[0].title, 'Replace Task.get() with await');
      assert.match(verifyEdit(awaitFix[0], 8), /\(await job\) \+ 1/);
      source = 'int main() { int bits = 1; return bits << 32; }';
      notify('textDocument/didChange', { textDocument: { uri, version: 9 }, contentChanges: [{ text: source }] });
      const shift = await waitForProblem(9, 'W_SHIFT_COUNT');
      assert.equal(shift.severity, 2);
      assert.equal(shift.range.start.character, source.indexOf('32'));
      source = 'int echo(int value) { return value; } int main() { return echo(5000000004); }';
      notify('textDocument/didChange', { textDocument: { uri, version: 10 }, contentChanges: [{ text: source }] });
      const narrowing = await waitForProblem(10, 'W_INTEGER_NARROWING');
      assert.equal(narrowing.severity, 2);
      assert.equal(narrowing.range.start.character, source.indexOf('5000000004'));
      source = [
        'int[..] pass(int[..] input) { return input; }',
        'int main() {',
        '    int[] items = {1, 2};',
        '    var view = pass(items[..]);',
        '    items.pushBack(3);',
        '    return view[0];',
        '}'
      ].join('\n');
      notify('textDocument/didChange', { textDocument: { uri, version: 11 }, contentChanges: [{ text: source }] });
      const conflict = await waitForProblem(11, 'S_BORROW_CONFLICT');
      assert.equal(conflict.range.start.line, 4);
      assert.deepEqual(conflict.relatedInformation.map(note => note.location.uri), [uri, uri]);
      assert.deepEqual(conflict.relatedInformation.map(note => note.location.range.start.line), [2, 3]);
    }
    notify('textDocument/didClose', { textDocument: { uri } });
    await request('shutdown'); notify('exit'); child.stdin.end();
    const code = await Promise.race([exit, delay(3000).then(() => 'timeout')]); assert.equal(code, 0, stderr);
    assert.ok(notifications.some(n => n.method === 'textDocument/publishDiagnostics' && n.params.uri === uri && n.params.diagnostics.length === 0));
  } finally {
    if (child.exitCode === null) child.kill();
    for (const handler of pending.values()) clearTimeout(handler.timer);
    await fs.rm(folder, { recursive: true, force: true });
  }
});
