'use strict';
const vscode = require('vscode');
const path = require('node:path');
const fs = require('node:fs');
const { LanguageClient, TransportKind } = require('vscode-languageclient/node');
const { compilerPath } = require('./diagnostics.cjs');
let client, output;
async function buildTask(context, filename, folder) {
  const root = folder?.uri.fsPath || path.dirname(filename), config = settings();
  const compiler = compilerPath(config, [root], vscode.Uri.file(filename).toString());
  const outputFolder = path.join(root, 'build'); await fs.promises.mkdir(outputFolder, { recursive: true });
  const target = path.join(outputFolder, path.basename(filename, path.extname(filename)) + (process.platform === 'win32' ? '.exe' : ''));
  const args = [filename, '-o', target];
  for (const entry of [...config.includePaths, 'library', '.']) args.push('-I', path.resolve(root, entry.replaceAll('${workspaceFolder}', root)));
  args.push('-I', context.asAbsolutePath('stdlib'));
  if (config.backendPath) args.push('--backend', config.backendPath);
  const task = new vscode.Task({ type: 'less', file: filename }, folder || vscode.TaskScope.Workspace, 'Build ' + path.basename(filename), 'Less', new vscode.ProcessExecution(compiler, args, { cwd: root }), []);
  task.group = vscode.TaskGroup.Build;
  return task;
}
function settings() {
  const resource = vscode.window.activeTextEditor?.document.uri || vscode.workspace.workspaceFolders?.[0]?.uri || null;
  const values = vscode.workspace.getConfiguration('lessLanguage', resource);
  return { compilerPath: values.get('compilerPath'), backendPath: values.get('backendPath'), includePaths: values.get('includePaths', []), diagnostics: { mode: values.get('diagnostics.mode', 'onSave'), timeout: values.get('diagnostics.timeout', 15000) }, completion: { autoImports: values.get('completion.autoImports', true) }, inlayHints: { enabled: values.get('inlayHints.enabled', true) }, index: { maxFiles: values.get('index.maxFiles', 5000) }, trusted: vscode.workspace.isTrusted };
}
async function activate(context) {
  output = vscode.window.createOutputChannel('Less Language Server'); context.subscriptions.push(output);
  const watcher = vscode.workspace.createFileSystemWatcher('**/*.{les,lss,less}'); context.subscriptions.push(watcher);
  client = new LanguageClient('lessLanguage', 'Less Language Server', { run: { module: context.asAbsolutePath('dist/server.cjs'), transport: TransportKind.stdio }, debug: { module: context.asAbsolutePath('dist/server.cjs'), transport: TransportKind.stdio } }, {
    documentSelector: [{ language: 'less-lang', scheme: 'file' }, { language: 'less-lang', scheme: 'untitled' }],
    initializationOptions: { stdlibPath: context.asAbsolutePath('stdlib'), settings: settings() },
    synchronize: { fileEvents: watcher },
    outputChannel: output,
    middleware: { workspace: { didChangeConfiguration: async () => client.sendNotification('workspace/didChangeConfiguration', { settings: settings() }) } }
  });
  context.subscriptions.push(client);
  await client.start();
  context.subscriptions.push(vscode.workspace.onDidChangeConfiguration(event => { if (event.affectsConfiguration('lessLanguage')) client.sendNotification('workspace/didChangeConfiguration', { settings: settings() }); }));
  context.subscriptions.push(vscode.workspace.onDidGrantWorkspaceTrust(() => client.sendNotification('workspace/didChangeConfiguration', { settings: settings() })));
  context.subscriptions.push(vscode.commands.registerCommand('lessLanguage.restartServer', async () => { await client.restart(); }));
  context.subscriptions.push(vscode.commands.registerCommand('lessLanguage.showOutput', () => output.show()));
  context.subscriptions.push(vscode.commands.registerCommand('lessLanguage.checkFile', async () => {
    const doc = vscode.window.activeTextEditor?.document; if (!doc || doc.languageId !== 'less-lang') return;
    if (!vscode.workspace.isTrusted) { vscode.window.showInformationMessage('Compiler checks require a trusted workspace. Code completion remains available.'); return; }
    if (doc.isUntitled || doc.isDirty) { vscode.window.showInformationMessage('Save the Less file before running the compiler check.'); return; }
    await client.sendRequest('less/check', { uri: doc.uri.toString() });
  }));
  context.subscriptions.push(vscode.commands.registerCommand('lessLanguage.buildFile', async () => {
    const doc = vscode.window.activeTextEditor?.document; if (!doc || doc.languageId !== 'less-lang' || doc.isUntitled) return;
    if (!vscode.workspace.isTrusted) { vscode.window.showInformationMessage('Building requires a trusted workspace.'); return; }
    if (doc.isDirty && !await doc.save()) return;
    await vscode.tasks.executeTask(await buildTask(context, doc.uri.fsPath, vscode.workspace.getWorkspaceFolder(doc.uri)));
  }));
  context.subscriptions.push(vscode.tasks.registerTaskProvider('less', {
    provideTasks: async () => {
      const doc = vscode.window.activeTextEditor?.document;
      if (!vscode.workspace.isTrusted || !doc || doc.isUntitled || doc.languageId !== 'less-lang') return [];
      return [await buildTask(context, doc.uri.fsPath, vscode.workspace.getWorkspaceFolder(doc.uri))];
    },
    resolveTask: async task => {
      if (!vscode.workspace.isTrusted || !task.definition.file) return undefined;
      const folder = typeof task.scope === 'object' ? task.scope : vscode.workspace.workspaceFolders?.[0];
      const active = vscode.window.activeTextEditor?.document;
      const value = task.definition.file.replaceAll('${workspaceFolder}', folder?.uri.fsPath || '').replaceAll('${file}', active?.uri.fsPath || '');
      if (!value) return undefined;
      return buildTask(context, path.resolve(folder?.uri.fsPath || '.', value), folder);
    }
  }));
  return { ready: () => client.onReady ? client.onReady() : Promise.resolve(), client };
}
async function deactivate() { if (client) { await client.stop(); client = undefined; } }
module.exports = { activate, deactivate };
