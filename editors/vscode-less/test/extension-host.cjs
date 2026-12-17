'use strict';
const vscode = require('vscode');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
async function until(action, predicate, timeout = 12000) {
  const start = Date.now();
  while (Date.now() - start < timeout) { const result = await action(); if (predicate(result)) return result; await delay(100); }
  throw new Error('Timed out waiting for editor language feature');
}
exports.run = async () => {
  const folder = vscode.workspace.workspaceFolders[0].uri.fsPath;
  const report = path.join(folder, 'host-result.json');
  const checks = [];
  let extensionPath;
  try {
    const extension = vscode.extensions.getExtension('less-language.less-language-tools'); assert.ok(extension); await extension.activate(); checks.push('activation');
    extensionPath = extension.extensionPath;
    const uri = vscode.Uri.file(path.join(folder, 'main.les'));
    const doc = await vscode.workspace.openTextDocument(uri); assert.equal(doc.languageId, 'less-lang'); await vscode.window.showTextDocument(doc); checks.push('language association');
    const text = doc.getText(), dot = text.indexOf('items.push') + 'items.'.length;
    const result = await until(() => vscode.commands.executeCommand('vscode.executeCompletionItemProvider', uri, doc.positionAt(dot)), list => list?.items.some(item => (typeof item.label === 'string' ? item.label : item.label.label) === 'push'));
    const labels = result.items.map(item => typeof item.label === 'string' ? item.label : item.label.label);
    assert.ok(labels.includes('size')); assert.ok(!labels.includes('storage')); checks.push('generic completion and privacy');
    const signatures = await vscode.commands.executeCommand('vscode.executeSignatureHelpProvider', uri, doc.positionAt(text.indexOf('items.push(7') + 'items.push('.length));
    assert.ok(signatures.signatures.some(s => s.label.includes('int value'))); checks.push('signature help');
    const definition = await vscode.commands.executeCommand('vscode.executeDefinitionProvider', uri, doc.positionAt(text.indexOf('items.push') + 2));
    assert.ok(definition.length); assert.equal((definition[0].uri || definition[0].targetUri).toString(), uri.toString()); checks.push('definition URI');
    const references = await vscode.commands.executeCommand('vscode.executeReferenceProvider', uri, doc.positionAt(text.indexOf('items.push') + 2)); assert.ok(references.length >= 2); checks.push('references');
    const windowProbe = await vscode.workspace.openTextDocument({
      language: 'less-lang',
      content: 'import std.window;\nvar makeWindow() { return std.window.Window(64, 64, "Preview", false); }\n' +
        'int main() { var window = makeWindow(); if (window.) {\n'
    });
    await vscode.window.showTextDocument(windowProbe);
    const windowText = windowProbe.getText();
    const memberPosition = windowProbe.positionAt(windowText.lastIndexOf('window.') + 'window.'.length);
    const windowMembers = await until(
      () => vscode.commands.executeCommand('vscode.executeCompletionItemProvider', windowProbe.uri, memberPosition),
      list => list?.items.some(item => (typeof item.label === 'string' ? item.label : item.label.label) === 'present'));
    const windowLabels = windowMembers.items.map(item => typeof item.label === 'string' ? item.label : item.label.label);
    for (const method of ['poll', 'present', 'isOpen', 'close', 'keyPressed']) assert.ok(windowLabels.includes(method));
    assert.ok(!windowLabels.includes('handle'));
    const constructorPosition = windowProbe.positionAt(windowText.indexOf('Window(64') + 'Window(64, '.length);
    const windowSignature = await vscode.commands.executeCommand(
      'vscode.executeSignatureHelpProvider', windowProbe.uri, constructorPosition);
    assert.deepEqual(windowSignature.signatures[0].parameters.map(param => param.label),
      ['int width', 'int height', 'string title', 'bool visible = true']);
    checks.push('window members inside an unsaved condition and constructor signature');
    const contextProbe = await vscode.workspace.openTextDocument({
      language: 'less-lang',
      content: 'void draw(int count, bool visible) {}\n' +
        'int main() { int count = 7; bool ready = true; draw(1, ); }\n'
    });
    const argumentPosition = contextProbe.positionAt(contextProbe.getText().indexOf('draw(1, ') + 'draw(1, '.length);
    const argumentsList = await until(
      () => vscode.commands.executeCommand('vscode.executeCompletionItemProvider', contextProbe.uri, argumentPosition, ','),
      list => list?.items.some(item => (typeof item.label === 'string' ? item.label : item.label.label) === 'ready'));
    const argumentItem = name => argumentsList.items.find(item =>
      (typeof item.label === 'string' ? item.label : item.label.label) === name);
    assert.ok(argumentItem('ready').sortText < argumentItem('count').sortText);
    checks.push('type-ranked completion after a comma inside a function call');
    await vscode.window.showTextDocument(doc);
    const hover = await vscode.commands.executeCommand('vscode.executeHoverProvider', uri, doc.positionAt(text.indexOf('items.push') + 2)); assert.ok(hover.length); checks.push('hover');
    const symbols = await vscode.commands.executeCommand('vscode.executeDocumentSymbolProvider', uri); assert.ok(symbols.some(s => s.name === 'main')); checks.push('outline');
    const rename = await vscode.commands.executeCommand('vscode.executeDocumentRenameProvider', uri, doc.positionAt(text.indexOf('items.push') + 2), 'renamedItems'); assert.ok(rename && rename.size); checks.push('rename');
    const memoryProbe=new vscode.WorkspaceEdit();
    memoryProbe.insert(uri,doc.positionAt(0),'import std.memory as memory;\nstruct AliasVector<T> { T x; T y; };\nexport type AliasVec = AliasVector<float>;\n');
    memoryProbe.insert(uri,doc.positionAt(text.indexOf('return 0;')),'AliasVec vector(3.0f,4.0f); float component=vector.x;\nAliasVec* slot=unsafe memory.create<AliasVec>(3.0f,4.0f); unsafe memory.dispose(slot);\n');
    await vscode.workspace.applyEdit(memoryProbe);
    const memorySignature=await until(()=>vscode.commands.executeCommand('vscode.executeSignatureHelpProvider',uri,doc.positionAt(doc.getText().indexOf('create<AliasVec>(')+'create<AliasVec>('.length)),result=>result?.signatures.some(s=>s.label.includes('float x')&&s.label.includes('float y')));
    assert.ok(memorySignature.signatures.length);checks.push('compiler memory constructor signature');
    const aliasDefinitions=await vscode.commands.executeCommand('vscode.executeDefinitionProvider',uri,doc.positionAt(doc.getText().indexOf('AliasVec vector')+2));
    const aliasLocation=aliasDefinitions[0].range || aliasDefinitions[0].targetSelectionRange;
    assert.equal(doc.offsetAt(aliasLocation.start),doc.getText().indexOf('AliasVec ='));checks.push('alias definition navigation');
    const memoryRestore=new vscode.WorkspaceEdit();memoryRestore.replace(uri,new vscode.Range(doc.positionAt(0),doc.positionAt(doc.getText().length)),text);await vscode.workspace.applyEdit(memoryRestore);await doc.save();
    const semantic = new vscode.WorkspaceEdit();
    semantic.insert(uri, doc.positionAt(0), 'struct SemanticProbe { string operator+(SemanticProbe other) { return "x"; } };\n');
    semantic.insert(uri, doc.positionAt(text.indexOf('return 0;')), 'SemanticProbe a; SemanticProbe b; var compilerText=a+b;\ncompilerText.length();\n');
    await vscode.workspace.applyEdit(semantic);
    await until(() => vscode.commands.executeCommand('vscode.executeHoverProvider', uri, doc.positionAt(doc.getText().indexOf('compilerText.length') + 2)), hovers => hovers?.some(h => h.contents.some(c => /string compilerText/.test(typeof c === 'string' ? c : c.value))));
    assert.ok(doc.isDirty); checks.push('compiler types for unsaved overloaded operators');
    const invalid = new vscode.WorkspaceEdit(); invalid.insert(uri, doc.positionAt(doc.getText().indexOf('return 0;')), 'int semanticBad="oops";\n'); await vscode.workspace.applyEdit(invalid);
    await until(() => Promise.resolve(vscode.languages.getDiagnostics(uri)), diagnostics => diagnostics.some(d => d.source === 'lessc analysis' && /cannot convert/.test(d.message)));
    checks.push('frontend type diagnostics before saving');
    const clean = new vscode.WorkspaceEdit(); clean.replace(uri, new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length)), text); await vscode.workspace.applyEdit(clean); await doc.save();
    const addUnhandled = new vscode.WorkspaceEdit();
    addUnhandled.insert(uri, doc.positionAt(0), 'exception ProbeError { int code; };\nint fail() throws ProbeError { throw ProbeError(7); }\nint forward() { return fail(); }\n');
    await vscode.workspace.applyEdit(addUnhandled);
    const problems = await until(() => Promise.resolve(vscode.languages.getDiagnostics(uri)),
      diagnostics => diagnostics.some(d => d.code === 'S_UNHANDLED_ERROR'));
    const problem = problems.find(d => d.code === 'S_UNHANDLED_ERROR');
    const fixes = await vscode.commands.executeCommand('vscode.executeCodeActionProvider', uri, problem.range, 'quickfix');
    assert.ok(fixes.some(fix => fix.title === 'Handle with catch (panic stub)'));
    const propagate = fixes.find(fix => fix.title === 'Propagate with throws');
    assert.ok(propagate?.edit);
    assert.ok(await vscode.workspace.applyEdit(propagate.edit));
    assert.match(doc.getText(), /forward\(\) throws ProbeError/);
    checks.push('quick fixes for checked errors in unsaved code');
    const clearProbe = new vscode.WorkspaceEdit();
    clearProbe.replace(uri, new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length)), text);
    await vscode.workspace.applyEdit(clearProbe);
    await doc.save();
    const overload = new vscode.WorkspaceEdit();
    overload.replace(uri, new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length)),
      'int pick(long value) { return 1; }\nint pick(double value) { return 2; }\nint main() { return pick(7); }\n');
    await vscode.workspace.applyEdit(overload);
    const overloadIssues = await until(() => vscode.languages.getDiagnostics(uri),
      diagnostics => diagnostics.some(d => d.code === 'S_AMBIGUOUS_OVERLOAD'));
    const candidates = overloadIssues.find(d => d.code === 'S_AMBIGUOUS_OVERLOAD').relatedInformation;
    assert.deepEqual(candidates.map(candidate => candidate.location.range.start.line), [0, 1]);
    checks.push('linked overload candidates in unsaved code');
    const clearOverload = new vscode.WorkspaceEdit();
    clearOverload.replace(uri, new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length)), text);
    await vscode.workspace.applyEdit(clearOverload);
    await doc.save();
    const edit = new vscode.WorkspaceEdit(); edit.insert(uri, doc.positionAt(text.indexOf('return 0;')), 'int broken = ;\n'); await vscode.workspace.applyEdit(edit); await doc.save();
    await until(() => Promise.resolve(vscode.languages.getDiagnostics(uri)), diagnostics => diagnostics.some(d => d.source === 'lessc' && d.severity === vscode.DiagnosticSeverity.Error)); checks.push('real lessc diagnostics on save');
    const restore = new vscode.WorkspaceEdit(); restore.replace(uri, new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length)), text); await vscode.workspace.applyEdit(restore); await doc.save();
    await until(() => Promise.resolve(vscode.languages.getDiagnostics(uri)), diagnostics => !diagnostics.some(d => d.source === 'lessc')); checks.push('diagnostics clear after fix');
    const alternative = path.join(folder, 'main.lss');
    if (fs.existsSync(alternative)) {
      const lss = await vscode.workspace.openTextDocument(alternative);
      assert.equal(lss.languageId, 'less-lang');
      await vscode.window.showTextDocument(lss);
      const completed = new Promise((resolve, reject) => {
        const timeout = setTimeout(() => { listener.dispose(); reject(new Error('Build task timed out')); }, 30000);
        const listener = vscode.tasks.onDidEndTaskProcess(event => {
          if (event.execution.task.definition.file !== alternative) return;
          clearTimeout(timeout); listener.dispose(); resolve(event.exitCode);
        });
      });
      await vscode.commands.executeCommand('lessLanguage.buildFile');
      assert.equal(await completed, 0);
      execFileSync(path.join(folder, 'build', 'main.exe'), { cwd: folder, timeout: 10000, windowsHide: true });
      checks.push('build and run .lss through the installed extension');
    }
    fs.writeFileSync(report, JSON.stringify({ ok: true, extensionPath, checks }, null, 2));
  } catch (error) {
    fs.writeFileSync(report, JSON.stringify({ ok: false, checks, error: error.stack }, null, 2)); throw error;
  }
};
