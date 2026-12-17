"""Verify language and runtime capabilities with no bundled Less library."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

compiler = Path(sys.argv[1]).resolve()
repo = Path(__file__).resolve().parents[1]

with tempfile.TemporaryDirectory(prefix="less standalone ") as directory:
    root = Path(directory)
    sdk = root / "compiler"
    shutil.copytree(compiler.parent / "include", sdk / "include")
    compiler = Path(shutil.copy2(compiler, sdk))
    assert not (sdk / "library").exists()
    source = root / "main.lss"
    output = root / "main.exe"
    graph = root / "graph.json"

    def run(*args, expected=0):
        result = subprocess.run(args, cwd=root, capture_output=True, timeout=90)
        assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
        return result

    source.write_text("""
exception Failed { int code; };
async int value() { return 7; }
async void fail() throws Failed { throw Failed(await value()); }
async int main() {
    try { await fail(); }
    catch (Failed error) { return error.code; }
    return 1;
}
""", encoding="utf-8")
    run(compiler, source, "--emit-deps", graph, "--run", "-o", output, expected=7)
    assert [module["name"] for module in json.loads(graph.read_text())["modules"]] == ["__root"]
    print("PASS async, typed errors and await without any imports", flush=True)

    (root / "bindings.les").write_text("""
extern "runtime.core" {
    export unsafe void* ___heapAllocate(usize bytes);
    export unsafe void ___heapFree(void* pointer);
}
extern "runtime.memory" {
    export usize ___sizeOf<T>();
    export unsafe T* ___construct<T>(void* storage);
    export unsafe void ___destroy<T>(T* storage, usize count=1);
}
extern "runtime.numeric" { export double __sqrt(double input); }
extern "runtime.coroutines" { export Task<void> ___suspend(double seconds); }
extern "runtime.platform" { export u32 ___pid(); }
extern "runtime.console" { export unsafe int ___writeUtf8(const byte* data, usize count); }
""", encoding="utf-8")
    source.write_text("""
import bindings as host;
struct Payload { int value; };
async int main() {
    await host.___suspend(0.0);
    if host.___pid() == 0 || host.__sqrt(49.0) != 7.0 { return 2; }
    unsafe {
        void* raw = host.___heapAllocate(host.___sizeOf<Payload>());
        if raw == null { return 3; }
        Payload* p = host.___construct<Payload>(raw, 7);
        int value = (*p).value;
        host.___destroy(p);
        host.___heapFree(raw);
        string text = "standalone";
        if host.___writeUtf8(text.data(), text.length()) == 0 { return 4; }
        return value;
    }
}
""", encoding="utf-8")
    result = run(compiler, source, "--emit-deps", graph, "--run", "-o", output, expected=7)
    assert b"standalone" in result.stdout
    assert [module["name"] for module in json.loads(graph.read_text())["modules"]] == ["bindings", "__root"]
    print("PASS custom runtime bindings for storage, math, scheduler, OS and console", flush=True)

    (root / "std").mkdir()
    (root / "std" / "memory.les").write_text("export int sizeOf() { return 7; }", encoding="utf-8")
    source.write_text("import std.memory as memory; int main() { return memory.sizeOf(); }", encoding="utf-8")
    run(compiler, source, "--run", "-o", output, expected=7)
    print("PASS std.memory can be replaced by a module without special compiler treatment", flush=True)
    (root / "std" / "memory.les").unlink()

    source.write_text('extern "runtime.core" { int identity(); } int main() { return 0; }', encoding="utf-8")
    result = run(compiler, source, "--check", expected=1)
    assert b"prefixed with '__'" in result.stderr

    source.write_text("""
void register<F>(escapes F callback) { callback(); }
void testBorrow() { int count=0; register(()->{ count+=1; }); }
""", encoding="utf-8")
    assert b"escaping callbacks cannot borrow" in run(compiler, source, "--check", expected=1).stderr
    source.write_text("""
class Storage<T> { T value; T& view() { return value; } };
void reset() invalidates(Storage) {}
int main() { Storage<int> store; int& view = store.view(); reset(); return view; }
""", encoding="utf-8")
    assert b"while borrowed" in run(compiler, source, "--check", expected=1).stderr
    print("PASS custom libraries can declare escaping callbacks and storage invalidation", flush=True)

    imports = sorted(path for path in (repo / "library" / "std").rglob("*")
                     if path.suffix in {".les", ".lss", ".less"})
    names = [".".join(path.relative_to(repo / "library").with_suffix("").parts) for path in imports]
    source.write_text("".join(f"import {name} as module{i};\n" for i, name in enumerate(names)) +
                      "int main() { return 0; }\n", encoding="utf-8")
    run(compiler, source, "-I", repo / "library", "--check")
    print(f"PASS all {len(names)} standard-library modules pass the compiler together", flush=True)
