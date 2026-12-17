'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { fileURLToPath, pathToFileURL } = require('node:url');
const { parse, parseType, typeText, substitute, split, primitives } = require('./syntax.cjs');
const excluded = new Set(['.git', '.idea', '.vscode', 'node_modules', 'dist', 'out', 'target', '.pnpm', 'bin', 'obj']);
const toPath = uri => { try { return fileURLToPath(uri); } catch { return null; } };
const normalize = value => path.resolve(value);
const pathKey = value => process.platform === 'win32' ? path.resolve(value).toLowerCase() : path.resolve(value);
const inside = (file, root) => { const relative = path.relative(root, file); return relative === '' || (!relative.startsWith('..' + path.sep) && relative !== '..' && !path.isAbsolute(relative)); };
const named = name => ({ name, args: [], arrays: [] });
const callable = symbol => ['function', 'method', 'constructor'].includes(symbol?.kind);
const record = symbol => ['class', 'struct', 'interface', 'enum', 'annotation'].includes(symbol?.kind);
function signature(symbol, receiver) {
  const bindings = {};
  (symbol.parent?.typeParams || []).forEach((name, index) => { if (receiver?.args?.[index]) bindings[name] = receiver.args[index]; });
  const result = symbol.type?.name === 'this' && receiver ? { ...receiver, reference: !symbol.modifiers?.includes('new') } : substitute(symbol.type, bindings);
  const errors = (symbol.errorTypes || []).map(type => typeText(substitute(type, bindings)));
  const throws = errors.length ? ' throws ' + (errors.length === 1 ? errors[0] : '(' + errors.join(', ') + ')') : '';
  const name = symbol.kind === 'constructor' ? symbol.name : `${typeText(result)} ${symbol.name}`;
  return `${name}${symbol.typeParams?.length ? '<' + symbol.typeParams.join(', ') + '>' : ''}(${(symbol.params || []).map(p => `${p.mode ? p.mode + ' ' : ''}${typeText(substitute(p.type, bindings))} ${p.name}${p.default !== undefined ? ' = ' + p.default : ''}`).join(', ')})${symbol.modifiers?.includes('constMethod') ? ' const' : ''}${throws}`;
}

class Workspace {
  constructor(roots = [], libraryRoots = [], maxFiles = 5000) {
    this.roots = roots.map(normalize); this.libraryRoots = libraryRoots.map(normalize); this.maxFiles = maxFiles;
    this.files = new Map(); this.open = new Set(); this.pathUris = new Map(); this.generation = 0;
  }
  uriForPath(filename) { return this.pathUris.get(pathKey(filename)) || pathToFileURL(filename).href; }
  set(uri, text) {
    const filename = toPath(uri);
    if (filename) {
      const key = pathKey(filename), previous = this.pathUris.get(key) || pathToFileURL(filename).href;
      if (previous !== uri) { this.files.delete(previous); this.open.delete(previous); }
      this.pathUris.set(key, uri);
    }
    const file = parse(text, uri); this.files.set(uri, file); this.open.add(uri); return file;
  }
  close(uri) { this.open.delete(uri); const file = toPath(uri); if (file && fs.existsSync(file)) { try { this.files.set(uri, parse(fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, ''), uri)); } catch { this.files.delete(uri); } } else this.files.delete(uri); }
  moduleName(file) {
    const filename = toPath(file.uri); if (!filename) return '';
    const roots = [...this.libraryRoots, ...this.roots];
    const root = roots.find(root => inside(filename, root));
    return root ? path.relative(root, filename).replace(/\.(les|lss|less)$/i, '').split(path.sep).join('.') : path.basename(filename, path.extname(filename));
  }
  module(importer, name) {
    const filename = toPath(importer.uri);
    const roots = [filename && path.dirname(filename), ...this.libraryRoots, ...this.roots].filter(Boolean);
    for (const root of roots) for (const extension of ['.les', '.lss', '.less']) {
      const candidate = path.resolve(root, ...name.split('.')) + extension;
      const uri = this.uriForPath(candidate);
      if (this.files.has(uri)) return this.files.get(uri);
    }
    return null;
  }
  async refresh() {
    const generation = ++this.generation, visited = new Set(), seenUris = new Set(); let count = 0;
    const visit = async directory => {
      if (generation !== this.generation || count >= this.maxFiles || visited.has(directory)) return;
      visited.add(directory);
      let entries; try { entries = await fs.promises.readdir(directory, { withFileTypes: true }); } catch { return; }
      for (const entry of entries) {
        if (generation !== this.generation || count >= this.maxFiles) break;
        const filename = path.join(directory, entry.name);
        if (entry.isSymbolicLink()) continue;
        if (entry.isDirectory()) { if (!excluded.has(entry.name) && !/^build|^cmake-build|^\./.test(entry.name)) await visit(filename); }
        else if (entry.isFile() && /\.(les|lss)$/i.test(entry.name)) {
          const uri = this.uriForPath(filename); count++; seenUris.add(uri);
          if (this.open.has(uri)) continue;
          try { const stat = await fs.promises.stat(filename); if (stat.size <= 1024 * 1024) { const text = await fs.promises.readFile(filename, 'utf8'); if (!this.open.has(uri)) this.files.set(uri, parse(text.replace(/^\uFEFF/, ''), uri)); } } catch {}
        }
      }
    };
    for (const root of [...this.libraryRoots, ...this.roots]) await visit(root);
    // Imports may deliberately use .less; never crawl unrelated Less/CSS files.
    for (const file of [...this.files.values()]) for (const imp of file.imports) {
      const dirname = toPath(file.uri); if (!dirname) continue;
      for (const root of [path.dirname(dirname), ...this.libraryRoots, ...this.roots]) {
        const filename = path.resolve(root, ...imp.module.split('.')) + '.less';
        const uri = this.uriForPath(filename);
        if (this.open.has(uri) || this.files.has(uri)) break;
        try { const stat = await fs.promises.stat(filename); if (stat.size <= 1024 * 1024 && stat.isFile()) { { const text = await fs.promises.readFile(filename, 'utf8'); if (!this.open.has(uri)) this.files.set(uri, parse(text.replace(/^\uFEFF/, ''), uri)); } seenUris.add(uri); break; } } catch {}
      }
    }
    if (generation === this.generation) for (const [uri] of this.files) if (!seenUris.has(uri) && !this.open.has(uri)) { const filename = toPath(uri); if (!filename || !fs.existsSync(filename)) this.files.delete(uri); }
  }
  imports(file) {
    return file.imports.map(imp => {
      const source = this.module(file, imp.module);
      const importerPath = toPath(file.uri), sourcePath = source && toPath(source.uri);
      const sibling = !imp.module.includes('.') && importerPath && sourcePath &&
        path.dirname(importerPath) === path.dirname(sourcePath);
      const qualifier = imp.alias || (imp.qualified && ((sibling ? '.' : '') + imp.module));
      return { ...imp, file: source, qualifier };
    });
  }
  moduleReceiver(file, start, end, offset) {
    const { tokens } = file;
    const name = tokens.slice(start, end).map(token => token.text).join('');
    const imported = this.imports(file).find(imp => imp.qualifier === name);
    if (!imported || (tokens[start]?.text !== '.' &&
        this.visible(file, offset).some(symbol => symbol.name === tokens[start]?.text))) return null;
    return imported;
  }
  qualifiedDeclaration(file, name) {
    const dot = name.lastIndexOf('.');
    if (dot < 0) return null;
    const member = name.slice(dot + 1);
    const imp = this.imports(file).find(imp => imp.qualifier === name.slice(0, dot));
    return imp?.file?.roots.find(symbol => symbol.exported && symbol.name === member &&
      (!imp.names.length || imp.names.includes(member))) || null;
  }
  visible(file, offset) {
    const local = file.symbols.filter(s => !s.extensionType && (!s.parent || (!record(s.parent) && s.parent.kind !== 'extension')) && s.scopeStart <= offset && offset <= s.scopeEnd && (['typeAlias', 'function', 'global', 'class', 'struct', 'interface', 'enum', 'parameter'].includes(s.kind) || s.nameStart <= offset));
    // Nested declarations shadow outer declarations, but overload sets share a scope.
    const result = []; const depths = new Map();
    for (const symbol of local.sort((a, b) => b.scopeStart - a.scopeStart || b.nameStart - a.nameStart)) {
      const key = symbol.name; if (depths.has(key) && depths.get(key) > symbol.scopeStart) continue;
      depths.set(key, symbol.scopeStart); result.push(symbol);
    }
    const owner = this.owner(file, offset);
    if (owner) {
      const staticContext = owner.modifiers?.includes('static') || owner.members.some(s =>
        s.modifiers?.includes('static') && s.start <= offset && offset <= s.end);
      result.push(...this.members(file, owner.type, offset, { includePrivate: true, static: staticContext }).filter(s => s.access !== 'private' || s.parent === owner));
      result.push(...owner.members.filter(s => s.kind === 'typeParameter'));
    }
    const ownNames = new Set(result.map(s => s.name));
    for (const imp of this.imports(file)) if (imp.file) for (const symbol of imp.file.roots) {
      if (symbol.exported && !ownNames.has(symbol.name) && (!imp.names.length || imp.names.includes(symbol.name))) result.push(symbol);
    }
    return result;
  }
  owner(file, offset) { return file.symbols.filter(s => record(s) && s.bodyStart <= offset && offset <= s.end).sort((a, b) => b.start - a.start)[0]; }
  constructors(file, type, offset, declaration = this.typeSymbol(file, type)) {
    if (!['class', 'struct'].includes(declaration?.kind) || declaration.modifiers?.includes('static')) return [];
    const owner = this.owner(file, offset);
    const expanded = this.expandType(file, type);
    const bindings = Object.fromEntries((declaration.typeParams || []).flatMap((name, i) =>
      expanded.args?.[i] ? [[name, expanded.args[i]]] : []));
    return declaration.members.filter(member => member.kind === 'constructor' &&
      (member.access === 'public' || member.parent === owner)).map(member => ({
      ...member, declaration: member, type: expanded,
      params: member.params.map(param => ({ ...param, type: substitute(param.type, bindings) }))
    }));
  }
  typeSymbol(file, type) {
    type=this.expandType(file,type);
    if (type?.aliasSource) file=this.files.get(type.aliasSource) || file;
    if (!type || primitives.has(type.name)) return null;
    if (type.name.includes('.')) return this.qualifiedDeclaration(file, type.name);
    if (type.name.includes('::')) {
      const parts = type.name.split('::');
      for (const source of [file, ...this.files.values()]) {
        let found = source.roots.find(s => record(s) && s.name === parts[0]);
        for (const name of parts.slice(1)) found = found?.members.find(s => record(s) && s.name === name);
        if (found) return found;
      }
      return null;
    }
    const local = file.roots.find(s => record(s) && s.name === type.name); if (local) return local;
    for (const imp of this.imports(file)) if (imp.file) { const found = imp.file.roots.find(s => record(s) && s.name === type.name && s.exported); if (found) return found; }
    // Return types may refer to another module's exported type.
    for (const source of this.files.values()) { const found = source.roots.find(s => record(s) && s.name === type.name && s.exported); if (found) return found; }
    return null;
  }
  expandType(file,type,depth=0) {
    if (!type || depth>16) return type;
    const qualified = this.qualifiedDeclaration(file, type.name);
    let alias = qualified?.kind === 'typeAlias' ? qualified :
      file.roots.find(s => s.kind === 'typeAlias' && s.name === type.name);
    let source = alias && this.files.get(alias.uri) || file;
    if (!alias) for (const imp of this.imports(file)) if (imp.file && (!imp.names.length || imp.names.includes(type.name))) {
      const found=imp.file.roots.find(s=>s.kind==='typeAlias' && s.exported && s.name===type.name);
      if (found) { alias=found; source=imp.file; break; }
    }
    if (!alias) return { ...type, args:(type.args || []).map(arg=>this.expandType(file,arg,depth+1)) };
    if ((alias.typeParams || []).length !== (type.args || []).length) return type;
    const bindings = Object.fromEntries((alias.typeParams || []).map((name, i) =>
      [name, this.expandType(file, type.args[i], depth + 1)]));
    const target=this.expandType(source,substitute(alias.type, bindings),depth+1);
    return { ...target, reference:!!target.reference || !!type.reference, constant:!!target.constant || !!type.constant,
      pointer:!!target.pointer || !!type.pointer, nullable:!!target.nullable || !!type.nullable,
      arrays:[...(target.arrays || []),...(type.arrays || [])],aliasSource:target.aliasSource || source.uri };
  }
  members(file, type, offset = 0, options = {}) {
    if (!type) return [];
    type=this.expandType(file,type);
    const result = [], visited = new Set(), owner = this.owner(file, offset);
    const add = recordSymbol => {
      if (!recordSymbol || visited.has(recordSymbol)) return; visited.add(recordSymbol);
      const names = new Set(result.map(s => s.name));
      for (const member of recordSymbol.members || []) {
        if (member.kind === 'typeParameter') continue;
        if (member.kind === 'constructor' || names.has(member.name)) continue;
        if (!options.includePrivate && member.access === 'private' && owner !== recordSymbol) continue;
        if (!options.includePrivate && member.access === 'protected' && !owner) continue;
        if (options.static && !member.modifiers?.includes('static') && member.kind !== 'enumMember' && !record(member) &&
            !(recordSymbol.modifiers?.includes('static') && member.kind === 'field' && member.modifiers?.includes('const'))) continue;
        if (type.constant && callable(member) && !member.modifiers?.includes('constMethod') && !member.modifiers?.includes('static')) continue;
        const bindings = {}; (recordSymbol.typeParams || []).forEach((name, i) => { if (type.args?.[i]) bindings[name] = type.args[i]; });
        result.push({ ...member, declaration: member, type: member.type?.name === 'this' ? { ...type, reference: !member.modifiers?.includes('new'), constant: member.modifiers?.includes('new') ? false : type.constant } : substitute(member.type, bindings), params: (member.params || []).map(p => ({ ...p, type: substitute(p.type, bindings) })) });
      }
      if (recordSymbol.base) add(this.typeSymbol(this.files.get(recordSymbol.uri) || file, named(recordSymbol.base)));
      for (const name of recordSymbol.interfaces || []) add(this.typeSymbol(file, named(name)));
    };
    if (!type.arrays?.length && !type.pointer) add(this.typeSymbol(file, type));
    if (!options.static) {
      const sources = [file, ...this.imports(file).filter(i => !i.names.length).map(i => i.file).filter(Boolean)];
      for (const source of sources) for (const symbol of source.symbols) if (symbol.extensionType?.name === type.name && (source === file || symbol.exported) && !type.arrays?.length) {
        const constExtension = symbol.extensionType.constant;
        const adapted = this.extension(symbol, type);
        if ((!type.constant || constExtension) && adapted && !result.some(s => s.name === symbol.name && !s.extensionType)) result.push(adapted);
      }
      result.push(...builtins(type));
    }
    return result;
  }
  extension(symbol, receiver) {
    if (!symbol.extensionType || (receiver.constant && !symbol.extensionType.constant)) return null;
    const variables = new Set(symbol.parent?.typeParams || []), bindings = {};
    const match = (pattern, actual) => {
      if (!pattern || !actual) return false;
      if (variables.has(pattern.name)) {
        const dimensions = pattern.arrays || [], actualDimensions = actual.arrays || [];
        if (dimensions.length > actualDimensions.length || (pattern.pointer && !actual.pointer) || (pattern.nullable && !actual.nullable)) return false;
        if (dimensions.some((n, i) => n !== actualDimensions[actualDimensions.length - dimensions.length + i])) return false;
        const type = { ...actual, arrays: actualDimensions.slice(0, actualDimensions.length - dimensions.length), pointer: pattern.pointer ? false : actual.pointer, nullable: pattern.nullable ? false : actual.nullable, reference: false, constant: false };
        if (bindings[pattern.name]) return typeText(bindings[pattern.name]) === typeText(type);
        bindings[pattern.name] = type; return true;
      }
      return pattern.name === actual.name && !!pattern.pointer === !!actual.pointer && !!pattern.nullable === !!actual.nullable &&
        JSON.stringify(pattern.arrays || []) === JSON.stringify(actual.arrays || []) && (pattern.args || []).length === (actual.args || []).length &&
        (pattern.args || []).every((arg, i) => match(arg, actual.args[i]));
    };
    if (!match(symbol.extensionType, receiver)) return null;
    const result = substitute(symbol.type, bindings);
    return { ...symbol, declaration: symbol, type: result?.name === 'this' ? { ...receiver, reference: result.reference, pointer: result.pointer, constant: result.constant, nullable: result.nullable } : result,
      params: (symbol.params || []).map(p => ({ ...p, type: substitute(p.type, bindings) })) };
  }
  symbolType(file, symbol, offset, depth = 0) {
    if (!symbol || depth > 14) return named('unknown');
    const authoritative = this.semantic?.symbol(file, symbol);
    if (authoritative?.type && !['unknown', 'var'].includes(authoritative.type.name)) return authoritative.type;
    if (symbol.type?.name === 'this') {
      let owner = symbol.parent;
      while (owner && !record(owner)) owner = owner.parent;
      if (owner) {
        const names = []; for (let scope = owner; scope; scope = scope.parent) if (record(scope)) names.unshift(scope.name);
        return { ...owner.type, ...symbol.type, name: names.join('::'), args: owner.type.args };
      }
    }
    if (symbol.iteration) {
      if (symbol.iteration.index) return named('usize');
      const collection = this.infer(file, symbol.iteration.start, symbol.iteration.end, offset, depth + 1);
      if (collection.arrays?.length) return { ...collection, arrays: collection.arrays.slice(0, -1) };
      if (collection.name === 'string') return named('char');
      if (collection.name === 'Array') return collection.args?.[0] || named('unknown');
      const members = this.members(file, collection, offset);
      const iterator = members.find(s => s.name === 'iterate' && callable(s));
      if (iterator) {
        const origin = this.files.get(iterator.uri) || file;
        const next = this.members(origin, iterator.type, offset).find(s => s.name === 'next' && callable(s));
        if (next) return next.type;
      }
      const values = members.find(s => s.name === 'values' && callable(s));
      if (values?.type.arrays?.length) return { ...values.type, arrays: values.type.arrays.slice(0,-1) };
      const at = members.find(s => s.name === 'at' && callable(s));
      if (at) return at.type;
      return named('int');
    }
    if (symbol.type?.name !== 'var') {
      if (symbol.kind === 'parameter' && symbol.mode !== 'new' && !symbol.type.reference &&
          (symbol.type.name === 'string' || ['class', 'struct'].includes(this.typeSymbol(file, symbol.type)?.kind)) && !symbol.type.arrays?.length && !symbol.type.pointer)
        return { ...symbol.type, reference: true, constant: true };
      return this.expandType(file,symbol.type);
    }
    if (symbol.initializer?.constructedType) return symbol.initializer.constructedType;
    if (symbol.initializer) return this.infer(file, symbol.initializer.start, symbol.initializer.end, offset, depth + 1);
    if (symbol.returns?.length) {
      const returns = symbol.returns.map(({ start, end }) =>
        this.infer(file, start, end, file.tokens[start]?.start ?? symbol.nameStart, depth + 1));
      const result = returns.find(type => type.name !== 'null');
      if (result && !['unknown', 'var'].includes(result.name) &&
          returns.every(type => type.name === 'null' || typeText(type) === typeText(result)))
        return returns.some(type => type.name === 'null') ? { ...result, nullable: true } : result;
    }
    return named('unknown');
  }
  choose(candidates, args, file, offset, receiver, explicit = []) {
    let best = null, score = -Infinity;
    for (const symbol of candidates) {
      if (!callable(symbol)) continue;
      const params = symbol.params || []; let rank = 0;
      if (args.length > params.length || args.length < params.filter(p => p.default === undefined).length) rank -= 50;
      const bindings = {}; (symbol.typeParams || []).forEach((name, i) => { if (explicit[i]) bindings[name] = explicit[i]; });
      const deduce = (pattern, actual) => {
        if (symbol.typeParams?.includes(pattern.name)) {
          if (!bindings[pattern.name]) bindings[pattern.name] = { ...actual, arrays: actual.arrays?.slice(0, Math.max(0, (actual.arrays?.length || 0) - (pattern.arrays?.length || 0))) || [] };
        } else for (let i = 0; i < (pattern.args?.length || 0); i++) if (actual.args?.[i]) deduce(pattern.args[i], actual.args[i]);
      };
      args.forEach((actual, i) => { if (params[i]) deduce(params[i].type, actual); });
      args.forEach((actual, i) => { if (!params[i]) return; const expected = substitute(params[i].type, bindings); rank += expected.name === actual.name ? 8 : primitives.has(expected.name) && primitives.has(actual.name) && !['string', 'bool'].includes(expected.name) ? 1 : -8; if ((expected.arrays?.length || 0) === (actual.arrays?.length || 0)) rank++; });
      if (!symbol.typeParams?.length) rank++;
      if (rank > score) { best = { symbol, bindings, type: symbol.type?.name === 'this' ? receiver : substitute(symbol.type, bindings) }; score = rank; }
    }
    return best;
  }
  infer(file, start, end, offset, depth = 0) {
    if (depth > 16 || start >= end) return named('unknown');
    if (file.tokens[start]?.text === 'unsafe') return this.infer(file, start + 1, end, offset, depth + 1);
    if (file.tokens[start]?.text === 'await') {
      const task = this.infer(file, start + 1, end, offset, depth + 1);
      return task.name === 'Task' ? task.args[0] || named('unknown') : named('unknown');
    }
    const last = file.tokens[end - 1];
    const location = [')', ']'].includes(last?.text) ? file.tokens[file.pairs.get(end - 1)]?.start : last?.start;
    const authoritative = this.semantic?.occurrence(file, location);
    if (authoritative?.type && !['unknown', 'var', 'function', 'module'].includes(authoritative.type.name)) return authoritative.type;
    const tokens = file.tokens; let i = start, type = named('unknown'), candidates = [], receiver, importedModule;
    for (let at = start; at < end; at++) {
      if (['(', '[', '{'].includes(tokens[at].text) && file.pairs.has(at)) { at = file.pairs.get(at); continue; }
      if (tokens[at].text === '?') {
        let nested = 0;
        for (let colon = at + 1; colon < end; colon++) {
          if (['(', '[', '{'].includes(tokens[colon].text) && file.pairs.has(colon)) { colon = file.pairs.get(colon); continue; }
          if (tokens[colon].text === '?') nested++;
          if (tokens[colon].text !== ':') continue;
          if (nested) { nested--; continue; }
          const left = this.infer(file, at + 1, colon, offset, depth + 1), right = this.infer(file, colon + 1, end, offset, depth + 1);
          if (left.name === 'null') return { ...right, nullable: true };
          if (right.name === 'null') return { ...left, nullable: true };
          return left.name === 'unknown' ? right : left;
        }
      }
      if (tokens[at].text === 'as') {
        const cast = parseType(tokens, at + 1, end);
        if (cast?.next === end) return cast.type;
      }
    }
    if (tokens[i]?.text === 'new') { const parsed = parseType(tokens, i + 1, end); return parsed?.type || type; }
    let moduleEnd = i + (tokens[i]?.text === '.' ? 2 : 1);
    while (moduleEnd < end && tokens[moduleEnd]?.text === '.' && tokens[moduleEnd + 1]?.kind === 'id') moduleEnd += 2;
    for (let stop = Math.min(moduleEnd, end); stop > i; stop -= 2) {
      const imported = this.moduleReceiver(file, i, stop, offset);
      if (imported?.file) { importedModule = imported; i = stop; break; }
    }
    if (importedModule) { /* Member lookup starts at the first dot after the module path. */ }
    else if (tokens[i]?.text === '(' && file.pairs.get(i) < end) { const close = file.pairs.get(i); type = this.infer(file, i + 1, close, offset, depth + 1); i = close + 1; }
    else if (tokens[i]?.kind === 'string') { type = named('string'); i++; }
    else if (tokens[i]?.kind === 'char') { type = named('char'); i++; }
    else if (tokens[i]?.kind === 'number') { type = named(/[.eEf]/.test(tokens[i].text) && !/^0x/i.test(tokens[i].text) ? /f$/i.test(tokens[i].text) ? 'float' : 'double' : 'int'); i++; }
    else if (['true', 'false'].includes(tokens[i]?.text)) { type = named('bool'); i++; }
    else if (tokens[i]?.text === 'null') { type = named('null'); i++; }
    else if (tokens[i]?.text === 'this') { type = this.owner(file, offset)?.type || type; i++; }
    else if (tokens[i]?.kind === 'id') {
      const name = tokens[i].text;
      candidates = this.visible(file, offset).filter(s => s.name === name);
      const symbol = candidates[0];
      if (symbol) type = symbol.kind === 'typeAlias' ? named(symbol.name) :
                         record(symbol) ? symbol.type : this.symbolType(this.files.get(symbol.uri) || file, symbol, offset, depth + 1);
      i++;
    } else if (['&', '*', '-', '+', '!'].includes(tokens[i]?.text)) return this.infer(file, i + 1, end, offset, depth + 1);
    let explicit = [];
    while (i < end) {
      if (tokens[i].text === '<') {
        const generic = parseType(tokens, i - 1, end);
        if (generic && generic.next <= end) { explicit = generic.type.args; type = { ...type, args: explicit }; i = generic.next; continue; }
      }
      if (tokens[i].text === '(') {
        const close = file.pairs.get(i); if (close === undefined || close >= end) break;
        const args = split(tokens, i + 1, close).map(([a, b]) => this.infer(file, a, b, offset, depth + 1));
        if (candidates.some(symbol => record(symbol) || symbol.kind === 'typeAlias')) { type = { ...type, args: explicit.length ? explicit : type.args }; }
        else {
          const methods = candidates.filter(callable);
          const overloads = methods.length ? methods : this.members(file, type, offset).filter(s => s.name === 'operator()');
          const chosen = this.choose(overloads, args, file, offset, methods.length ? receiver || type : type, explicit);
          type = chosen?.type || type;
          if (chosen && type.name === 'var')
            type = substitute(this.symbolType(this.files.get(chosen.symbol.uri) || file, chosen.symbol, offset, depth + 1), chosen.bindings);
        }
        candidates = []; receiver = null; explicit = [];
        i = close + 1; continue;
      }
      if (tokens[i].text === '[') {
        const close = file.pairs.get(i); if (close === undefined) break;
        if (tokens.slice(i + 1, close).some(t => t.text === '..' || t.text === '..=')) type = { ...type, arrays: [...(type.arrays?.slice(0, -1) || []), '..'] };
        else if (type.arrays?.length) type = { ...type, arrays: type.arrays.slice(0, -1) };
        else if (type.name === 'string') type = named('char');
        else if (type.name === 'Array') type = type.args?.[0] || named('unknown');
        else {
          const indices = split(tokens, i + 1, close).map(([a, b]) => this.infer(file, a, b, offset, depth + 1));
          const overloads = this.members(file, type, offset).filter(s => s.name === 'operator[]');
          type = this.choose(overloads, indices, file, offset, type)?.type || named('unknown');
        }
        i = close + 1; continue;
      }
      if (tokens[i].text === '.' || tokens[i].text === '?.' || tokens[i].text === '::') {
        receiver = type; const name = tokens[i + 1]?.text;
        candidates = importedModule ? importedModule.file.roots.filter(s => s.exported && s.name === name &&
          (!importedModule.names.length || importedModule.names.includes(s.name))) :
          this.members(file, type, offset).filter(s => s.name === name);
        const symbol = candidates[0];
        type = symbol?.type || named('unknown');
        if (importedModule && (record(symbol) || symbol?.kind === 'typeAlias'))
          type = { ...type, name: importedModule.qualifier + '.' + name };
        importedModule = null; explicit = []; i += 2; continue;
      }
      if (tokens[i].text === 'as') return parseType(tokens, i + 1, end)?.type || type;
      if (tokens[i].text === '??') { type = { ...type, nullable: false }; break; }
      break;
    }
    return type;
  }
}

function builtins(type) {
  const method = (name, result, params = [], docs = '') => ({ name, kind: 'method', type: result, params: params.map(([name, type]) => ({ name, type })), modifiers: ['constMethod'], access: 'public', docs, builtin: true });
  const size = named('usize'), output = [];
  if (type.name === 'InstanceHandle' && !type.arrays?.length) {
    output.push(method('alive', named('bool'), [], 'Whether this instance still exists.'));
    output.push(method('with', named('bool'), [['callback', named('function')]], 'Borrow a live instance on its owning thread in an unsafe scope.'));
  }
  if (type.name === 'string' || type.arrays?.length) output.push(method('length', size, [], type.name === 'string' ? 'Number of bytes, not Unicode code points.' : 'Number of elements.'), method('size', size));
  if (type.name === 'string') output.push(method('data', { ...named('byte'), pointer: true, constant: type.constant }, [], 'Borrowed byte pointer. Use only in unsafe code.'));
  if (type.arrays?.at(-1) === '') {
    const element = { ...type, arrays: type.arrays.slice(0, -1), reference: false };
    output.push(method('capacity', size));
    if (!type.constant) {
      for (const name of ['push', 'pushBack']) output.push(method(name, named('void'), [['value', element]]));
      output.push(method('pop', named('void')), method('takeLast', element), method('resize', named('void'), [['count', size]]), method('reserve', named('void'), [['count', size]]), method('clear', named('void')), method('insert', named('void'), [['index', size], ['value', element]]), method('removeAt', named('void'), [['index', size]]));
    }
  }
  return output;
}
module.exports = { Workspace, named, callable, record, signature, builtins, toPath, inside };
