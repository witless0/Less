'use strict';
const path = require('node:path');
const { createConnection, ProposedFeatures, TextDocuments, TextDocumentSyncKind, ResponseError, ErrorCodes } = require('vscode-languageserver/node');
const { TextDocument } = require('vscode-languageserver-textdocument');
const { Workspace, toPath } = require('./model.cjs');
const { Services } = require('./services.cjs');
const { CompilerChecks, syntaxDiagnostics } = require('./diagnostics.cjs');
const { CompilerAnalysis } = require('./compiler-analysis.cjs');
const { errorActions } = require('./error-actions.cjs');
const { version } = require('../package.json');
const connection = createConnection(ProposedFeatures.all);
const documents = new TextDocuments(TextDocument);
let workspace, services, checks, analysis, config = {}, trusted = false, bundled = '', refreshTimer, supportsFolders = false;
const semanticDiagnostics = new Map(), semanticByRoot = new Map();
const basic = new Map(), compiler = new Map(), publishedByRoot = new Map();
const send = uri => {
  const unique = new Map();
  for (const diagnostic of [...(semanticDiagnostics.get(uri) || []), ...(basic.get(uri) || []), ...(compiler.get(uri) || [])]) {
    const key = JSON.stringify([diagnostic.range.start, diagnostic.severity, diagnostic.message]);
    if (!unique.has(key)) unique.set(key, diagnostic);
  }
  connection.sendDiagnostics({ uri, version: documents.get(uri)?.version, diagnostics: [...unique.values()] });
};
function configure(settings) {
  config = settings || {}; trusted = config.trusted === true;
  const configured = [];
  for (const root of workspace.roots) {
    for (const relative of config.includePaths || []) configured.push(path.resolve(root, relative.replaceAll('${workspaceFolder}', root)));
    configured.push(path.join(root, 'library'));
  }
  workspace.libraryRoots = [...new Set([...configured, bundled].filter(Boolean))];
  workspace.maxFiles = config.index?.maxFiles || 5000;
  services.autoImports = config.completion?.autoImports !== false;
  services.inlayEnabled = config.inlayHints?.enabled !== false;
  checks.configure(config, trusted);
  analysis.configure(config, trusted);
  clearTimeout(refreshTimer); refreshTimer = setTimeout(() => workspace.refresh().catch(error => connection.console.error(error.message)), 100);
}
connection.onInitialize(params => {
  supportsFolders = params.capabilities?.workspace?.workspaceFolders === true;
  const roots = (params.workspaceFolders || (params.rootUri ? [{ uri: params.rootUri }] : [])).map(folder => toPath(folder.uri)).filter(Boolean);
  bundled = params.initializationOptions?.stdlibPath || path.join(__dirname, '../stdlib');
  workspace = new Workspace(roots, [bundled]); services = new Services(workspace);
  analysis = new CompilerAnalysis(workspace, documents, (root, diagnostics) => {
    if (!root) { const old = [...semanticDiagnostics.keys()]; semanticDiagnostics.clear(); semanticByRoot.clear(); for (const uri of old) send(uri); return; }
    const grouped = new Map();
    for (const diagnostic of diagnostics) {
      const uri = workspace.uriForPath(diagnostic.path), list = grouped.get(uri) || [];
      const relatedInformation = diagnostic.relatedInformation?.map(note => ({
        location: { uri: workspace.uriForPath(note.path), range: note.range }, message: note.message
      }));
      list.push({ range: diagnostic.range, severity: diagnostic.severity, code: diagnostic.code, message: diagnostic.message, data: diagnostic.data, relatedInformation, source: 'lessc analysis' }); grouped.set(uri, list);
    }
    const affected = new Set([...(semanticByRoot.get(root)?.keys() || []), ...grouped.keys()]);
    semanticByRoot.set(root, grouped);
    for (const uri of affected) {
      const unique = new Map();
      for (const report of semanticByRoot.values()) {
        for (const diagnostic of report.get(uri) || []) unique.set(JSON.stringify(diagnostic), diagnostic);
      }
      if (unique.size) semanticDiagnostics.set(uri, [...unique.values()]);
      else semanticDiagnostics.delete(uri);
      send(uri);
    }
  }, message => connection.console.info(message));
  checks = new CompilerChecks(workspace, documents, (rootUri, results) => {
    for (const old of publishedByRoot.get(rootUri) || []) { compiler.delete(old); send(old); }
    publishedByRoot.set(rootUri, [...results.keys()]);
    for (const [uri, diagnostics] of results) { compiler.set(uri, diagnostics); send(uri); }
  }, message => connection.console.info(message));
  configure(params.initializationOptions?.settings);
  return { serverInfo: { name: 'Less Language Server', version }, capabilities: {
    textDocumentSync: TextDocumentSyncKind.Incremental,
    completionProvider: { triggerCharacters: ['.', '?', '@', ':', '(', ',', '['], resolveProvider: false },
    hoverProvider: true, definitionProvider: true, referencesProvider: true,
    documentSymbolProvider: true, workspaceSymbolProvider: true,
    signatureHelpProvider: { triggerCharacters: ['(', ','], retriggerCharacters: [')'] },
    documentHighlightProvider: true, renameProvider: { prepareProvider: true },
    foldingRangeProvider: true, inlayHintProvider: true, codeActionProvider: { codeActionKinds: ['quickfix'] },
    semanticTokensProvider: { legend: { tokenTypes: ['class', 'struct', 'interface', 'enum', 'enumMember', 'function', 'method', 'property', 'variable', 'parameter', 'typeParameter', 'namespace'], tokenModifiers: ['declaration', 'readonly', 'static'] }, full: true },
    workspace: { workspaceFolders: { supported: true, changeNotifications: true } }
  } };
});
connection.onInitialized(async () => {
  if (supportsFolders) connection.workspace.onDidChangeWorkspaceFolders(event => {
  const removed = new Set(event.removed.map(folder => toPath(folder.uri)));
  workspace.roots = [...workspace.roots.filter(root => !removed.has(root)), ...event.added.map(folder => toPath(folder.uri)).filter(Boolean)]; configure(config);
});
  await workspace.refresh(); connection.console.info(`Less: indexed ${workspace.files.size} sources.`);
});
connection.onDidChangeConfiguration(params => configure(params.settings?.lessLanguage || params.settings || {}));

documents.onDidOpen(event => { const file = workspace.set(event.document.uri, event.document.getText()); basic.set(file.uri, syntaxDiagnostics(file)); send(file.uri); analysis.schedule(file.uri); });
documents.onDidChangeContent(event => {
  checks.invalidate(event.document.uri); compiler.delete(event.document.uri);
  analysis.invalidate();
  const file = workspace.set(event.document.uri, event.document.getText()); basic.set(file.uri, syntaxDiagnostics(file)); send(file.uri);
  for (const document of documents.all()) analysis.schedule(document.uri);
});
documents.onDidSave(event => { checks.check(event.document.uri); analysis.schedule(event.document.uri); });
documents.onDidClose(event => { checks.invalidate(event.document.uri); analysis.invalidate(); workspace.close(event.document.uri); basic.delete(event.document.uri); compiler.delete(event.document.uri); connection.sendDiagnostics({ uri: event.document.uri, diagnostics: [] }); for (const document of documents.all()) analysis.schedule(document.uri); });
connection.onDidChangeWatchedFiles(() => { analysis.invalidate(); clearTimeout(refreshTimer); refreshTimer = setTimeout(() => workspace.refresh().then(() => { for (const doc of documents.all()) analysis.schedule(doc.uri); }).catch(error => connection.console.error(error.message)), 200); });
connection.onCompletion(params => services.completion(params.textDocument.uri, params.position, params.context?.triggerCharacter));
connection.onHover(params => services.hover(params.textDocument.uri, params.position));
connection.onDefinition(params => services.definitions(params.textDocument.uri, params.position));
connection.onReferences(params => services.references(params.textDocument.uri, params.position, params.context.includeDeclaration));
connection.onSignatureHelp(params => services.signatureHelp(params.textDocument.uri, params.position));
connection.onCodeAction(({ textDocument: { uri }, context }) => {
  const document = documents.get(uri), file = workspace.files.get(uri);
  if (!document || !file || (context.only && !context.only.includes('quickfix'))) return [];
  const sameDiagnostic = (a, b) => a.code === b.code && a.message === b.message &&
    a.range.start.line === b.range.start.line && a.range.start.character === b.range.start.character;
  const current = (semanticDiagnostics.get(uri) || []).filter(d => context.diagnostics.some(item => sameDiagnostic(item, d)));
  return current.flatMap(diagnostic => errorActions(file, document.version, diagnostic));
});
connection.onDocumentSymbol(params => services.documentSymbols(params.textDocument.uri));
connection.onWorkspaceSymbol(params => services.workspaceSymbols(params.query));
connection.onDocumentHighlight(params => services.references(params.textDocument.uri, params.position).filter(item => item.uri === params.textDocument.uri).map(item => ({ range: item.range, kind: 1 })));
connection.onPrepareRename(params => services.prepareRename(params.textDocument.uri, params.position));
connection.onRenameRequest(params => {
  const edit = services.rename(params.textDocument.uri, params.position, params.newName);
  if (!edit) throw new ResponseError(ErrorCodes.InvalidParams, 'Rename supports local variables and parameters; the new name must not conflict with another declaration.');
  return edit;
});
connection.onFoldingRanges(params => services.folding(params.textDocument.uri));
connection.languages.inlayHint.on(params => services.inlayHints(params.textDocument.uri, params.range));
connection.languages.semanticTokens.on(params => services.semanticTokens(params.textDocument.uri));
connection.onRequest('less/check', params => { checks.check(params.uri, true); return { enabled: trusted }; });
connection.onShutdown(() => { clearTimeout(refreshTimer); checks?.dispose(); analysis?.dispose(); });
process.on('exit', () => { checks?.dispose(); analysis?.dispose(); });
documents.listen(connection); connection.listen();
