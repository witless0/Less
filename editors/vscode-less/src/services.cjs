'use strict';
const { primitives, keywords, contextualKeywords, typeText, split, parseType } = require('./syntax.cjs');
const { signature, callable, record } = require('./model.cjs');
const kinds = { typeAlias: 25, class: 7, struct: 22, interface: 8, enum: 13, enumMember: 20, function: 3, method: 2, constructor: 4, property: 10, field: 5, variable: 6, global: 6, parameter: 6, typeParameter: 25 };
const symbolKinds = { typeAlias: 26, class: 5, struct: 23, interface: 11, enum: 10, enumMember: 22, function: 12, method: 6, constructor: 9, property: 7, field: 8, variable: 13, global: 13, parameter: 13, typeParameter: 26 };
function position(file, offset) { const prefix = file.text.slice(0, offset); const line = (prefix.match(/\n/g) || []).length; const last = prefix.lastIndexOf('\n'); return { line, character: offset - last - 1 }; }
function offsetAt(file, pos) { let line = 0, offset = 0; while (line < pos.line && offset < file.text.length) { const next = file.text.indexOf('\n', offset); if (next < 0) return file.text.length; offset = next + 1; line++; } const end = file.text.indexOf('\n', offset); return Math.min(offset + pos.character, end < 0 ? file.text.length : end); }
function range(file, start, end) { return { start: position(file, start), end: position(file, end) }; }
function tokenAt(file, offset) {
  const index = file.tokens.findIndex(t => t.start <= offset && offset < t.end);
  if (index >= 0 && file.tokens[index].kind === 'id') return index;
  const previous = file.tokens.findIndex(t => t.end === offset && t.kind === 'id');
  return previous >= 0 ? previous : index;
}
const memberAccess = new Set(['.', '?.', '::']);
const expressionName = token => token?.kind === 'id' &&
  (!keywords.has(token.text) || ['this', 'super', 'null', 'true', 'false'].includes(token.text));
function expressionStart(file, end) {
  const { tokens, pairs } = file;
  const hasBase = token => expressionName(token) || [')', ']', '>'].includes(token?.text);
  let start = end;
  while (start > 0) {
    const tail = start - 1, token = tokens[tail];
    if ([')', ']'].includes(token.text) && pairs.has(tail)) {
      start = pairs.get(tail);
      if (hasBase(tokens[start - 1])) continue;
    } else if (token.text === '>') {
      let open = tail, depth = 1;
      while (--open >= 0) {
        if (tokens[open].text === '>') depth++;
        if (tokens[open].text === '<' && --depth === 0) break;
      }
      if (!expressionName(tokens[open - 1]) || parseType(tokens, open - 1, start)?.next !== start) break;
      start = open - 1;
    } else if (expressionName(token) || ['string', 'char', 'number'].includes(token.kind)) start = tail;
    else break;
    if (!memberAccess.has(tokens[start - 1]?.text)) break;
    if (!hasBase(tokens[start - 2])) {
      if (tokens[start - 1].text === '.') start--;
      break;
    }
    start--;
  }
  while (['new', 'unsafe', 'await'].includes(tokens[start - 1]?.text)) start--;
  return start;
}
function activeExpression(file, end) {
  const { tokens, pairs } = file;
  for (let i = end - 1; i >= 0; i--) {
    const token = tokens[i];
    if ([')', ']', '}'].includes(token.text) && pairs.has(i)) { i = pairs.get(i); continue; }
    if (token.text === '(' || token.text === '[' || ['if', 'while'].includes(token.text)) return i;
    if ([';', '{', '}'].includes(token.text)) break;
  }
  return -1;
}
function argumentsBefore(file, open, end) {
  const { tokens, pairs } = file, parts = [];
  let first = open + 1;
  for (let i = first; i < end; i++) {
    const token = tokens[i];
    if (['(', '[', '{'].includes(token.text) && pairs.has(i)) { i = pairs.get(i); continue; }
    if (token.text === '<' && expressionName(tokens[i - 1])) {
      const generic = parseType(tokens, i - 1, end);
      if (generic?.type.args.length && (generic.next === end ||
          ['(', '.', '?.', '::', ','].includes(tokens[generic.next]?.text))) {
        i = generic.next - 1;
        continue;
      }
    }
    if (token.text === ',') { parts.push([first, i]); first = i + 1; }
  }
  parts.push([first, end]);
  return parts;
}
function actual(symbol) { return symbol.declaration || symbol; }
function same(a, b) { a = actual(a); b = actual(b); return a.uri === b.uri && a.nameStart === b.nameStart; }

class Services {
  constructor(workspace) { this.workspace = workspace; this.autoImports = true; this.inlayEnabled = true; }
  file(uri) { return this.workspace.files.get(uri); }
  typeReceiver(file, start, end, offset) {
    const tokens = file.tokens;
    const name = tokens[start]?.text;
    const visible = this.workspace.visible(file, offset).find(s => s.name === name);
    const isType = symbol => record(symbol) || symbol?.kind === 'typeAlias';
    if (isType(visible) && parseType(tokens, start, end)?.next === end) return true;
    if (visible) return false;
    const typed = parseType(tokens, start, end);
    return typed?.next === end && isType(this.workspace.qualifiedDeclaration(file, typed.type.name));
  }
  candidates(file, index, offset) {
    const token = file.tokens[index]; if (!token) return [];
    const binding = this.workspace.semantic?.binding(file, token.start);
    if (binding) return [binding];
    const declared = file.symbols.find(s => s.nameStart === token.start); if (declared) return [declared];
    const previous = file.tokens[index - 1];
    if (['.', '?.', '::'].includes(previous?.text)) {
      const end = index - 1, start = expressionStart(file, end);
      const namespace = this.workspace.moduleReceiver(file, start, end, offset);
      if (namespace?.file) return namespace.file.roots.filter(s => s.exported && s.name === token.text &&
        (!namespace.names.length || namespace.names.includes(s.name)));
      const receiver = this.workspace.infer(file, start, end, offset);
      const staticAccess = this.typeReceiver(file, start, end, offset);
      return this.workspace.members(file, receiver, offset, { static: staticAccess }).filter(s => s.name === token.text);
    }
    return this.workspace.visible(file, offset).filter(s => s.name === token.text);
  }
  resolve(file, index, offset) {
    const binding = this.workspace.semantic?.binding(file, file.tokens[index]?.start);
    if (binding) return [binding];
    const candidates = this.candidates(file, index, offset);
    const open = index + 1, close = file.pairs.get(open);
    if (file.tokens[open]?.text === '(' && close !== undefined && candidates.some(callable)) {
      const args = split(file.tokens, open + 1, close).map(([a, b]) => this.workspace.infer(file, a, b, offset));
      const chosen = this.workspace.choose(candidates, args, file, offset);
      if (chosen) return [chosen.symbol];
    }
    return candidates;
  }
  importEdits(file, symbol, autoModule) {
    if (!this.autoImports) return [];
    const modules = new Set(autoModule ? [autoModule] : []);
    const visible = this.workspace.visible(file, file.text.length);
    const visit = type => {
      if (!type) return;
      if (!primitives.has(type.name) && type.name !== 'this' && !visible.some(s => record(s) && s.name === type.name)) {
        const declaration = this.workspace.typeSymbol(file, type);
        const origin = declaration && this.file(declaration.uri);
        if (origin && origin !== file) modules.add(this.workspace.moduleName(origin));
      }
      for (const argument of type.args || []) visit(argument);
    };
    if (symbol.kind !== 'typeAlias') visit(symbol.type);
    const additions = [...modules].filter(module => module && !file.imports.some(imp => imp.module === module && imp.names.length === 0));
    if (!additions.length) return [];
    const offset = file.text.startsWith('\uFEFF') ? 1 : 0;
    return [{ range: range(file, offset, offset), newText: additions.map(module => `import ${module};`).join('\n') + '\n' }];
  }
  completion(uri, pos, trigger) {
    const file = this.file(uri); if (!file) return [];
    const offset = offsetAt(file, pos);
    if (file.comments.some(c => c.start <= offset && offset <= c.end) || file.tokens.some(t => ['string', 'char'].includes(t.kind) && t.start < offset && offset < t.end)) return [];
    const before = file.text.slice(0, offset), prefix = /[A-Za-z_][A-Za-z0-9_]*$/.exec(before)?.[0] || '';
    const wordStart = offset - prefix.length;
    const wordEnd = offset + (/^[A-Za-z0-9_]*/.exec(file.text.slice(offset))[0].length);
    const line = before.slice(before.lastIndexOf('\n') + 1);
    const importMatch = /^\s*import\s+([\w.]*)$/.exec(line) || /^\s*.*\bfrom\s+([\w.]*)$/.exec(line);
    if (importMatch) {
      const fragment = importMatch[1]; const start = offset - fragment.length;
      const names = [...this.workspace.files.values()].filter(candidate => candidate !== file)
        .map(candidate => this.workspace.moduleName(candidate));
      return [...new Set(names)].filter(name => name.startsWith(fragment)).map(name => ({ label: name, kind: 9, detail: 'Less module', textEdit: { range: range(file, start, offset), newText: name } }));
    }
    const preceding = file.tokens.filter(t => t.end <= wordStart); const dot = preceding.at(-1);
    const afterThrows = dot?.text === 'throws' || (dot?.text === '(' && preceding.at(-2)?.text === 'throws');
    const contextual = !memberAccess.has(dot?.text) && !afterThrows
      ? this.expressionContext(file, preceding.length, offset) : null;
    const expectedTypes = contextual?.types || [];
    if (['(', ',', '['].includes(trigger) && !contextual && !afterThrows) return [];
    const typeRank = type => {
      const bare = t => typeText({ ...t, constant: false, reference: false });
      return type && expectedTypes.some(t => bare(t) === bare(type) ||
        (type.name === 'null' && (t.nullable || t.pointer))) ? '0' : '1';
    };
    let candidates = [], receiver;
    if (['.', '?.', '::'].includes(dot?.text)) {
      const end = file.tokens.indexOf(dot), start = expressionStart(file, end);
      const namespace = this.workspace.moduleReceiver(file, start, end, offset);
      const pathPrefix = file.tokens.slice(start, end).map(token => token.text).join('') + '.';
      const submodules = dot.text === '.' &&
        !this.workspace.visible(file, offset).some(s => s.name === file.tokens[start]?.text)
        ? this.workspace.imports(file).filter(imp => imp.qualifier && imp.qualifier.startsWith(pathPrefix)) : [];
      if (namespace?.file || submodules.length) {
        if (namespace?.file)
          candidates = namespace.file.roots.filter(s => s.exported &&
            (!namespace.names.length || namespace.names.includes(s.name))).map(s => ({ symbol: s }));
        for (const imp of submodules) {
          const name = imp.qualifier.slice(pathPrefix.length).split('.')[0];
          candidates.push({ symbol: { name, kind: 'module', docs: imp.module, builtin: true } });
        }
      }
      else {
        receiver = this.workspace.infer(file, start, end, offset);
        const staticAccess = this.typeReceiver(file, start, end, offset);
        candidates = this.workspace.members(file, receiver, offset, { static: staticAccess }).map(symbol => ({ symbol }));
        if (dot.text === '::' && staticAccess) {
          const declaration = this.workspace.typeSymbol(file, receiver);
          const addQuery = (name, docs, generic = false, result = 'var') => candidates.push({
            symbol: { name, kind: generic ? 'keyword' : 'function', type: { name: result }, params: [], docs, builtin: true }
          });
          if (['class', 'enum'].includes(declaration?.kind))
            addQuery('Name', 'The declared name of this class or enum, without module or generic arguments.', false, 'string');
          if (declaration?.kind === 'class' && !declaration.modifiers?.includes('static'))
            addQuery('Instances', 'Snapshot of the live instances of this class and its subclasses.');
          if (['class', 'interface'].includes(declaration?.kind)) addQuery('DerivedTypes', 'Derived types visible in the loaded modules.');
          if (declaration?.kind === 'annotation') addQuery('Dispatch', 'Invoke matching annotated handlers.', true);
          addQuery('HasAnnotation', 'Check whether the type carries the specified annotation.', true);
          addQuery('GetAnnotation', 'Read the specified annotation and its arguments.', true);
        }
        if (this.autoImports && !staticAccess && !receiver.arrays?.length) for (const source of this.workspace.files.values()) for (const symbol of source.symbols) {
          if (symbol.exported && symbol.extensionType?.name === receiver.name &&
              !file.imports.some(imp => imp.module === this.workspace.moduleName(source) && imp.names.length === 0) &&
              !candidates.some(c => same(c.symbol, symbol))) { const adapted = this.workspace.extension(symbol, receiver); if (adapted) candidates.push({ symbol: adapted, module: this.workspace.moduleName(source) }); }
        }
      }
    } else {
      candidates = this.workspace.visible(file, offset).map(symbol => ({ symbol }));
      for (const name of [...primitives, ...keywords, ...contextualKeywords]) candidates.push({ symbol: { name, kind: 'keyword', type: { name }, docs: '', builtin: true } });
      for (const imp of this.workspace.imports(file)) {
        const name = imp.qualifier && imp.qualifier.split('.')[0];
        if (name && !candidates.some(c => c.symbol.name === name))
          candidates.push({ symbol: { name, kind: 'module', docs: imp.module, builtin: true } });
      }
      if (this.autoImports && (!contextual || prefix)) {
        const visible = new Set(candidates.map(c => c.symbol.name));
        for (const source of this.workspace.files.values()) if (source !== file && !this.workspace.moduleName(source).startsWith('std.internal.')) for (const symbol of source.roots) if (symbol.exported && !visible.has(symbol.name) && (!symbol.name.startsWith('__') || symbol.nativeSymbol)) candidates.push({ symbol, module: this.workspace.moduleName(source) });
      }
    }
    const seen = new Set(), output = [];
    for (const candidate of candidates) {
      const symbol = candidate.symbol;
      if (dot?.text === '@' && symbol.kind !== 'annotation') continue;
      if (afterThrows && !record(symbol) && !['typeAlias', 'typeParameter'].includes(symbol.kind) &&
          !(primitives.has(symbol.name) && !['void', 'var', 'type'].includes(symbol.name))) continue;
      if ((callable(symbol) && /^operator(?: |\[|\()/.test(symbol.name)) || (prefix && !symbol.name.toLowerCase().startsWith(prefix.toLowerCase()))) continue;
      const key = symbol.name + ':' + (callable(symbol) ? signature(symbol) : symbol.kind) + ':' + (candidate.module || ''); if (seen.has(key)) continue; seen.add(key);
      const isFunction = callable(symbol), alreadyOpen = /^\s*\(/.test(file.text.slice(wordEnd));
      const required = (symbol.params || []).filter(p => p.default === undefined);
      const insertion = isFunction && !alreadyOpen ? symbol.name + '(' + required.map((p, i) => '${' + (i + 1) + ':' + p.name + '}').join(', ') + ')$0' : symbol.name;
      const effective = symbol.type?.name === 'var' ? this.workspace.symbolType(this.file(symbol.uri) || file, symbol, offset) : symbol.type;
      const detail = isFunction ? signature(symbol, receiver) : symbol.kind === 'keyword' ? 'Less keyword' : symbol.kind === 'module' ? 'Module ' + symbol.docs : `${typeText(effective)} ${symbol.name}`;
      let contextualType = effective;
      if (record(symbol) || symbol.kind === 'typeAlias') contextualType = null;
      if (symbol.kind === 'keyword')
        contextualType = ['true', 'false'].includes(symbol.name) ? { name: 'bool' } :
          symbol.name === 'null' ? { name: 'null' } : null;
      const priority = expectedTypes.length ? typeRank(contextualType) : '';
      output.push({ label: symbol.name, labelDetails: { description: candidate.module || (isFunction ? typeText(effective) : '') }, kind: symbol.kind === 'keyword' ? 14 : symbol.kind === 'module' ? 9 : kinds[symbol.kind] || 6, detail, documentation: { kind: 'markdown', value: symbol.docs || '' }, sortText: priority + (candidate.module ? '3' : symbol.builtin ? '2' : '0') + symbol.name, filterText: symbol.name, insertTextFormat: isFunction && !alreadyOpen ? 2 : 1, textEdit: { range: range(file, wordStart, wordEnd), newText: insertion }, additionalTextEdits: this.importEdits(file, symbol, candidate.module), command: isFunction ? { title: 'Parameter hints', command: 'editor.action.triggerParameterHints' } : undefined });
      if (output.length >= 400) break;
    }
    return output;
  }
  hover(uri, pos) {
    const file = this.file(uri); if (!file) return null;
    const offset = offsetAt(file, pos), index = tokenAt(file, offset); if (index < 0) return null;
    const candidates = this.candidates(file, index, offset); if (!candidates.length) return null;
    const lines = candidates.slice(0, 8).map(symbol => {
      const type = this.workspace.symbolType(this.file(symbol.uri) || file, symbol, offset);
      const label = symbol.compilerSignature || (symbol.kind === "typeAlias" ? `type ${symbol.name} = ${typeText(symbol.type)}` : callable(symbol) ? signature(symbol) : `${record(symbol) ? symbol.kind + ' ' : typeText(type) + ' '}${symbol.name}${record(symbol) && symbol.typeParams?.length ? '<' + symbol.typeParams.join(', ') + '>' : ''}`);
      const module = symbol.uri && this.file(symbol.uri) ? this.workspace.moduleName(this.file(symbol.uri)) : 'built-in';
      return '```less\n' + label + '\n```\n' + (symbol.docs || '') + '\n\n' + module;
    });
    return { contents: { kind: 'markdown', value: lines.join('\n\n---\n\n') }, range: range(file, file.tokens[index].start, file.tokens[index].end) };
  }
  definitions(uri, pos) {
    const file = this.file(uri); if (!file) return [];
    const offset = offsetAt(file, pos);
    const imp = file.imports.find(imp => imp.nameStart <= offset && offset <= imp.nameEnd);
    if (imp) { const module = this.workspace.module(file, imp.module); return module ? [{ uri: module.uri, range: range(module, 0, 0) }] : []; }
    return this.resolve(file, tokenAt(file, offset), offset).filter(s => s.uri).map(symbol => { symbol = actual(symbol); return { uri: symbol.uri, range: range(this.file(symbol.uri), symbol.nameStart, symbol.nameEnd) }; });
  }
  callCandidates(file, open, offset) {
    if (open < 1 || file.tokens[open].text !== '(') return [];
    let nameIndex = open - 1;
    if (file.tokens[nameIndex].text === '>') { let depth = 1; for (nameIndex--; nameIndex >= 0; nameIndex--) { if (file.tokens[nameIndex].text === '>') depth++; if (file.tokens[nameIndex].text === '<' && --depth === 0) { nameIndex--; break; } } }
    if (!expressionName(file.tokens[nameIndex])) return [];
    const direct = file.symbols.find(symbol => symbol.initializer?.constructorOpen === open);
    if (!direct && file.symbols.some(symbol => callable(symbol) && symbol.nameStart === file.tokens[nameIndex].start))
      return [];
    let candidates;
    if (direct) candidates = this.workspace.constructors(file, direct.type, offset);
    else {
      const targets = this.candidates(file, nameIndex, offset);
      candidates = targets.filter(callable);
      if (!candidates.length) {
        const typed = parseType(file.tokens, nameIndex, open)?.type;
        candidates = targets.flatMap(symbol => {
          if (record(symbol)) return this.workspace.constructors(file, typed || symbol.type, offset, symbol);
          if (symbol.kind === 'typeAlias') return this.workspace.constructors(file, typed || { name: symbol.name }, offset);
          return [];
        });
      }
    }
    return candidates;
  }
  expressionContext(file, end, offset) {
    const { tokens } = file;
    for (let open = activeExpression(file, end); open >= 0; open = activeExpression(file, open)) {
      if (['if', 'while'].includes(tokens[open].text)) return { types: [{ name: 'bool' }] };
      if (tokens[open].text === '[') {
        const type = this.workspace.infer(file, expressionStart(file, open), open, offset);
        if (type.name === 'map') return { types: type.args.slice(0, 1) };
        if (type.arrays?.length || ['string', 'Array'].includes(type.name)) return { types: [{ name: 'usize' }] };
      }
      const candidates = this.callCandidates(file, open, offset);
      if (!candidates.length) continue;
      const parts = argumentsBefore(file, open, end);
      const active = parts.length - 1;
      const completed = parts.slice(0, active).map(([a, b]) => this.workspace.infer(file, a, b, offset));
      const exact = candidates.filter(symbol => completed.every((type, i) =>
        type.name === 'unknown' || symbol.params[i]?.type.name === type.name));
      const relevant = exact.length ? exact : candidates;
      const types = relevant.map(symbol => symbol.params[active]?.type).filter(Boolean);
      return { types, active, candidates, parts };
    }
    return null;
  }
  signatureHelp(uri, pos) {
    const file = this.file(uri); if (!file) return null;
    const offset = offsetAt(file, pos);
    const end = file.tokens.filter(token => token.start < offset).length;
    const context = this.expressionContext(file, end, offset);
    if (!context?.candidates) return null;
    const { candidates, active, parts } = context;
    const actualArgs = parts.filter(([a, b]) => a < b).map(([a, b]) => this.workspace.infer(file, a, b, offset));
    const chosen = this.workspace.choose(candidates, actualArgs, file, offset)?.symbol;
    return { signatures: candidates.map(symbol => ({ label: symbol.compilerSignature || signature(symbol), documentation: symbol.docs, parameters: (symbol.params || []).map(p => ({ label: `${typeText(p.type)} ${p.name}${p.default !== undefined ? ' = ' + p.default : ''}` })), activeParameter: Math.min(active, Math.max(0, symbol.params.length - 1)) })), activeSignature: Math.max(0, candidates.indexOf(chosen)), activeParameter: active };
  }
  documentSymbols(uri) {
    const file = this.file(uri); if (!file) return [];
    const convert = symbol => ({ name: symbol.name, detail: callable(symbol) ? signature(symbol) : typeText(symbol.type), kind: symbolKinds[symbol.kind] || 13, range: range(file, symbol.start, symbol.end), selectionRange: range(file, symbol.nameStart, symbol.nameEnd), children: symbol.members.filter(s => !['parameter', 'variable', 'typeParameter'].includes(s.kind)).map(convert) });
    return file.roots.map(convert);
  }
  workspaceSymbols(query) {
    const output = [];
    for (const file of this.workspace.files.values()) for (const symbol of file.symbols) if (!['variable', 'parameter'].includes(symbol.kind) && symbol.name.toLowerCase().includes(query.toLowerCase())) output.push({ name: symbol.name, kind: symbolKinds[symbol.kind] || 13, containerName: symbol.parent?.name || this.workspace.moduleName(file), location: { uri: file.uri, range: range(file, symbol.nameStart, symbol.nameEnd) } });
    return output.slice(0, 300);
  }
  references(uri, pos, declarations = true) {
    const file = this.file(uri); if (!file) return [];
    const offset = offsetAt(file, pos), index = tokenAt(file, offset), targets = this.resolve(file, index, offset);
    if (!targets.length) return [];
    const output = [];
    for (const source of this.workspace.files.values()) for (let i = 0; i < source.tokens.length; i++) {
      const token = source.tokens[i]; if (token.kind !== 'id' || token.text !== targets[0].name) continue;
      const matches = this.resolve(source, i, token.start).some(s => targets.some(target => same(s, target)));
      if (matches && (declarations || !targets.some(s => actual(s).uri === source.uri && actual(s).nameStart === token.start))) output.push({ uri: source.uri, range: range(source, token.start, token.end) });
    }
    return output;
  }
  prepareRename(uri, pos) {
    const file = this.file(uri); if (!file) return null;
    const offset = offsetAt(file, pos), index = tokenAt(file, offset), symbol = this.resolve(file, index, offset)[0];
    if (!symbol || !['variable', 'parameter'].includes(symbol.kind)) return null;
    return { range: range(file, file.tokens[index].start, file.tokens[index].end), placeholder: symbol.name };
  }
  rename(uri, pos, name) {
    if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(name) || keywords.has(name) || primitives.has(name) || /^__lr_|^__less_|^less_rt$/.test(name)) return null;
    if (!this.prepareRename(uri, pos)) return null;
    const file = this.file(uri), offset = offsetAt(file, pos), symbol = this.resolve(file, tokenAt(file, offset), offset)[0];
    if (file.symbols.some(s => s !== symbol && s.name === name && Math.max(s.scopeStart, symbol.scopeStart) <= Math.min(s.scopeEnd, symbol.scopeEnd))) return null;
    const changes = {};
    for (const reference of this.references(uri, pos)) (changes[reference.uri] ||= []).push({ range: reference.range, newText: name });
    return { changes };
  }
  inlayHints(uri, requested) {
    if (!this.inlayEnabled) return [];
    const file = this.file(uri); if (!file) return [];
    const output = [], first = offsetAt(file, requested.start), last = offsetAt(file, requested.end);
    for (const symbol of file.symbols) if (symbol.type?.name === 'var' && symbol.nameEnd >= first && symbol.nameEnd <= last) {
      const type = this.workspace.symbolType(file, symbol, symbol.nameEnd);
      if (type.name !== 'unknown' && type.name !== 'var') output.push({ position: position(file, symbol.nameEnd), label: ': ' + typeText(type), kind: 1, paddingLeft: false });
    }
    for (let i = 1; i < file.tokens.length; i++) if (file.tokens[i].text === '(' && file.pairs.has(i) && file.tokens[i].start >= first && file.tokens[i].start <= last && file.tokens[i - 1].kind === 'id' && !file.symbols.some(s => s.nameStart === file.tokens[i - 1].start && callable(s))) {
      const candidates = this.candidates(file, i - 1, file.tokens[i].start).filter(callable);
      const parts = split(file.tokens, i + 1, file.pairs.get(i));
      const args = parts.map(([a, b]) => this.workspace.infer(file, a, b, file.tokens[i].start));
      const chosen = this.workspace.choose(candidates, args, file, file.tokens[i].start)?.symbol;
      parts.forEach(([a, b], index) => { const param = chosen?.params[index]; if (param && !(b - a === 1 && file.tokens[a].text === param.name)) output.push({ position: position(file, file.tokens[a].start), label: param.name + ':', kind: 2, paddingRight: true }); });
    }
    return output.slice(0, 500);
  }
  folding(uri) {
    const file = this.file(uri); if (!file) return [];
    const output = [];
    for (const [a, b] of file.pairs) if (a < b && file.tokens[a].text === '{') { const start = position(file, file.tokens[a].start), end = position(file, file.tokens[b].start); if (start.line < end.line) output.push({ startLine: start.line, endLine: end.line, kind: 'region' }); }
    return output;
  }
  semanticTokens(uri) {
    const file = this.file(uri); if (!file) return { data: [] };
    const result = []; let previousLine = 0, previousColumn = 0;
    const legend = ['class', 'struct', 'interface', 'enum', 'enumMember', 'function', 'method', 'property', 'variable', 'parameter', 'typeParameter', 'namespace'];
    for (let i = 0; i < file.tokens.length; i++) {
      const token = file.tokens[i]; if (token.kind !== 'id' || keywords.has(token.text) || primitives.has(token.text)) continue;
      const symbol = this.resolve(file, i, token.start)[0];
      let kind = symbol?.kind === 'typeAlias' ? 'typeParameter' : symbol?.kind === 'field' ? 'property' : symbol?.kind === 'global' ? 'variable' : symbol?.kind;
      if (!kind && file.imports.some(imp => imp.alias === token.text)) kind = 'namespace';
      const type = legend.indexOf(kind); if (type < 0) continue;
      const pos = position(file, token.start); const deltaLine = pos.line - previousLine;
      const declaration = symbol && actual(symbol).uri === uri && actual(symbol).nameStart === token.start;
      const flags = (declaration ? 1 : 0) | (symbol?.type?.constant || symbol?.modifiers?.includes('const') ? 2 : 0) | (symbol?.modifiers?.includes('static') ? 4 : 0);
      result.push(deltaLine, deltaLine ? pos.character : pos.character - previousColumn, token.end - token.start, type, flags); previousLine = pos.line; previousColumn = pos.character;
    }
    return { data: result };
  }
}
module.exports = { Services, position, offsetAt, range, tokenAt, expressionStart, kinds, symbolKinds };
