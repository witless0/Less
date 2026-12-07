'use strict';
const { offsetAt, position } = require('./services.cjs');

function errorActions(file, version, diagnostic) {
  const { errorTypes, beforeStatement, functionName, afterTryHandler, awaitReceiver, imports = {} } = diagnostic.data || {};
  const insert = (offset, newText) => {
    const point = position(file, offset);
    return { range: { start: point, end: point }, newText };
  };
  const action = (title, edits) => ({
    title, kind: 'quickfix', diagnostics: [diagnostic],
    edit: { documentChanges: [{ textDocument: { uri: file.uri, version }, edits }] }
  });
  const start = offsetAt(file, diagnostic.range.start);
  if (diagnostic.code === 'W_BLOCKING_TASK_GET' && awaitReceiver) {
    const from = offsetAt(file, awaitReceiver);
    const get = file.tokens.findIndex(token => token.start === start && token.text === 'get');
    if (get < 2 || file.tokens[get - 2].start !== from || file.tokens[get - 2].kind !== 'id' ||
        file.tokens[get - 1].text !== '.' || file.tokens[get + 1]?.text !== '(' ||
        file.tokens[get + 2]?.text !== ')') return [];
    const receiver = file.tokens[get - 2], end = file.tokens[get + 2].end;
    if (!/^\s*\.\s*get\s*\(\s*\)$/.test(file.text.slice(receiver.end, end))) return [];
    return [action('Replace Task.get() with await', [
      insert(from, '(await '),
      { range: { start: position(file, receiver.end), end: position(file, end) }, newText: ')' }
    ])];
  }
  if (diagnostic.code === 'S_DUPLICATE_CATCH') {
    const keyword = file.tokens.findIndex(token => token.start === start && token.text === 'catch');
    const header = keyword >= 0 && file.tokens[keyword + 1]?.text === '(' ? file.pairs.get(keyword + 1) : undefined;
    if (header === undefined || file.tokens[header + 1]?.text !== '{') return [];
    const end = file.tokens[file.pairs.get(header + 1)]?.end;
    if (end === undefined) return [];
    return [action('Remove duplicate catch', [{ range: { start: position(file, start), end: position(file, end) }, newText: '' }])];
  }
  if (diagnostic.code === 'S_UNSAFE_REQUIRED' && beforeStatement)
    return [action('Mark statement unsafe', [insert(offsetAt(file, beforeStatement), 'unsafe ')])];
  if (diagnostic.code === 'W_REDUNDANT_UNSAFE') {
    const token = file.tokens.find(candidate => candidate.start === start && candidate.text === 'unsafe');
    if (!token) return [];
    const after = token.end + (/^[ \t]*/.exec(file.text.slice(token.end))[0].length);
    return [action('Remove redundant unsafe', [{ range: { start: position(file, start), end: position(file, after) }, newText: '' }])];
  }
  if (diagnostic.code === 'W_UNUSED_LOCAL') {
    const token = file.tokens.find(candidate => candidate.start === start && candidate.kind === 'id');
    if (!token || file.tokens.some(candidate => candidate.text === '_' + token.text) ||
        (file.text.match(new RegExp('\\b' + token.text + '\\b', 'g')) || []).length !== 1) return [];
    return [action('Mark variable as intentionally unused', [insert(start, '_')])];
  }
  if (diagnostic.code !== 'S_UNHANDLED_ERROR' || !Array.isArray(errorTypes) || !errorTypes.length ||
      errorTypes.some(type => typeof type !== 'string' || /::|\bunknown\b/.test(type))) return [];
  const newline = file.text.includes('\r\n') ? '\r\n' : '\n';
  const importOffset = file.text.startsWith('\uFEFF') ? 1 : 0;
  const typeImports = Object.entries(imports).map(([module, names]) =>
    `import { ${names.join(', ')} } from ${module};${newline}`).join('');
  const actions = [];
  const close = afterTryHandler && file.tokens.find(token =>
    token.start === offsetAt(file, afterTryHandler) && token.text === '}');
  const panicName = '___panic';
  const panicDeclared = file.roots.some(symbol => symbol.name === panicName && symbol.abi === '"runtime.core"');
  if ((beforeStatement || close) && (panicDeclared || !file.tokens.some(token => token.text === panicName))) {
    const offset = close ? close.end : offsetAt(file, beforeStatement);
    const linePrefix = file.text.slice(file.text.lastIndexOf('\n', offset - 1) + 1, offset);
    const separator = /^\s*$/.test(linePrefix) ? newline + linePrefix : ' ';
    const handlers = errorTypes.map(type =>
      `catch (${type} _error) { ${panicName}(${JSON.stringify('Unhandled ' + type)}); }` + (close ? '' : ';')
    ).join(close ? ' ' : separator);
    const edits = [insert(offset, close ? ' ' + handlers : handlers + separator)];
    const declarations = typeImports + (panicDeclared ? '' :
      `extern "runtime.core" { void ${panicName}(string message); }${newline}`);
    if (declarations) edits.push(insert(importOffset, declarations));
    actions.push(action(close ? 'Add catch to try (panic stub)' : 'Handle with catch (panic stub)', edits));
  }
  if (functionName) {
    const offset = offsetAt(file, functionName);
    const fn = file.symbols.find(symbol => symbol.nameStart === offset && symbol.bodyStart !== undefined);
    const hasPrototype = fn && file.symbols.some(symbol => symbol !== fn && symbol.name === fn.name &&
      symbol.parent === fn.parent && symbol.kind === fn.kind && symbol.bodyStart === undefined);
    if (fn && !hasPrototype) {
      const clause = fn.throwsClause;
      const types = errorTypes.join(', ');
      let edits;
      if (clause?.listEnd !== undefined) edits = [insert(clause.listEnd, ', ' + types)];
      else if (clause) edits = [insert(clause.start, '('), insert(clause.end, ', ' + types + ')')];
      else edits = [insert(fn.invalidationStart ?? fn.signatureEnd,
        ' throws ' + (errorTypes.length === 1 ? types : '(' + types + ')'))];
      if (typeImports) edits.push(insert(importOffset, typeImports));
      actions.push(action('Propagate with throws', edits));
    }
  }
  return actions;
}

module.exports = { errorActions };
