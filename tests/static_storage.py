"""Check static storage and member lookup through the frontend and native backend."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

compiler = Path(sys.argv[1]).resolve()


with tempfile.TemporaryDirectory(prefix="less static ") as folder:
    folder = Path(folder)
    source = folder / "main.les"
    executable = folder / "static.exe"
    (folder / "counter.les").write_text("""
static int initialValue = 2;
static int initial() { return initialValue; }
export static class Counter {
    private static int value = initial();
    const int step = 3;
    static int count {
        get { return value; }
        set(n) { value = n; }
    }
    static int add() { count += step; return count; }
};
export class Box<T> {
    static T item;
    static T read() { return item; }
};
export struct Factory {
    Factory() {}
    static int base() { return 7; }
    static int value() { return Factory.base(); }
};
""", encoding="utf8")

    source.write_text("""
import counter as tools;
static var initialized = 0;
static int seed(int n) { initialized += 1; return n; }
int next(int n) {
    static int local = seed(n);
    local += 1;
    return local;
}
int main() {
    tools.Counter.count += 2;
    if Counter.add() != 7 { return 1; }
    if tools.Counter.count != 7 { return 2; }
    if next(10) != 11 || next(99) != 12 || initialized != 1 { return 3; }
    tools.Box<int>.item = 4;
    Box<long>.item = 6;
    if tools.Box<int>.read() != 4 || Box<long>.read() != 6 || Factory.value() != 7 { return 4; }
    return 0;
}
""", encoding="utf8")
    result = subprocess.run([compiler, source, "-o", executable], capture_output=True, timeout=90)
    assert result.returncode == 0, result.stderr.decode(errors="replace")
    assert subprocess.run([executable], timeout=10).returncode == 0
    print("PASS static storage, module qualification, properties and generic specialization", flush=True)

    invalid = [
        ("class P { int x; static int f() { return x; } };", "requires an object"),
        ("class P { int f() { return 0; } static int g() { return f(); } };", "requires an object"),
        ("class P { static int f() { return this.f(); } };", "instance context"),
        ("class P { int x; static int f() { var read=() -> this.x; return 0; } };", "instance context"),
        ("class P { int x; static int cache=x; };", "requires an object"),
        ("class P { int x; }; int main() { return P.x; }", "requires an object"),
        ("static class P {}; class Q extends P {};", "inherit from a static class"),
        ("static class P<T> {};", "cannot be generic"),
        ("static class P {}; void f(P value) {}", "static class as a value type"),
        ("static class P {}; int main() { var value=P; return 0; }", "can only qualify"),
        ("export static int counter=0;", "cannot be exported"),
        ("export static int f() { return 0; }", "cannot be exported"),
        ("class P { static virtual int f() { return 0; } };", "virtual dispatch"),
        ("int f(int n) { static int& value=n; return value; }", "owned storage"),
        ("import counter as counter; int main() { return counter.initial(); }", "does not export"),
        ("import counter as counter; int main() { return counter.initialValue; }", "does not export"),
    ]
    for code, message in invalid:
        source.write_text(code, encoding="utf8")
        result = subprocess.run([compiler, source, "--analyze-json"], capture_output=True, timeout=15)
        analysis = json.loads(result.stdout)
        assert result.returncode == 1 and any(
            message in issue["message"] for issue in analysis["diagnostics"]
        ), (code, analysis["diagnostics"])
    print(f"PASS {len(invalid)} static diagnostics without a native backend")
