"""Frontend analysis, source bindings and editor protocol without a native backend."""
import json
import re
from pathlib import Path
import subprocess
import sys
import tempfile

COMPILER = Path(sys.argv[1]).resolve()
ROOT = Path(__file__).resolve().parents[1]
checks = 0

def check(value, detail):
    global checks
    assert value, detail
    checks += 1

with tempfile.TemporaryDirectory(prefix="less semantic Юникод ") as directory:
    folder = Path(directory)
    source = folder / "main.les"
    source.write_text("int main() { return 99; }", encoding="utf8")

    def analyze(text):
        result = subprocess.run([str(COMPILER), str(source), "--analyze-json", "--source-stdin",
                                 "--backend", str(folder / "backend-must-not-run.exe"), "-I", str(ROOT / "library")],
                                input=text.encode("utf8"), capture_output=True, timeout=15)
        assert result.stdout, (text, result.returncode, result.stderr)
        data = json.loads(result.stdout)
        check(data["schemaVersion"] == 1 and data["positionEncoding"] == "utf-16", data)
        check(result.returncode == (0 if data["success"] else 1), result.stderr)
        return data

    invalid = [
        ("int main() { return absent; }", "unknown identifier"),
        ("int main() { absent(); return 0; }", "unknown function"),
        ("int main() { Missing item; return 0; }", "unknown type"),
        ('int main() { int x="bad"; return 0; }', "cannot convert"),
        ('int f() { return "bad"; }', "cannot convert"),
        ('int f(int n) { return n; } int main() { return f("bad"); }', "no matching overload"),
        ("int main() { const int x=1; x=2; return x; }", "constant"),
        ("int main() { int? x=null; int y=x; return y; }", "cannot convert"),
        ("struct P { int x; }; int main() { P? p=null; return p.x; }", "nullable value"),
        ("int f(int x) { return x; } int main() { return f(); }", "no matching overload"),
        ("int f() { return; }", "must return a value"),
        ("void f() { return 1; }", "void function"),
        ("int main() { &int x=7; return 0; }", "lvalue"),
        ('int main() { string s="x"; return s as int; }', "invalid cast"),
        ("int main() { int x=; }", "expected"),
    ]
    for text, message in invalid:
        data = analyze(text)
        check(not data["success"] and any(message in d["message"] for d in data["diagnostics"]), (text, data["diagnostics"]))

    errors = ('exception ReadError<T> { T value; }; exception Other {}; '
              'int read() throws (ReadError<int>, Other) { throw ReadError<int>(7); }\n')
    code = errors + 'int load() { try { return read(); } catch(ReadError<string> e) { return 0; } }'
    data = analyze(code)
    issue, = [d for d in data["diagnostics"] if d["code"] == "S_UNHANDLED_ERROR"]
    check(issue["data"]["errorTypes"] == ["ReadError<int>", "Other"], issue)
    check(issue["data"]["functionName"] == {"line": 1, "character": 4}, issue)
    call = code.splitlines()[1].index("read")
    check(issue["range"] == {"start": {"line": 1, "character": call},
                             "end": {"line": 1, "character": call + 4}}, issue)
    data = analyze(errors + 'int main() { return read(); }')
    issue = next(d for d in data["diagnostics"] if d["code"] == "S_UNHANDLED_ERROR")
    check("functionName" not in issue["data"] and "beforeStatement" in issue["data"], issue)

    ir_source = folder / "error_flow.les"
    ir_source.write_text(errors + 'int main() { try { return read(); } '
                         'catch(ReadError<int> e) { return e.value; } catch(Other e) { return 9; } }',
                         encoding="utf8")
    ir = folder / "typed.ir"
    compiled = subprocess.run([str(COMPILER), str(ir_source), "--emit-ir", str(ir)], capture_output=True)
    check(compiled.returncode == 0, compiled.stderr)
    ir_text = ir.read_text(encoding="utf8")
    invoke = re.search(r"invoke %\d+ bb(\d+) bb(\d+) \[ReadError<int>\] bb(\d+) \[Other\]", ir_text)
    check(invoke and len(set(invoke.groups())) == 3 and "error.propagate" in ir_text, ir_text)

    data = analyze('async int answer() { return 7; } async int main() { return await answer(); }')
    check(data["success"] and any(s["name"] == "answer" and s["type"]["display"] == "Task<int>"
                                 for s in data["symbols"]), data["diagnostics"])
    data = analyze('async int answer() { return 7; } async int main() { return answer().get(); }')
    check(data["success"] and any(d["code"] == "W_BLOCKING_TASK_GET" for d in data["diagnostics"]),
          data["diagnostics"])
    data = analyze('async var answer() { return 7; }')
    check(not data["success"] and any("explicit result type" in d["message"] for d in data["diagnostics"]),
          data["diagnostics"])
    data = analyze('struct View { int[..] data; }; class Parent { View view; }; '
                   'class Child extends Parent {}; async int work(new Child input) { return 0; }')
    check(not data["success"] and any("async parameters must own" in d["message"]
                                      for d in data["diagnostics"]), data["diagnostics"])
    data = analyze('import std.task as task; async int load() { return 7; } '
                   'async int next() { return await task.withTimeout(load(), 0.1); }')
    issue, = [d for d in data["diagnostics"] if d["code"] == "S_UNHANDLED_ERROR"]
    check(issue["data"]["errorTypes"] == ["TaskTimeout"], issue)
    data = analyze('import std.task as task; exception E<T> { T value; }; '
                   'async Task<int> fail() throws E<int> { throw E<int>(1); } '
                   'async int wrong() throws E<string> { return await fail(); }')
    check(any(d["code"] == "S_UNHANDLED_ERROR" and "E<int>" in d["message"] for d in data["diagnostics"]), data)

    (folder / "first.les").write_text(
        "export exception Failure { int value; }; export int read() throws Failure { throw Failure(7); } "
        "export exception Report<T> { int value; }; type ReportFailure = Report<Failure>; "
        "export int report() throws ReportFailure { throw Report<Failure>(7); }",
        encoding="utf8")
    (folder / "second.les").write_text(
        'export exception Failure { string value; }; export int other() { return 0; }', encoding="utf8")
    data = analyze("import { read } from first; import { Failure } from second; "
                   "int main() { catch(Failure e) { return 0; }; return read(); }")
    issue, = [d for d in data["diagnostics"] if d["severity"] == 1]
    check(issue["code"] == "S_UNHANDLED_ERROR" and "'Failure' from first" in issue["message"]
          and "data" not in issue, data)
    data = analyze("import { read } from first; import { other } from second; int load() { return read(); }")
    issue, = [d for d in data["diagnostics"] if d["severity"] == 1]
    check(issue["data"]["imports"] == {"first": ["Failure"]}, issue)
    data = analyze("import { read, Failure } from first; import { other } from second; "
                   "int main() { catch(Failure e) { return e.value; }; return read()+other(); }")
    check(data["success"], data["diagnostics"])
    data = analyze("import { report, Report } from first; import { Failure } from second; "
                   "int main() { catch(Report<Failure> e) { return 0; }; return report(); }")
    issue, = [d for d in data["diagnostics"] if d["severity"] == 1]
    check(issue["code"] == "S_UNHANDLED_ERROR" and "Report<Failure>" in issue["message"], issue)

    data = analyze('int main(){ return 0; int unused = 2; }')
    check(data["success"] and any(
        d["code"] == "W_UNREACHABLE" and d["severity"] == 2 for d in data["diagnostics"]
    ), data)
    data = analyze('void refresh(&string s){s="longer";} int main(){'
                   'string s="ab"; const char[..] bytes=s[0..2]; refresh(s); return bytes[1];}')
    check(not data["success"] and any(
        d["severity"] == 1 and "while borrowed" in d["message"] for d in data["diagnostics"]
    ), data)
    data = analyze("""int[..] select(int[..] a, int[..] b, bool second) {
    var view = a;
    if second { view = b; }
    return view;
}
int[..] forward(int[..] a, int[..] b) { return select(a, b, false); }
int main() {
    int[] first = {1};
    int[] second = {2};
    var held = forward(first[..], second[..]);
    second.pushBack(3);
    return held[0];
}""")
    issue, = [d for d in data["diagnostics"] if d["severity"] == 1]
    check(issue["code"] == "S_BORROW_CONFLICT" and "second" in issue["message"], issue)
    check(len(issue["relatedInformation"]) == 2, issue)
    check({n["range"]["start"]["line"] for n in issue["relatedInformation"]} == {8, 9}, issue)
    for case_text, code in [
        ("int main(){ int[] a={1}; int[] replacement={2}; int[]& alias=a; "
         "var view=a[..]; alias=replacement; return view[0]; }", "S_BORROW_CONFLICT"),
        ("struct Box { int[..] data; }; Box bad(){ int[] local={1}; return Box(local[..]); }",
         "S_LIFETIME"),
        ("struct Box<T> { T[..] data; }; Box<int> bad(){ int[] local={1}; "
         "Box<int> box(local[..]); return box; }", "S_LIFETIME"),
        ("exception Failed { int code; }; void fail() throws Failed { throw Failed(1); } "
         "int main(){ int[] a={1}; int[] b={2}; var view=a[..]; "
         "try { var intermediate=b[..]; view=intermediate; fail(); view=a[..]; } "
         "catch(Failed error) { b.pushBack(3); } "
         "return view[0]; }", "S_BORROW_CONFLICT"),
        ("int main(){ int[] a={1}; int[] b={2}; var view=a[..]; int i=0; "
         "while i<2 { b.pushBack(3); var intermediate=b[..]; view=intermediate; i+=1; } "
         "return view[0]; }", "S_BORROW_CONFLICT"),
    ]:
        data = analyze(case_text)
        check(any(issue["code"] == code for issue in data["diagnostics"]), data["diagnostics"])
    data = analyze("int main(){ int[] a={1}; int[] replacement={2}; int[]& alias=a; "
                   "var view=a[..]; int last=view[0]; alias=replacement; return last; }")
    check(data["success"], data["diagnostics"])
    data = analyze("int pick(long n) { return 1; }\n"
                   "int pick(double n) { return 2; }\n"
                   "int pick(string n) { return 3; }\n"
                   "int main() { return pick(7); }")
    issue, = [d for d in data["diagnostics"] if d["severity"] == 1]
    check(issue["code"] == "S_AMBIGUOUS_OVERLOAD", issue)
    check({note["range"]["start"]["line"] for note in issue["relatedInformation"]} == {0, 1}, issue)
    data = analyze('int main(){int n=7;int* p=unsafe &n;unsafe return *p;}')
    check(data["success"], data["diagnostics"])

    data = analyze('struct P {int x;}; int read(P p){return p.x;} '
                   'void modify(P& p){p.x=9;} int main(){P p(0);modify(p);return read(p);}')
    check(data["success"], data["diagnostics"])
    params = [s["type"] for s in data["symbols"] if s["name"] == "p" and s["kind"] == "parameter"]
    check({p["display"] for p in params} == {"const P&", "P&"}, params)

    data = analyze('int main(){ int n=12/0; double d=1.0/0; return n; }')
    warnings = [d for d in data["diagnostics"] if d["code"] == "W_ZERO_DIVISOR"]
    check(data["success"] and len(warnings) == 1 and warnings[0]["severity"] == 2, data)
    data = analyze('int main(){ int n=1; n<<=0x20; n=n>>-1; n=n<<31; return n>>-0; }')
    warnings = [d for d in data["diagnostics"] if d["code"] == "W_SHIFT_COUNT"]
    check(data["success"] and len(warnings) == 2 and all(d["severity"] == 2 for d in warnings), data)
    data = analyze('int pass(int n){return n;} int main(){ int a=-2147483648; int b=2147483647; '
                   'long wide=5_000_000_004; int c=wide as int; pass(5000000004); return -2147483649; }')
    warnings = [d for d in data["diagnostics"] if d["code"] == "W_INTEGER_NARROWING"]
    check(data["success"] and len(warnings) == 2 and all(d["severity"] == 2 for d in warnings), data)
    extension = ('struct Holder { int x; }; '
                 'extension const Holder { const int& select(const int& item) { return item; } }; ')
    data = analyze(extension + 'const int& bad(Holder owner) { int local=3; return owner.select(local); }')
    check(not data["success"] and any(d["code"] == "S_LIFETIME" for d in data["diagnostics"]), data)

    # Slice assignments replace origins on each path. A branch that returns
    # early cannot contribute a stale origin to a later return.
    prefix = 'int[..] slice(int[..] input, bool flag) { int[] local={1}; int[..] result=input; '
    for suffix in [
        'result=local[0..1]; return result; }',
        'if flag { result=local[0..1]; } else { result=input; } return result; }',
        'while flag { result=local[0..1]; break; } return result; }',
    ]:
        code = prefix + suffix
        data = analyze(code)
        found = [d for d in data["diagnostics"] if d["code"] == "S_LIFETIME"]
        check(not data["success"] and len(found) == 1, data["diagnostics"])
        check(found[0]["range"]["start"]["character"] == code.rindex("return result") + len("return "), found)

    data = analyze(prefix + 'if flag { result=local[0..1]; result=input; } return result; }')
    check(data["success"], data["diagnostics"])
    data = analyze(prefix + 'if flag { result=local[0..1]; return input; } return result; }')
    check(data["success"], data["diagnostics"])
    data = analyze('int[..] echo(int[..] source){return source;} '
                   'int[..] bad(){int[] local={1};return echo(local[0..1]);}')
    check(not data["success"] and any(d["code"] == "S_LIFETIME" for d in data["diagnostics"]), data)

    data = analyze('const int& echo(const int& value=4){return value;} '
                   'const int& bad(){return echo();}')
    check(not data["success"] and any(d["code"] == "S_LIFETIME" for d in data["diagnostics"]), data)

    data = analyze('int[..] echo(int[..] source){return source;} '
                   'int[] make(){int[] data={1};return data;} '
                   'int main(){var view=echo(make()[0..1]);return view[0];}')
    check(not data["success"] and any(
        "temporary object" in d["message"] for d in data["diagnostics"]
    ), data["diagnostics"])

    text = 'string pick(string value) { return value; } int pick(int value) { return value; } int main() { var item=pick("yes"); { int item=7; item+=1; } return item.length() as int; }'
    data = analyze(text)
    check(data["success"], data["diagnostics"])
    declarations = {s["id"]: s for s in data["symbols"]}
    items = [s for s in data["symbols"] if s["name"] == "item"]
    check(sorted(s["type"]["name"] for s in items) == ["int", "string"], items)
    call = next(e for e in data["expressions"] if e["range"]["start"]["character"] == text.index('pick("yes")'))
    check("string value" in declarations[call["target"]]["signature"], call)
    usage = next(e for e in data["expressions"] if e["range"]["start"]["character"] == text.index("item.length"))
    check(declarations[usage["target"]]["type"]["name"] == "string", usage)

    data = analyze('struct Box<T> { T value; }; int main() { Box<int> box(7); var item=box.value; return item; }')
    check(data["success"], data["diagnostics"])
    check(next(s for s in data["symbols"] if s["name"] == "item")["type"]["name"] == "int", data)
    text = 'class List<T> { private struct Node<U> { this* next; U value; }; Node<T> root; }; int main() { List<int> list; return 0; }'
    data = analyze(text)
    check(data["success"], data["diagnostics"])
    self_use = next(e for e in data["expressions"] if e["range"]["start"]["character"] == text.index("this*"))
    check(self_use["type"]["name"] == "List::Node" and self_use["type"]["pointer"], self_use)
    check(self_use["range"]["end"]["character"] - self_use["range"]["start"]["character"] == 4, self_use)
    data = analyze('int read(int* p) { unsafe return *p; } int main() { int value=7; int* pointer=unsafe &value; int result=unsafe read(pointer); return result; }')
    check(data["success"], data["diagnostics"])
    check(next(s for s in data["symbols"] if s["name"] == "pointer")["type"]["pointer"], data)
    data = analyze('int main() { int* p=null; int bad=unsafe missing; int alsoBad=*p; return 0; }')
    check(any("unknown identifier" in d["message"] for d in data["diagnostics"]) and any("unsafe" in d["message"] for d in data["diagnostics"]), "unsafe permission leaked during error recovery")
    for source_text in (
        'int read(int* p) { return p[0]; }',
        'int read(int* p) { return *p; }',
        'unsafe void trustedCall() {} int main() { trustedCall(); return 0; }',
        'import std.memory as memory; int main() { var ptr=memory.allocate<int>(); return 0; }',
    ):
        data = analyze(source_text)
        check(not data["success"] and any(d["code"] == "S_UNSAFE_REQUIRED" for d in data["diagnostics"]),
              data["diagnostics"])
    data = analyze('extern "C" { export string invalid() { return ""; } }')
    check(not data["success"] and any("extern C result" in d["message"]
                                      for d in data["diagnostics"]), data["diagnostics"])
    data = analyze('unsafe int declared() { return 7; } int main() { int unused=0; '
                   'unsafe { int _ignored = 7; } return unsafe declared(); }')
    check(data["success"] and sorted(d["code"] for d in data["diagnostics"]) ==
          ["W_REDUNDANT_UNSAFE", "W_UNUSED_LOCAL"], data["diagnostics"])
    data = analyze('int read(int* p) { return unsafe p[0]; } int main() { '
                   'int value=7; int* ptr=unsafe &value; return read(ptr); }')
    check(data["success"] and not any(d["code"] == "W_REDUNDANT_UNSAFE" for d in data["diagnostics"]),
          data["diagnostics"])

    text = 'int main() { string s="🚀Привет"; return missing; }'
    data = analyze(text)
    check(data["diagnostics"][0]["range"]["start"]["character"] == len(text[:text.index("missing")].encode("utf-16-le")) // 2, data)
    check(source.read_text(encoding="utf8") == "int main() { return 99; }", "stdin must not overwrite disk")
    text = 'int main() {\r\n string text="Привет🚀";\r\n return 0;\r\n}\r\n'
    data = analyze(text)
    fingerprint = 14695981039346656037
    for byte in text.encode("utf8"):
        fingerprint = ((fingerprint ^ byte) * 1099511628211) & ((1 << 64) - 1)
    check(data["files"][0]["contentHash"] == f"{fingerprint:016x}", "stdin changed CRLF bytes")
    check(not list(folder.glob("*.cpp")) and not list(folder.glob("*.exe")), "analysis created backend output")

    (folder / "math.les").write_text("export int answer() { return 7; }", encoding="utf8")
    data = analyze("import math as math; int main() { return math.answer(); }")
    check(data["success"] and len(data["files"]) == 2, data)
    check(any(s["path"].endswith("math.les") and s["name"] == "answer" for s in data["symbols"]), data)
    data = analyze('import std.console as console; int main() { console.writeLine("Привет"); return 0; }')
    check(data["success"], data["diagnostics"])
    check(len(data["symbols"]) > 100 and len(data["expressions"]) > 500, "stdlib was not analyzed")
    check(all(not e["target"] or e["target"] in {s["id"] for s in data["symbols"]} for e in data["expressions"]), "unresolved symbol IDs")

print(f"{checks} semantic analysis checks passed")
