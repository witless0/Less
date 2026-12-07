'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { Workspace } = require('../src/model.cjs');
const { CompilerChecks, parseDiagnostics, compilerPath } = require('../src/diagnostics.cjs');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
test('UTF-8 compiler byte columns map to UTF-16 and Windows-style diagnostics retain overload details', () => {
  const name = path.resolve('диагностика пробел.les'), uri = pathToFileURL(name).href;
  const file = { text: '🚀 int error;' };
  const output = parseDiagnostics(`${name}:1:10: error: ambiguous call\n  first candidate\n  second candidate\n`, uri, new Map([[uri, file]]));
  const item = output.get(uri)[0]; assert.equal(item.range.start.character, 7); assert.match(item.message, /second candidate/);
});
test('configured compiler uses workspace-relative paths without a shell', () => {
  assert.equal(compilerPath({ compilerPath: '${workspaceFolder}/tools/lessc.exe' }, [path.resolve('folder with spaces')], pathToFileURL(path.resolve('folder with spaces/main.les')).href), path.resolve('folder with spaces/tools/lessc.exe'));
});
test('warning output from a successful check does not become an error', () => {
  const name = path.resolve('warning.lss'), uri = pathToFileURL(name).href;
  const result = parseDiagnostics(`${name}:1:1: warning: unsafe is unnecessary\n`, uri, new Map(), false);
  assert.equal(result.get(uri)?.[0]?.severity, 2);
  assert.equal(parseDiagnostics('non-diagnostic backend output', uri, new Map(), false).size, 0);
});
test('workspace trust gates execution and unsaved snapshots never publish stale compiler errors', { timeout: 10000 }, async () => {
  const folder = await fs.mkdtemp(path.join(os.tmpdir(), 'less checks '));
  const filename = path.join(folder, 'fake compiler input.les'), uri = pathToFileURL(filename).href, marker = path.join(folder, 'ran');
  const source = `require('node:fs').writeFileSync(${JSON.stringify(marker)},'yes');process.stderr.write(__filename+':1:1: error: fake compiler error\\n');process.exitCode=1;`;
  await fs.writeFile(filename, '\uFEFF' + source);
  const workspace = new Workspace([folder]); workspace.set(uri, source);
  let version = 1, text = source, published = 0;
  const runner = new CompilerChecks(workspace, { get: key => key === uri ? { getText: () => text, get version() { return version; } } : undefined }, () => published++, () => {});
  try {
    runner.configure({ compilerPath: process.execPath }, false); runner.check(uri); await delay(100);
    await assert.rejects(fs.stat(marker));
    runner.configure({ compilerPath: process.execPath }, true); text += ' '; version++; runner.check(uri); await delay(100);
    await assert.rejects(fs.stat(marker)); assert.equal(published, 0);
    text = source; version++; runner.check(uri);
    for (let i = 0; i < 50 && !published; i++) await delay(30);
    assert.equal(published, 1); assert.equal(await fs.readFile(marker, 'utf8'), 'yes');
  } finally { runner.dispose(); await fs.rm(folder, { recursive: true, force: true }); }
});
