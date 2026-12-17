'use strict';
const primitives = new Set('void bool char byte short int long float double string type i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 usize isize var'.split(' '));
const keywords = new Set(('import from export as extern struct class enum interface exception this super static operator extends implements virtual override final abstract extension public private protected new mut const unsafe inline sizeof alignas packed offsetof if else while for in break continue return switch case default try catch throw throws async await comptime true false null defer test delegate escapes invalidates annotation').split(' '));
const contextualKeywords = ['get', 'set'];
const controls = new Set('if else while for return break continue switch case default try catch throw in import from extends implements'.split(' '));
const modifiers = new Set('export public private protected static virtual override final abstract inline const mut unsafe comptime async packed new'.split(' '));

function lex(text) {
  const tokens = [], comments = [], errors = [];
  let i = 0;
  while (i < text.length) {
    const start = i, ch = text[i];
    if (/\s|\uFEFF/.test(ch)) { i++; continue; }
    if (ch === '#') { while (i < text.length && text[i] !== '\n') i++; comments.push({ start, end: i, text: text.slice(start + 1, i).trim() }); continue; }
    if (ch === '"' || ch === "'" || (ch === '$' && text[i + 1] === '"')) {
      const quote = ch === '$' ? text[++i] : ch; i++;
      let closed = false;
      while (i < text.length && text[i] !== '\n' && text[i] !== '\r') {
        if (text[i] === '\\') { i += Math.min(2, text.length - i); continue; }
        if (text[i++] === quote) { closed = true; break; }
      }
      tokens.push({ kind: quote === "'" ? 'char' : 'string', text: text.slice(start, i), start, end: i });
      if (!closed) errors.push({ start, end: i, message: 'Unterminated literal' });
      continue;
    }
    if (/[A-Za-z_]/.test(ch)) { while (/[A-Za-z0-9_]/.test(text[i] || '\0')) i++; tokens.push({ kind: 'id', text: text.slice(start, i), start, end: i }); continue; }
    if (/\d/.test(ch)) {
      const match = /^(?:0[xX][\da-fA-F_]+|0[bB][01_]+|\d[\d_]*(?:\.(?!\.)[\d_]*)?(?:[eE][+-]?[\d_]+)?[fF]?)/.exec(text.slice(i));
      i += match ? match[0].length : 1; tokens.push({ kind: 'number', text: text.slice(start, i), start, end: i }); continue;
    }
    // Angle brackets stay separate, so nested generic closings need no destructive backtracking.
    const op = /^(?:\.\.=|\?\.|::|\?\?|->|==|!=|<=|>=|&&|\|\||\+=|-=|\*=|\/=|\+\+|--|\.\.)/.exec(text.slice(i));
    i += op ? op[0].length : 1; tokens.push({ kind: 'punct', text: text.slice(start, i), start, end: i });
  }
  return { tokens, comments, errors };
}
function typeText(type) {
  if (!type) return 'unknown';
  return `${type.constant ? 'const ' : ''}${type.name}${type.args?.length ? '<' + type.args.map(typeText).join(', ') + '>' : ''}${type.pointer ? '*' : ''}${type.nullable ? '?' : ''}${(type.arrays || []).map(x => '[' + x + ']').join('')}${type.reference ? '&' : ''}`;
}
function parseType(tokens, start, end = tokens.length) {
  let i = start, constant = false, reference = false;
  if (tokens[i]?.text === 'new') i++;
  if (tokens[i]?.text === 'unsafe') i++;
  if (tokens[i]?.text === 'const') { constant = true; i++; }
  if (tokens[i]?.text === '&') { reference = true; i++; }
  let type;
  if (tokens[i]?.text === '(') {
    i++; const args=[];
    while (i < end && tokens[i]?.text !== ')') {
      const arg=parseType(tokens,i,end); if(!arg) return null;
      args.push(arg.type); i=arg.next;
      if(tokens[i]?.text!==',') break;
      i++;
    }
    if(tokens[i]?.text!==')') return null;
    i++; type={name:'tuple',args,arrays:[],constant,reference};
  } else if (tokens[i]?.text === '[') {
    const key=parseType(tokens,i+1,end); if(!key || tokens[key.next]?.text!==':') return null;
    const value=parseType(tokens,key.next+1,end); if(!value || tokens[value.next]?.text!==']') return null;
    i=value.next+1; type={name:'map',args:[key.type,value.type],arrays:[],constant,reference};
  } else {
    const relative = tokens[i]?.text === '.';
    if (relative) i++;
    let name = tokens[i]?.text;
    if (i >= end || tokens[i]?.kind !== 'id' || controls.has(name) || (keywords.has(name) && !['this', 'super'].includes(name))) return null;
    i++;
    if (relative) name = '.' + name;
    while (i + 1 < end && tokens[i]?.text === '.' && tokens[i + 1]?.kind === 'id') {
      name += '.' + tokens[i + 1].text;
      i += 2;
    }
    type = { name, args: [], arrays: [], constant, reference };
    if (tokens[i]?.text === '<') {
      i++;
      while (i < end) {
        const arg = parseType(tokens, i, end); if (!arg) return null;
        type.args.push(arg.type); i = arg.next;
        if (tokens[i]?.text !== ',') break;
        i++;
      }
      if (tokens[i]?.text !== '>') return null;
      i++;
    }
  }
  if (tokens[i]?.text === '*') { type.pointer = true; i++; }
  if (tokens[i]?.text === '?') { type.nullable = true; i++; }
  while (tokens[i]?.text === '[') {
    i++;
    let dimension = '';
    while (i < end && tokens[i].text !== ']') dimension += tokens[i++].text;
    if (tokens[i]?.text !== ']') return null;
    type.arrays.push(dimension); i++;
  }
  if (tokens[i]?.text === '&' && !type.reference) { type.reference = true; i++; }
  return { type, next: i };
}
function substitute(type, bindings = {}) {
  if (!type) return type;
  const bound = bindings[type.name];
  if (bound) return { ...bound, arrays: [...(bound.arrays || []), ...(type.arrays || [])], reference: type.reference || bound.reference, constant: type.constant || bound.constant, nullable: type.nullable || bound.nullable };
  return { ...type, args: (type.args || []).map(x => substitute(x, bindings)) };
}
function split(tokens, start, end, separator = ',') {
  const parts = []; let first = start, depth = 0;
  for (let i = start; i < end; i++) {
    const s = tokens[i].text;
    if (['(', '[', '{', '<'].includes(s)) depth++;
    if ([')', ']', '}', '>'].includes(s)) depth--;
    if (s === separator && depth === 0) { parts.push([first, i]); first = i + 1; }
  }
  if (first < end) parts.push([first, end]);
  return parts;
}
function parse(text, uri) {
  const scanned = lex(text), tokens = scanned.tokens, pairs = new Map(), stack = [], symbols = [], imports = [], roots = [];
  for (let i = 0; i < tokens.length; i++) {
    const token = tokens[i];
    if ('([{'.includes(token.text)) stack.push(i);
    else if (')]}'.includes(token.text)) {
      if (token.text === '}' && stack.some(open => tokens[open].text === '{')) {
        while (tokens[stack.at(-1)].text !== '{') {
          const missing = tokens[stack.pop()];
          scanned.errors.push({ start: missing.start, end: missing.end, message: `Missing closing delimiter for '${missing.text}'` });
        }
      }
      const open = stack.at(-1);
      if (open !== undefined && '([{'.indexOf(tokens[open].text) === ')]}'.indexOf(token.text)) { stack.pop(); pairs.set(open, i); pairs.set(i, open); }
      else scanned.errors.push({ start: token.start, end: token.end, message: `Unexpected '${token.text}'` });
    }
  }
  for (const index of stack) scanned.errors.push({ start: tokens[index].start, end: tokens[index].end, message: `Missing closing delimiter for '${tokens[index].text}'` });
  const slice = (a, b) => a < b ? text.slice(tokens[a].start, tokens[b - 1].end) : '';
  const docsAt = offset => {
    const lines = text.slice(0, offset).split(/\r?\n/); lines.pop(); const result = [];
    for (let i = lines.length - 1; i >= 0 && /^\s*#/.test(lines[i]); i--) result.unshift(lines[i].replace(/^\s*#\s?/, ''));
    return result.join('\n');
  };
  function add(nameToken, kind, data, parent, scopeStart, scopeEnd, declarationStart) {
    const symbol = { name: nameToken.text, kind, uri, nameStart: nameToken.start, nameEnd: nameToken.end, start: declarationStart ?? nameToken.start, end: nameToken.end, scopeStart, scopeEnd, parent, members: [], docs: docsAt(declarationStart ?? nameToken.start), ...data };
    symbols.push(symbol);
    if (parent) parent.members.push(symbol); else roots.push(symbol);
    return symbol;
  }
  function typeParams(i) {
    const result = [], names = [];
    if (tokens[i]?.text !== '<') return { values: result, names, next: i };
    for (i++; i < tokens.length && !['>', '>='].includes(tokens[i].text); i++) if (tokens[i].kind === 'id') { result.push(tokens[i].text); names.push(tokens[i]); }
    const adjacentEquals = tokens[i]?.text === '>=';
    return { values: result, names, adjacentEquals, next: tokens[i]?.text === '>' || adjacentEquals ? i + 1 : i };
  }
  function parameters(open, close) {
    const result = [];
    for (const [a, b] of split(tokens, open + 1, close)) {
      const first = tokens[a]?.text === 'escapes' ? a + 1 : a;
      const type = parseType(tokens, first, b); if (!type || tokens[type.next]?.kind !== 'id') return null;
      const token = tokens[type.next];
      result.push({ name: token.text, type: type.type, nameStart: token.start, nameEnd: token.end, default: tokens[type.next + 1]?.text === '=' ? slice(type.next + 2, b) : undefined, mode: tokens[first]?.text === 'new' ? 'new' : '', escapes: first !== a });
    }
    return result;
  }
  function scope(begin, end, parent, scopeStart, scopeEnd, access = 'public', abi = '') {
    const lambdaAt = index => {
      const closeParams = tokens[index]?.text === '(' ? pairs.get(index) : undefined;
      if (closeParams === undefined || tokens[closeParams + 1]?.text !== '->' ||
          tokens[closeParams + 2]?.text !== '{') return index;
      const body = closeParams + 2, close = pairs.get(body) ?? end;
      const lambda = { kind: 'lambda', parent, members: [] };
      const start = tokens[body].end, finish = tokens[close]?.start ?? scopeEnd;
      for (const parameter of parameters(index, closeParams) || []) {
        const { name, nameStart, nameEnd, type, mode } = parameter;
        add({ text: name, start: nameStart, end: nameEnd }, 'parameter', { type, mode }, lambda, start, finish);
      }
      scope(body + 1, close, lambda, start, finish);
      return close;
    };
    for (let i = begin; i < end;) {
      const lambdaEnd = lambdaAt(i);
      if (lambdaEnd !== i) { i = lambdaEnd + 1; continue; }
      const initial = i;
      const annotations = [];
      while (tokens[i]?.text === '@' && tokens[i + 1]?.kind === 'id') {
        i++;
        let name = tokens[i++];
        if (tokens[i]?.text === '.' && tokens[i + 1]?.kind === 'id') { i++; name = tokens[i++]; }
        annotations.push(name.text);
        if (tokens[i]?.text === '(') i = (pairs.get(i) ?? end) + 1;
      }
      if (['public', 'private', 'protected'].includes(tokens[i]?.text) && tokens[i + 1]?.text === ':' && tokens[i + 2]?.text === '{') {
        const close = pairs.get(i + 2) ?? end; scope(i + 3, close, parent, scopeStart, scopeEnd, tokens[i].text); i = close + 1; continue;
      }
      const mods = [];
      while (modifiers.has(tokens[i]?.text)) mods.push(tokens[i++].text);
      const declStart = tokens[initial]?.start ?? 0;
      const exported = mods.includes('export');
      const visibility = mods.find(x => ['private', 'protected', 'public'].includes(x)) || access;
      if (tokens[i]?.text === 'test' && tokens[i + 1]?.kind === 'string' && tokens[i + 2]?.text === '{') {
        const open = i + 2, close = pairs.get(open) ?? end;
        const name = { ...tokens[i + 1], text: 'test ' + tokens[i + 1].text };
        const symbol = add(name, 'function', { type: { name: 'void', args: [], arrays: [] }, params: [], typeParams: [], modifiers: ['test'], bodyStart: tokens[open].end, end: tokens[close]?.end ?? text.length }, parent, scopeStart, scopeEnd, declStart);
        scope(open + 1, close, symbol, tokens[open].end, tokens[close]?.start ?? text.length);
        i = close + 1; continue;
      }
      if (tokens[i]?.text === 'delegate') {
        while (i < end && tokens[i].text !== ';') i++;
        i++; continue;
      }
      const aliasParams = tokens[i]?.text === 'type' && tokens[i + 1]?.kind === 'id' ? typeParams(i + 2) : null;
      if (aliasParams && (aliasParams.adjacentEquals || tokens[aliasParams.next]?.text === '=')) {
        const first = aliasParams.next + (aliasParams.adjacentEquals ? 0 : 1);
        const name = tokens[i + 1], target = parseType(tokens, first, end);
        let finish = first;
        while (finish < end && tokens[finish].text !== ';') finish++;
        if (target) add(name, 'typeAlias', { type: target.type, typeParams: aliasParams.values, modifiers: mods, exported, access: visibility, end: tokens[finish]?.end ?? text.length }, parent, scopeStart, scopeEnd, declStart);
        i=finish+1; continue;
      }
      if (tokens[i]?.text === 'import') {
        const first = ++i; while (i < end && tokens[i].text !== ';') i++;
        const from = tokens.findIndex((t, n) => n >= first && n < i && t.text === 'from');
        const moduleStart = from >= 0 ? from + 1 : first;
        let j = moduleStart, module = '';
        while (j < i && (tokens[j].kind === 'id' || tokens[j].text === '.')) { if (tokens[j].text === 'as') break; module += tokens[j++].text; }
        const alias = tokens[j]?.text === 'as' ? tokens[j + 1]?.text : undefined;
        const names = from >= 0 && tokens[first]?.text === '{' ? tokens.slice(first + 1, from).filter(t => t.kind === 'id').map(t => t.text) : [];
        imports.push({ module, alias, qualified: from < 0, names, wildcard: tokens[first]?.text === '*', start: declStart, end: tokens[i]?.end ?? text.length, nameStart: tokens[moduleStart]?.start ?? declStart, nameEnd: tokens[j - 1]?.end ?? declStart });
        i++; continue;
      }
      if (['class', 'struct', 'interface', 'enum', 'exception', 'annotation'].includes(tokens[i]?.text) && tokens[i + 1]?.kind === 'id') {
        const keyword = tokens[i++].text, name = tokens[i++]; const generic = typeParams(i); i = generic.next;
        const kind = keyword === 'exception' ? 'struct' : keyword;
        let base = '', interfaces = [];
        while (i < end && tokens[i].text !== '{' && tokens[i].text !== ';') {
          if (tokens[i].text === 'extends') base = tokens[++i]?.text || '';
          else if (tokens[i].text === 'implements') { i++; while (i < end && tokens[i].text !== '{') { if (tokens[i].kind === 'id') interfaces.push(tokens[i].text); i++; } break; }
          i++;
        }
        const open = i, close = pairs.get(open) ?? end;
        const symbol = add(name, kind, { type: { name: name.text, args: generic.values.map(name => ({ name, arrays: [], args: [] })), arrays: [] }, typeParams: generic.values, modifiers: mods, annotations, exported, access: visibility, base, interfaces, bodyStart: tokens[open]?.end, end: tokens[close]?.end ?? text.length }, parent, scopeStart, scopeEnd, declStart);
        if (tokens[open]?.text === '{') {
          for (const token of generic.names) add(token, 'typeParameter', { type: { name: token.text, args: [], arrays: [] } }, symbol, tokens[open].end, tokens[close]?.start ?? text.length);
          if (kind === 'enum') {
            for (const [a, b] of split(tokens, open + 1, close)) if (tokens[a]?.kind === 'id') add(tokens[a], 'enumMember', { type: symbol.type, exported: true, access: 'public', end: tokens[b - 1]?.end }, symbol, tokens[open].end, tokens[close]?.start ?? text.length, tokens[a].start);
          } else scope(open + 1, close, symbol, tokens[open].end, tokens[close]?.start ?? text.length, 'public', abi);
        }
        i = close + 1; continue;
      }
      if (tokens[i]?.text === 'extension') {
        const generic = typeParams(i + 1), target = parseType(tokens, generic.next, end);
        if (target && tokens[target.next]?.text === '{') {
          const open = target.next, close = pairs.get(open) ?? end;
          const holder = { kind: 'extension', name: target.type.name, type: target.type, typeParams: generic.values, members: [], exported };
          scope(open + 1, close, holder, tokens[open].end, tokens[close]?.start ?? text.length);
          for (const member of holder.members) { member.extensionType = target.type; member.exported ||= exported; }
          i = close + 1; continue;
        }
      }
      if (tokens[i]?.text === 'extern') {
        const externAbi = tokens[i + 1]?.text;
        while (i < end && tokens[i].text !== '{') i++;
        const close = pairs.get(i) ?? end; scope(i + 1, close, parent, scopeStart, scopeEnd, access, externAbi); i = close + 1; continue;
      }
      let parsed = parseType(tokens, i, end), next = parsed?.next, type = parsed?.type;
      let name = tokens[next], kind = parent && ['class', 'struct', 'interface', 'extension'].includes(parent.kind) ? 'field' : parent ? 'variable' : 'global';
      if (parent && tokens[i]?.text === parent.name && tokens[i + 1]?.text === '(') { name = tokens[i]; next = i; type = parent.type; kind = 'constructor'; }
      if (parsed && tokens[next]?.text === 'operator') {
        next++;
        const first = next;
        const pair = (tokens[next]?.text === '[' && tokens[next + 1]?.text === ']') ||
                     (tokens[next]?.text === '(' && tokens[next + 1]?.text === ')');
        next += pair ? 2 : 1;
        if (!pair)
          while (/^[+\-*/%^&|!=<>~]+$/.test(tokens[next]?.text || '') && tokens[next - 1].end === tokens[next].start)
            next++;
        const op = tokens.slice(first, next).map(token => token.text).join('');
        name = op ? { ...tokens[first], end: tokens[next - 1].end, text: pair ? 'operator' + op : 'operator ' + op } : null;
      } else if (name?.kind === 'id') next++;
      else parsed = null;
      if ((parsed || kind === 'constructor') && name) {
        const generic = typeParams(next); next = generic.next;
        if (tokens[next]?.text === '(') {
          const close = pairs.get(next);
          const params = close === undefined ? null : parameters(next, close);
          let after = close === undefined ? next + 1 : close + 1;
          let throwsClause, invalidationStart, nativeSymbol, errorTypes = [];
          if (tokens[after]?.text === 'const') { mods.push('constMethod'); after++; }
          if (tokens[after]?.text === 'throws') {
            after++;
            if (tokens[after]?.text === '(') {
              const listEnd = pairs.get(after);
              if (listEnd !== undefined) {
                throwsClause = { listEnd: tokens[listEnd].start };
                errorTypes = split(tokens, after + 1, listEnd).map(([a, b]) => parseType(tokens, a, b)?.type).filter(Boolean);
                after = listEnd + 1;
              }
            } else {
              const errorType = parseType(tokens, after, end);
              if (errorType) {
                throwsClause = { start: tokens[after].start, end: tokens[errorType.next - 1].end };
                errorTypes = [errorType.type];
                after = errorType.next;
              }
            }
          }
          if (tokens[after]?.text === 'as' && tokens[after + 1]?.kind === 'id') {
            if (abi === '"runtime.memory"' || (abi === '"runtime.coroutines"' && parent?.name === 'Task')) {
              nativeSymbol = name.text;
              name = tokens[after + 1];
            } else nativeSymbol = tokens[after + 1].text;
            after += 2;
          }
          if (tokens[after]?.text === 'invalidates' && tokens[after + 1]?.text === '(') {
            const effectsEnd = pairs.get(after + 1);
            if (effectsEnd !== undefined) {
              invalidationStart = tokens[after - 1].end;
              after = effectsEnd + 1;
            }
          }
          if (kind !== 'variable' && params && ['{', ';'].includes(tokens[after]?.text)) {
            if (mods.includes('async') && type.name !== 'Task')
              type = { name: 'Task', args: [type], arrays: [] };
            const hasBody = tokens[after].text === '{', bodyClose = hasBody ? pairs.get(after) ?? end : after;
            const symbol = add(name, kind === 'constructor' ? kind : parent && parent.kind !== 'function' && parent.kind !== 'method' ? 'method' : 'function', { type, params, typeParams: generic.values, modifiers: mods, annotations, access: visibility, exported, throwsClause, invalidationStart, errorTypes, nativeSymbol, abi, signatureEnd: tokens[after - 1].end, bodyStart: hasBody ? tokens[after].end : undefined, end: tokens[bodyClose]?.end ?? text.length }, parent, scopeStart, scopeEnd, declStart);
            if (hasBody) {
              for (const token of generic.names) add(token, 'typeParameter', { type: { name: token.text, args: [], arrays: [] } }, symbol, symbol.start, tokens[bodyClose]?.start ?? text.length);
              for (const parameter of params) add({ text: parameter.name, start: parameter.nameStart, end: parameter.nameEnd }, 'parameter', { type: parameter.type, mode: parameter.mode, access: 'public' }, symbol, tokens[after].end, tokens[bodyClose]?.start ?? text.length);
              scope(after + 1, bodyClose, symbol, tokens[after].end, tokens[bodyClose]?.start ?? text.length);
            }
            i = bodyClose + 1; continue;
          }
          // An unfinished function declaration is still useful while typing.
          if (close === undefined && (parent?.kind === 'class' || !parent)) {
            add(name, parent ? 'method' : 'function', { type, params: [], typeParams: generic.values, modifiers: mods, access: visibility, exported, incomplete: true }, parent, scopeStart, scopeEnd, declStart);
          }
        }
        if (tokens[next]?.text === '{' && kind === 'field') {
          const close = pairs.get(next) ?? end; add(name, 'property', { type, modifiers: mods, access: visibility, exported, end: tokens[close]?.end ?? text.length }, parent, scopeStart, scopeEnd, declStart); i = close + 1; continue;
        }
        if (['=', ';', '(', ','].includes(tokens[next]?.text)) {
          let stop = next;
          while (stop < end && ![';', '}'].includes(tokens[stop].text)) {
            if (['(', '[', '{'].includes(tokens[stop].text) && pairs.has(stop)) stop = pairs.get(stop);
            stop++;
          }
          if (tokens[next]?.text === '=')
            for (let part = next + 1; part < stop; part++) part = lambdaAt(part);
          add(name, kind, { type: { ...type, constant: type.constant || mods.includes('const') }, modifiers: mods, access: visibility, exported, initializer: tokens[next]?.text === '=' ? { start: next + 1, end: stop } : tokens[next]?.text === '(' ? { constructedType: type, constructorOpen: next } : undefined, end: tokens[stop]?.end ?? name.end }, parent, scopeStart, scopeEnd, declStart);
          i = stop + (tokens[stop]?.text === ';' ? 1 : 0); continue;
        }
      }
      i = initial;
      if (tokens[i]?.text === 'return' && parent?.type?.name === 'var' &&
          ['function', 'method'].includes(parent.kind)) {
        let stop = i + 1;
        while (stop < end && ![';', '}'].includes(tokens[stop].text)) {
          if (['(', '[', '{'].includes(tokens[stop].text) && pairs.has(stop)) stop = pairs.get(stop);
          stop++;
        }
        (parent.returns ||= []).push({ start: i + 1, end: stop });
        i = stop + (tokens[stop]?.text === ';' ? 1 : 0);
        continue;
      }
      if (tokens[i]?.text === 'catch' && tokens[i + 1]?.text === '(') {
        const closeHeader = pairs.get(i + 1);
        if (closeHeader !== undefined && tokens[closeHeader + 1]?.text === '{') {
          const body = closeHeader + 1;
          const binding = parseType(tokens, i + 2, closeHeader);
          const name = binding && tokens[binding.next];
          const close = pairs.get(body) ?? end;
          const start = tokens[body].end, finish = tokens[close]?.start ?? text.length;
          if (name?.kind === 'id' && binding.next + 1 === closeHeader)
            add(name, 'variable', { type: binding.type, modifiers: [] }, parent, start, finish);
          scope(body + 1, close, parent, start, finish, access);
          i = close + 1;
          continue;
        }
      }
      if (tokens[i]?.text === 'for') {
        const closeHeader = tokens[i + 1]?.text === '(' ? pairs.get(i + 1) : undefined;
        if (closeHeader !== undefined && tokens[closeHeader + 1]?.text === '{') {
          const header = split(tokens, i + 2, closeHeader, ';');
          if (header.length > 1 || tokens[closeHeader - 1]?.text === ';') {
            const body = closeHeader + 1, close = pairs.get(body) ?? end;
            const start = tokens[i + 1].end, finish = tokens[close]?.start ?? scopeEnd;
            for (const [first, last] of split(tokens, ...header[0]))
              scope(first, last, parent, start, finish, access);
            scope(body + 1, close, parent, start, finish, access);
            i = close + 1;
            continue;
          }
        }
        let body = i + 1; while (body < end && tokens[body].text !== '{') body++;
        const inIndex = tokens.findIndex((t, n) => n > i && n < body && t.text === 'in');
        if (inIndex > 0 && tokens[body]?.text === '{') {
          const close = pairs.get(body) ?? end;
          const names = tokens.slice(i + 1, inIndex).filter(t => t.kind === 'id' && !['var', 'type'].includes(t.text));
          names.forEach((token, index) => add(token, 'variable', { type: { name: 'var', args: [], arrays: [] }, iteration: { start: inIndex + 1, end: body, index: names.length === 2 && index === 0 }, modifiers: [] }, parent, tokens[body].end, tokens[close]?.start ?? text.length));
        }
      }
      if (tokens[i]?.text === '{') { const close = pairs.get(i) ?? end; scope(i + 1, close, parent, tokens[i].end, tokens[close]?.start ?? text.length, access); i = close + 1; }
      else i++;
    }
  }
  scope(0, tokens.length, null, 0, text.length);
  return { text, uri, tokens, comments: scanned.comments, errors: scanned.errors, symbols, roots, imports, pairs };
}
module.exports = { lex, parse, parseType, typeText, substitute, split, primitives, keywords, contextualKeywords };
