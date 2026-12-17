"""Compare the scalar LLVM backend against the default C++ backend."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


compiler = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="less llvm ") as folder:
    folder = Path(folder)
    source = folder / "scalar.les"
    intermediate = folder / "scalar.ll"
    (folder / "arithmetic.lss").write_text("""
export type Number = int;
int offset(int n) { return n + 1; }
export int twice(Number n) { return offset(n * 2); }
""", encoding="utf8")
    (folder / "bridge.les").write_text("""
import { twice } from arithmetic;
export int adjust(int n) { return twice(n) + 2; }
""", encoding="utf8")
    source.write_text("""
import bridge as math;
import arithmetic as arithmetic;
int sum(int n) {
    if n <= 0 { return 0; }
    return n + sum(n - 1);
}
bool same(int a, int b) { return a == b; }
int series(int max) {
    int result = 0;
    for (int current = 1; current <= max; current++) { result += current; }
    return result;
}
int seriesUntil(int max) {
    int result = 0;
    for (int current = 5; current < max; current++) { result += current; }
    return result;
}
int cube(int value) { return value ^ 3; }
int conditional(int a, int b) {
    return a ? (b ? 1 : 7) : (14 / b);
}
int main() {
    int result(3);
    for (int i = 0; i < 4; i = i + 1) {
        if i == 1 { continue; }
        result = result + i;
    }
    while result < 10 { result = result + 1; }
    int maximum = 2147483647;
    if maximum + 1 >= 0 { return 1; }
    int minimum = maximum + 1;
    if minimum / -1 != minimum { return 3; }
    if minimum % -1 != 0 { return 4; }
    if -7 / 2 != -3 { return 5; }
    if -7 % 2 != -1 { return 6; }
    int zero = result - 10;
    if (zero && (4 / zero)) || ((result || (4 / zero)) && !conditional(result, zero)) { return 8; }
    if conditional(result, zero) != 7 || conditional(zero, 2) != 7 { return 9; }
    if math.adjust(2) != 7 || arithmetic.twice(3) != 7 { return 10; }
    if 008 + 012 != 20 || ((1 << 31) != minimum) || ((-7 >> 1) != -4) { return 11; }
    if (~maximum) != minimum || (2 ^ 31) != minimum || (0 ^ 0) != 1 { return 12; }
    if series(-10) != 0 || series(0) != 0 || series(50000) != 1250025000 ||
        series(65536) != -2147450880 || seriesUntil(5) != 0 || seriesUntil(8) != 18 { return 13; }
    if cube(-3) != -27 || cube(65536) != 0 { return 14; }
    if same(result, sum(4)) { return 7; }
    return 2;
}
""", encoding="utf8")

    def compile(*args):
        return subprocess.run([compiler, source, *args], capture_output=True, timeout=90)

    result = compile("--emit-llvm", intermediate, "--backend", "must-not-launch.exe")
    assert result.returncode == 0, result.stderr
    ir = intermediate.read_text(encoding="utf8")
    assert "define i32 @main()" in ir and "br i1 " in ir and " = add i32 " in ir
    assert "sdiv i64" in ir and "srem i64" in ir and "call void @abort()" in ir
    assert " = phi i1 " in ir and " = phi i32 " in ir
    assert all(op in ir for op in ("icmp uge i32", "shl i32", "ashr i32", "xor i32"))
    assert "spin:\n  br label %spin" in ir and "%product = mul i64 %count, %endpoints" in ir
    assert "  %last = sub i64 %end, 1" in ir
    print("PASS LLVM IR from typed control flow", flush=True)

    if shutil.which("clang"):
        for flags in ([], ["--llvm"], ["--llvm", "-O0"]):
            executable = folder / "result.exe"
            result = compile(*flags, "-o", executable)
            assert result.returncode == 0, result.stderr
            assert subprocess.run([executable], timeout=10).returncode == 7
        print("PASS matching C++ and LLVM behavior at -O0 and -O2", flush=True)

        unit = folder / "native.lss"
        unit.write_text('extern "C" { export int bonus(int n) { return n + 3; } export bool invert(bool v) { return !v; } }', encoding="utf8")
        source.write_text('extern "C" { int bonus(int n); bool invert(bool v); } int main() { return invert(false) && !invert(true) ? bonus(4) : 1; }', encoding="utf8")
        result = compile("--emit-llvm", intermediate)
        assert result.returncode == 0, result.stderr
        ffi_ir = intermediate.read_text(encoding="utf8")
        assert "declare zeroext i1 @invert(i1 zeroext)" in ffi_ir
        assert "call zeroext i1 @invert(i1 zeroext" in ffi_ir
        for flags in ([], ["--llvm"]):
            obj = folder / "native.obj"
            executable = folder / "cross.exe"
            result = subprocess.run([compiler, unit, *flags, "-c", "-o", obj], capture_output=True, timeout=90)
            assert result.returncode == 0, result.stderr
            consumer = [] if flags else ["--llvm"]
            result = compile(*consumer, "--link", obj, "-o", executable)
            assert result.returncode == 0, result.stderr
            assert subprocess.run([executable], timeout=10).returncode == 7
        print("PASS separate Less objects crossing the GCC and LLVM C ABI", flush=True)
        if shutil.which("gcc") and shutil.which("g++"):
            foreign = folder / "caller.c"
            foreign.write_text("extern int bonus(int);\nextern _Bool invert(_Bool);\nint main(void) { return invert(0) && !invert(1) ? bonus(4) : 1; }\n", encoding="utf8")
            foreign_object = folder / "caller.obj"
            subprocess.run(["gcc", "-c", foreign, "-o", foreign_object], check=True, timeout=90)
            subprocess.run(["g++", foreign_object, obj, "-o", executable], check=True, timeout=90)
            assert subprocess.run([executable], timeout=10).returncode == 7
            foreign.write_text("_Bool c_flip(_Bool value) { return !value; }\n", encoding="utf8")
            subprocess.run(["gcc", "-c", foreign, "-o", foreign_object], check=True, timeout=90)
            source.write_text('extern "C" { bool c_flip(bool value); } int main() { return c_flip(false) && !c_flip(true) ? 7 : 1; }', encoding="utf8")
            result = compile("--llvm", "--link", foreign_object, "-o", executable)
            assert result.returncode == 0, result.stderr
            assert subprocess.run([executable], timeout=10).returncode == 7
            print("PASS Windows C bool ABI in both directions", flush=True)
    else:
        print("SKIP native LLVM comparison; clang is absent")

    for program, reason in [
        ('int main() { string unsupported = "hello"; return 0; }', "string"),
        ("int main() { static int counter = 7; return counter; }", "static variables"),
        ("int main() { double d = 4.0; return 0; }", "double"),
        ("int main() { int x=1; return x=2; }", "assignment only as a statement"),
    ]:
        source.write_text(program, encoding="utf8")
        result = compile("--emit-llvm", intermediate)
        assert result.returncode == 1 and reason.encode() in result.stderr, result.stderr
    print("PASS unsupported constructs produce Less diagnostics")
