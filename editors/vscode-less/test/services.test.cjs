'use strict';
const { test, before } = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const fs = require('node:fs');
const { Workspace } = require('../src/model.cjs');
const { Services, position } = require('../src/services.cjs');
const { errorActions } = require('../src/error-actions.cjs');
const { parse, primitives, keywords, contextualKeywords } = require('../src/syntax.cjs');
let workspace;
before(async () => { workspace = new Workspace([], [path.resolve(__dirname, '../../../library')]); await workspace.refresh(); });
let sequence = 0;
function fixture(source) {
  const offset = source.indexOf('|'); assert.ok(offset >= 0);
  const uri = `file:///less-test-${++sequence}.les`;
  const file = workspace.set(uri, source.slice(0, offset) + source.slice(offset + 1));
  return { file, uri, pos: position(file, offset), service: new Services(workspace) };
}
const complete = source => { const f = fixture(source); return f.service.completion(f.uri, f.pos); };
test('every compiler keyword is available in completion and syntax highlighting', () => {
  const lexer = fs.readFileSync(path.resolve(__dirname, '../../../src/lexer.cpp'), 'utf8');
  const reserved = lexer.split('static const std::set<std::string> words = {')[1].split('};')[0];
  const words = [...reserved.matchAll(/"([a-z0-9]+)"/g)].map(match => match[1]);
  assert.deepEqual(new Set(words), new Set([...keywords, ...primitives]));
  const grammar = require('../syntaxes/less.tmLanguage.json');
  const patterns = ['types', 'keywords'].flatMap(name => grammar.repository[name].patterns.map(rule => new RegExp(rule.match)));
  const labels = new Set(complete('|').filter(item => item.kind === 14).map(item => item.label));
  for (const word of [...words, ...contextualKeywords]) {
    assert.ok(labels.has(word), 'completion: ' + word);
    assert.ok(patterns.some(pattern => pattern.test(word)), 'highlight: ' + word);
  }
});
test('static completion filters instance members on types, aliases and inside static methods', () => {
  const declarations = 'class Box<T> { int instanceField; static T shared; static int next() { return 1; } }; type IBox = Box<int>; ';
  for (const receiver of ['Box<int>', 'IBox']) {
    const list = complete(declarations + `int main() { ${receiver}.| }`);
    assert.ok(list.some(item => item.label === 'shared'));
    assert.ok(list.some(item => item.label === 'next'));
    assert.ok(!list.some(item => item.label === 'instanceField'));
  }
  const list = complete('class Box { int item; static int count; static int next() { | } };');
  assert.ok(list.some(item => item.label === 'count'));
  assert.ok(!list.some(item => item.label === 'item'));
});
test('generic aliases substitute concrete arguments before member completion', () => {
  const list = complete('struct Pair<A,B> { A first; B second; }; struct Point { int x; }; type Reversed<A,B>=Pair<B,A>; int main() { Reversed<int,Point> p; p.first.| }');
  assert.ok(list.some(item => item.label === 'x'));
});
test('indexes actual standard-library generics, overloads and extensions', () => {
  const array = [...workspace.files.values()].find(f => workspace.moduleName(f) === 'std.array');
  assert.deepEqual(array.roots[0].typeParams, ['T']);
  assert.equal(array.roots[0].members.filter(s => s.name === 'at').length, 2);
  const text = [...workspace.files.values()].find(f => workspace.moduleName(f) === 'std.text');
  assert.ok(text.symbols.some(s => s.name === 'split' && s.extensionType?.name === 'string' && s.exported));
});
test('indexes .lss modules and recognizes callable and multidimensional operators', () => {
  assert.ok(complete('import std.save as save; int main() { save.writeS| }').some(item => item.label === 'writeSave'));
  const declarations = 'struct P { int x; }; struct F { P operator()(int n) const { return P(n); } P operator[](int x, int y) const { return P(x+y); } }; ';
  for (const expression of ['f(7)', 'f[3, 4]']) {
    const list = complete(declarations + `int main() { F f; ${expression}.| }`);
    assert.ok(list.some(item => item.label === 'x'));
  }
});
test('generic extension receivers substitute nested types and filter specializations', () => {
  const source = 'class Box<T> {}; class Inner<T> {}; extension<T> const Box<Inner<T>> { T echo(T value) { return value; } }; extension Box<string> { string onlyText() { return "x"; } }; int main() { Box<Inner<int>> box; box.| }';
  const list = complete(source);
  assert.ok(list.some(s => s.label === 'echo' && s.detail.includes('int echo(int value)')));
  assert.ok(!list.some(s => s.label === 'onlyText'));
});
test('generic extension method parameters remain independent of the receiver parameters', () => {
  const list = complete('class Box<T> {}; extension<T> Box<T> { U echo<U>(T first,U second) { return second; } }; int main() { Box<int> box; box.| }');
  assert.ok(list.some(s => s.label === 'echo' && s.detail.includes('int first') && s.detail.includes('U second')));
});
test('member completion and generic substitution', () => {
  const items = complete('import std.array as array; int main(){ Array<int> numbers; numbers.| }');
  assert.ok(items.some(s => s.label === 'push' && s.detail.includes('int value')));
  assert.ok(items.some(s => s.label === 'pop' && s.detail.startsWith('int ')));
  assert.ok(!items.some(s => s.label === 'storage'));
});
test('infers string locals and offers extension auto imports plus Array dependency', () => {
  const items = complete('int main(){ var value="abc"; value.spl| }');
  const split = items.find(s => s.label === 'split'); assert.ok(split);
  const edit = split.additionalTextEdits.map(e => e.newText).join('');
  assert.match(edit, /import std.text;/); assert.match(edit, /import std.array;/);
});
test('read-only class parameters hide mutating methods', () => {
  const items = complete('import std.array as array; int read(Array<int> numbers){ numbers.| }');
  assert.ok(items.some(s => s.label === 'size'));
  assert.ok(!items.some(s => s.label === 'push'));
});
test('this chains preserve generic receiver type', () => {
  const items = complete('import std.array as array; int main(){ Array<int> a; a.push(1).| }');
  assert.ok(items.some(s => s.label === 'push' && s.detail.includes('int value')));
});
test('constructor inference and nested generic indexing', () => {
  const items = complete('import std.array as array; import std.unicode; int main(){ var a=new Array<uString>(); a[0].| }');
  assert.ok(items.some(s => s.label === 'codePointCount'));
});
test('return type follows a matching overload', () => {
  const items = complete('int pick(int n){return n;} string pick(string s){return s;} int main(){var x=pick("abc"); x.|}');
  assert.ok(items.some(s => s.label === 'length'));
});
test('module completion includes exports and overloads, not private helpers', () => {
  const items = complete('import std.console; int main(){ std.console.| }');
  assert.equal(items.filter(s => s.label === 'writeLine').length, 2);
  assert.ok(!items.some(s => s.label === 'writeUTF8'));
  assert.ok(complete('import std.console; int main(){ std.| }').some(s => s.label === 'console'));
  assert.deepEqual(complete('import std.console; int main(){ console.| }'), []);
});
test('sibling module qualification uses a leading dot at the point of use', () => {
  const uri = name => pathToFileURL(path.resolve('less-module-probe', name)).href;
  workspace.set(uri('input.les'), 'export struct InputController { bool ready; };');
  const service = new Services(workspace);
  const suggest = source => {
    const cursor = source.indexOf('|');
    const file = workspace.set(uri('main.les'), source.replace('|', ''));
    return service.completion(file.uri, position(file, cursor));
  };
  assert.ok(suggest('import in|').some(item => item.label === 'input'));
  assert.ok(suggest('import input; int main(){ .input.| }').some(item => item.label === 'InputController'));
  assert.ok(suggest('import input; int main(){ .input.InputController input; input.| }').some(item => item.label === 'ready'));
  assert.ok(suggest('import input; int main(){ var input = .input.InputController(); input.| }').some(item => item.label === 'ready'));
});
test('a variable named window remains distinct from std.window', () => {
  const source = 'import std.window; int main(){ Window window(64, 64, "Preview", false); ';
  assert.ok(complete(source + 'window.| }').some(item => item.label === 'poll'));
  assert.ok(complete(source + 'std.window.| }').some(item => item.label === 'KEY_ESCAPE'));
});
test('import module paths', () => {
  const items = complete('import std.un|'); assert.ok(items.some(s => s.label === 'std.unicode'));
});
test('private members inside and outside the owning class', () => {
  assert.ok(!complete('class P { private int secret; public int value; }; int main(){P p; p.|}').some(s => s.label === 'secret'));
  assert.ok(complete('class P { private int secret; public void f(){this.|} };').some(s => s.label === 'secret'));
});
test('loop elements infer the generic element type', () => {
  const items = complete('import std.array as array; class P { int value; }; int main(){Array<P> items; for p in items {p.|}}');
  assert.ok(items.some(s => s.label === 'value'));
});
test('unfinished source still completes and emits delimiter diagnostics', () => {
  const f = fixture('int main(){ string text="abc"; text.|');
  assert.ok(f.file.errors.length); assert.ok(f.service.completion(f.uri, f.pos).some(s => s.label === 'length'));
});
test('comments and strings do not produce symbol completions', () => {
  assert.deepEqual(complete('int main(){ # hello | comment\n}'), []);
  assert.deepEqual(complete('int main(){ string s="hello |world"; }'), []);
});
test('definitions respect local shadowing', () => {
  const f = fixture('int main(){ int n=1; { int n=2; n|; } return n; }');
  const target = f.service.definitions(f.uri, f.pos)[0];
  assert.equal(target.range.start.character, f.file.text.indexOf('n=2'));
});
test('references and rename affect the selected scope only', () => {
  const f = fixture('int main(){ int n=1; { int n=2; n|; } return n; }');
  assert.equal(f.service.references(f.uri, f.pos).length, 2);
  const edit = f.service.rename(f.uri, f.pos, 'inner'); assert.equal(edit.changes[f.uri].length, 2);
  assert.equal(f.service.rename(f.uri, f.pos, 'while'), null);
});
test('rename rejects capture and global symbols', () => {
  const collision = fixture('int main(){ int a=1; int b=2; a|; }'); assert.equal(collision.service.rename(collision.uri, collision.pos, 'b'), null);
  const global = fixture('int functionName|(){return 1;}'); assert.equal(global.service.prepareRename(global.uri, global.pos), null);
});
test('signature help counts nested argument expressions', () => {
  const f = fixture('int sum(int a,int b,int c=0){return 0;} int main(){sum(1, sum(2,3), |);}');
  const help = f.service.signatureHelp(f.uri, f.pos); assert.ok(help); assert.equal(help.activeParameter, 2); assert.match(help.signatures[0].label, /int c = 0/);
});
test('member completion survives nested expressions and incomplete conditions', () => {
  for (const expression of [
    'consume(screen.|)', 'consume((screen.|))', 'consume((screen).|)',
    'consume(Window(64, 64, "Preview").|)', 'if (screen.|) {}', 'if screen.| {}',
    'if ready == screen.| {}', 'if 7 > screen.| {}', 'if ready && (screen.|) {}',
    'while (screen.|', 'consume(values[screen.|])',
  ]) {
    const items = complete('import std.window as window; int main() { Window screen; bool ready=true; int[] values; ' +
      expression + ' }');
    assert.ok(items.some(item => item.label === 'isOpen'), expression);
  }
});
test('arguments and conditions prioritize values of the expected type', () => {
  const declarations = 'void draw(int count, bool visible) {} int main() { int count=7; bool ready=true; ';
  for (const expression of ['draw(1, |)', 'if (|) {}', 'while (|) {}', 'if | {}']) {
    const items = complete(declarations + expression + ' }');
    assert.ok(items.find(item => item.label === 'ready').sortText < items.find(item => item.label === 'count').sortText,
      expression);
    assert.ok(items.some(item => item.label === 'true'));
  }
  const compare = fixture('void draw(bool first, int second) {} int main() { draw(1 < 2, |); }');
  assert.equal(compare.service.signatureHelp(compare.uri, compare.pos).activeParameter, 1);
  const edit = complete('import std.window as window; int main(){ Window screen; if (screen.isO|pen()) {} }')
    .find(item => item.label === 'isOpen');
  assert.equal(edit.textEdit.newText, 'isOpen');
  assert.equal(edit.textEdit.range.end.character - edit.textEdit.range.start.character, 'isOpen'.length);
});
test('completion includes lambda parameters and respects loop initializer scope', () => {
  const lambda = complete('import std.window as window; int main(){ var callback = (Window view) -> { view.| }; }');
  assert.ok(lambda.some(item => item.label === 'isOpen'));
  const loop = 'int main(){ for (int index=0, bool ready=true; index < 10 && ready; index++) ';
  assert.ok(complete(loop + '{ ind| } }').some(item => item.label === 'index'));
  assert.ok(!complete(loop + '{} ind| }').some(item => item.label === 'index'));
});
test('hover, outline, inlay hints and semantic token stream', () => {
  const f = fixture('class P { int x; }; int main(){ var count=7; count|; }');
  assert.match(f.service.hover(f.uri, f.pos).contents.value, /int count/);
  assert.ok(f.service.documentSymbols(f.uri).some(s => s.name === 'P' && s.children[0].name === 'x'));
  assert.ok(f.service.inlayHints(f.uri, { start: { line: 0, character: 0 }, end: { line: 10, character: 0 } }).some(h => h.label === ': int'));
  const data = f.service.semanticTokens(f.uri).data; assert.equal(data.length % 5, 0); assert.ok(data.length > 0);
});
test('UTF-16 ranges and braces inside strings', () => {
  const f = fixture('int main(){ string emoji="🚀{"; int value=7; value|; }');
  assert.equal(f.file.errors.length, 0); assert.equal(f.service.definitions(f.uri, f.pos)[0].range.start.character, f.file.text.indexOf('value=7'));
});
test('tolerant parser handles nested generic closings without corrupting later expressions', () => {
  const file = parse('class Box<T>{T value;}; int main(){Box<Box<int>> nested; int x=8>>1;}', 'file:///nested.les');
  const symbol = file.symbols.find(s => s.name === 'nested'); assert.equal(symbol.type.args[0].args[0].name, 'int');
});
test('generic type parameters are available in their scope', () => {
  assert.ok(complete('class Box<T> { void f(){ T| } };').some(s => s.label === 'T' && s.kind === 25));
  assert.ok(complete('T identity<T>(T value){ T| }').some(s => s.label === 'T' && s.kind === 25));
});
test('exception members and functions with a single bare throws type are indexed', () => {
  const file = parse('export exception Invalid<T> { T value; }; int check(int value) throws Invalid<int> { throw Invalid<int>(value); }', 'file:///throws.les');
  assert.equal(file.roots[0].name, 'Invalid');
  assert.ok(file.roots[0].members.some(member => member.name === 'value' && member.kind === 'field'));
  assert.equal(file.roots[1].name, 'check');
  assert.equal(file.roots[1].kind, 'function');
});
test('operator keyword completes and split shift operators retain their throws signatures', () => {
  assert.ok(complete('struct Box { int oper| }').some(item => item.label === 'operator'));
  const file = parse('struct Box { int operator<<=(int n) throws E { return n; } };', 'file:///shift.les');
  const op = file.symbols.find(symbol => symbol.name === 'operator <<=');
  assert.deepEqual(op.errorTypes.map(type => type.name), ['E']);
});
test('throws completion offers types rather than ordinary functions', () => {
  const result = complete('exception Bad {}; int helper() { return 0; } int run() throws (|');
  assert.ok(result.some(item => item.label === 'Bad'));
  assert.ok(!result.some(item => item.label === 'helper'));
});
test('short async signatures expose a Task and await exposes the payload', () => {
  const declarations = 'struct Payload { int amount; }; async Payload read() { return Payload(7); } ';
  assert.ok(complete(declarations + 'void run() { var job=read(); job.| }')
    .some(item => item.label === 'ready'));
  assert.ok(complete(declarations + 'async int run() { var value=await read(); value.| }')
    .some(item => item.label === 'amount'));
  const file = parse('extern "C" { export int __absolute(int value) as abs; }', 'file:///ffi.les');
  assert.ok(file.symbols.some(symbol => symbol.name === '__absolute' && symbol.kind === 'function' && symbol.nativeSymbol === 'abs'));
});
test('task completion exposes races and shows the checked timeout', () => {
  const result = complete('import std.task; async int f() { std.task.| }');
  assert.ok(result.some(item => item.label === 'race'));
  assert.ok(result.some(item => item.label === 'withTimeout' && item.detail.includes('throws TaskTimeout')));
});
test('each catch binding is visible only in its own handler', () => {
  const declarations = 'exception E<T> { T payload; }; ';
  const source = declarations + 'void run() { try {} catch(E<int> number) { number.| } catch(E<string> message) {} }';
  assert.ok(complete(source).some(item => item.label === 'payload'));
  const other = declarations + 'void run() { try {} catch(E<int> number) {} catch(E<string> message) { | } }';
  assert.ok(complete(other).some(item => item.label === 'message'));
  assert.ok(!complete(other).some(item => item.label === 'number'));
  const after = declarations + 'void run() { try {} catch(E<int> number) {} catch(E<string> message) {} | }';
  assert.ok(!complete(after).some(item => ['number', 'message'].includes(item.label)));
});
test('quick fixes remove only the redundant syntax and preserve unused initializers', () => {
  for (const probe of [
    { source: 'void f() { |unsafe { } }', code: 'W_REDUNDANT_UNSAFE', replacement: '', removed: 'unsafe ' },
    { source: 'void f() { int |value = read(); }', code: 'W_UNUSED_LOCAL', replacement: '_', removed: '' },
    { source: 'void f() { try {} catch (E e) {} |catch (E e) { work(); } }',
      code: 'S_DUPLICATE_CATCH', replacement: '', removed: 'catch (E e) { work(); }' }
  ]) {
    const { file, pos } = fixture(probe.source);
    const [fix] = errorActions(file, 3, { code: probe.code, range: { start: pos, end: pos } });
    const [edit] = fix.edit.documentChanges[0].edits;
    assert.deepEqual(edit.range.start, pos);
    assert.equal(edit.range.end.character - pos.character, probe.removed.length);
    assert.equal(edit.newText, probe.replacement);
  }
});
test('generic calls infer return types with or without explicit type arguments', () => {
  const source = 'struct Point { int x; }; const T& createView<T>(const T& original) { return original; } ';
  for (const call of ['createView(p)', 'createView<Point>(p)']) {
    assert.ok(complete(source + `int main() { Point p; var view=${call}; view.| }`).some(item => item.label === 'x'));
  }
});
test('selected imports do not invent namespace aliases or implicit extensions', () => {
  const f = fixture('import { parseInt } from std.text; int main(){ string s="a"; s.con| }');
  assert.equal(f.file.imports[0].alias, undefined);
  const items = f.service.completion(f.uri, f.pos);
  const contains = items.find(item => item.label === 'contains'); assert.ok(contains);
  assert.match(contains.additionalTextEdits.map(e => e.newText).join(''), /import std.text;/);
});
test('conditional expressions and compound string casts infer completion types', () => {
  assert.ok(complete('int main(){ var message=true ? "yes" : "no"; message.| }').some(s => s.label === 'length'));
  assert.ok(complete('int main(){ var message=(1+2) as string; message.| }').some(s => s.label === 'length'));
});
test('unsafe expression prefixes preserve inferred completion types', () => {
  assert.ok(complete('string message() { return "ok"; } int main(){ var text=unsafe message(); text.| }').some(s => s.label === 'length'));
});
test('specialized aliases preserve generic member completion and constructor inference', () => {
  const source='struct Vector2<T> { T x; T y; }; export type Vec2f=Vector2<float>; int main() { Vec2f value; value.| }';
  assert.ok(complete(source).some(s=>s.label==='x' && s.detail.includes('float')));
  assert.ok(complete(source.replace('Vec2f value;','var value=Vec2f(3.0f,4.0f);')).some(s=>s.label==='y' && s.detail.includes('float')));
});
test('alias hover and definitions point to the alias declaration', () => {
  const f=fixture('struct Vector2<T> { T x; T y; }; export type Vec2f=Vector2<float>; int main() { Vec2|f value; return 0; }');
  assert.match(f.service.hover(f.uri,f.pos).contents.value,/type Vec2f = Vector2<float>/);
  const definitions=f.service.definitions(f.uri,f.pos);
  assert.equal(definitions[0].range.start.character,f.file.text.indexOf('Vec2f='));
});
test('memory module exports allocation and lifetime operations to completion', () => {
  const list=complete('import std.memory; int main() { std.memory.| }');
  for (const name of ['allocate','deallocate','construct','destroy','create','dispose','sizeOf','alignmentOf']) assert.ok(list.some(s=>s.label===name),name);
});

test('custom annotation and reflection completions use the declaration kind', () => {
  const source='annotation Label targets(type) { string value; } @Label("sample") class Item {};';
  assert.ok(complete(source + ' @La|').some(item => item.label === 'Label'));
  const scoped=complete(source + ' int main(){ Item::| }');
  for(const name of ['Name','Instances','DerivedTypes','HasAnnotation','GetAnnotation'])
    assert.ok(scoped.some(item=>item.label===name),name);
  assert.match(complete('enum ItemKind { Sword } int main(){ ItemKind::| }')
    .find(item => item.label === 'Name')?.detail ?? '', /string/);
  assert.ok(!complete('struct Item {} int main(){ Item::| }').some(item => item.label === 'Name'));
});

test('test blocks retain local scope and newer control keywords are recognized', () => {
  const source='test "math" { int local = 7; defer { local += 1; } } int main() { return 0; }';
  const file=parse(source,'file:///tests.les');
  const local=file.symbols.find(s=>s.name==='local');
  assert.ok(local); assert.ok(local.parent);
  assert.equal(local.parent.kind,'function'); assert.match(local.parent.name,/test/);
});

test('game module completion includes transforms, ECS and containers', () => {
  let list=complete('import std.cframe; int main(){ CFrame frame; frame.| }');
  for(const name of ['Inverse','Lerp','PointToWorldSpace','ToEulerAngles','Position']) assert.ok(list.some(item=>item.label===name),name);
  list=complete('import std.collections; int main(){ Queue<int> queue; queue.| }');
  for(const name of ['push','pop','size']) assert.ok(list.some(item=>item.label===name),name);
  list=complete('import std.ecs; int main(){ World world; world.| }');
  for(const name of ['create','destroy','alive']) assert.ok(list.some(item=>item.label===name),name);
  list=complete('import std.ecs; int main(){ ComponentStore<int> store; store.| }');
  for(const name of ['readAccess','writeAccess']) assert.ok(list.some(item=>item.label===name),name);
  list=complete('import std.time; int main(){ FrameProfiler profiler; profiler.| }');
  for(const name of ['record','stats','reset']) assert.ok(list.some(item=>item.label===name),name);
  list=complete('import std.window as window; int main(){ var window=Window(64,64,"test",false); window.| }');
  for(const name of ['blit','mouseDeltaX','captureMouse','hasFocus']) assert.ok(list.some(item=>item.label===name),name);
});

test('window completion follows inferred factories and direct initialization in incomplete code', () => {
  for (const creation of [
    'Window screen(64, 64, "preview");',
    'var screen = window.Window(64, 64, "preview");',
    'var screen = makeWindow();',
  ]) {
    const items = complete('import std.window as window; var makeWindow() { return Window(64, 64, "preview"); } ' +
      `int main() { ${creation} screen.|`);
    for (const name of ['poll', 'present', 'isOpen', 'close', 'keyPressed'])
      assert.ok(items.some(item => item.label === name), `${creation} ${name}`);
    assert.ok(!items.some(item => item.label === 'handle'));
  }
});

test('window constructor hints include actual parameter names and defaults', () => {
  for (const expression of ['Window(64, |', 'window.Window(64, |', 'new Window(64, |', 'Window screen(64, |']) {
    const f = fixture(`import std.window as window; int main() { ${expression}`);
    const help = f.service.signatureHelp(f.uri, f.pos);
    assert.equal(help?.activeParameter, 1, expression);
    assert.deepEqual(help.signatures[0].parameters.map(param => param.label),
      ['int width', 'int height', 'string title', 'bool visible = true'], expression);
  }
});

test('iteration protocols preserve Less collection element types', () => {
  for (const collection of ['List<Card>', 'Sequence<Card>']) {
    const list = complete(`import std.list as list; import std.sequence; struct Card { int points; }; int main(){ ${collection} cards; for card in cards { card.| } }`);
    assert.ok(list.some(item => item.label === 'points'), collection);
  }
});

test('internal target adapters do not appear as auto-import suggestions', () => {
  const list = complete('int main(){ NativeWin| }');
  assert.ok(!list.some(item => item.label === 'NativeWindow'));
});

test('string transformations distinguish mutable receivers from const borrows', () => {
  const mutable=complete('import std.text as text; int main(){string value="abc";value.|}');
  for(const name of ['substring','copy','cut','isUpper','isLower','toUpper','toLower','makeUpper','makeLower'])
    assert.ok(mutable.some(item=>item.label===name),name);
  for(const source of ['import std.text as text; int main(){const string value="abc";value.|}',
                       'import std.text as text; void inspect(string value){value.|}']) {
    const items=complete(source);
    assert.ok(items.some(item=>item.label==='toUpper'));
    for(const name of ['cut','makeUpper','makeLower']) assert.ok(!items.some(item=>item.label===name),name);
  }
  const chain=complete('import std.text as text; int main(){string value="abc";value.cut(1).|}');
  assert.ok(chain.some(item=>item.label==='makeUpper'));
});

test('postfix references and implicit record borrows have the expected mutability', () => {
  const record = 'struct Meter { int level; void update() { level = 2; } int read() const { return level; } };';
  const readOnly = complete(record + ' void inspect(Meter value) { value.| }');
  const mutable = complete(record + ' void edit(Meter& value) { value.| }');
  assert.ok(readOnly.some(item => item.label === 'read'));
  assert.ok(!readOnly.some(item => item.label === 'update'));
  assert.ok(mutable.some(item => item.label === 'update'));
});

test('new this methods produce owned values in completion', () => {
  const items = complete('class Counter { int value; new this clone() const { return new this(); } void update() {} }; int read(Counter source) { var copied=source.clone(); copied.| }');
  assert.ok(items.some(item => item.label === 'value'));
  assert.ok(items.some(item => item.label === 'update'));
});
