"""Exercise explicit integer policies, allocation counters, and borrow diagnostics."""

from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
COMPILER = Path(sys.argv[1]).resolve()


def compile_source(path, *args):
    return subprocess.run(
        [str(COMPILER), str(path), "-I", str(ROOT / "library"), *map(str, args)],
        capture_output=True, text=True, encoding="utf-8", timeout=180,
    )


with tempfile.TemporaryDirectory(prefix="less foundation ") as directory:
    path = Path(directory) / "main.les"
    path.write_text("""
import std.integer;
import std.fixed_stack;
import std.arena as arena;
import std.memory as memory;
class Widget { int value = 7; };
struct Point { int x; };
int readPoint(Point p) { return p.x; }
int copyPoint(new Point p) { p.x += 1; return p.x; }
Point& editPoint(Point& p) { p.x += 1; return p; }
int inspectWidget(Widget w) { return w.value; }
int[..] chooseSlice(int[..] input, bool overwrite) {
    int[] local = {99};
    int[..] result = input;
    if overwrite {
        result = local[0..1];
        result = input;
    }
    return result;
}
int main() {
    long lo = -9223372036854775807 - 1;
    long hi = 9223372036854775807;
    if checkedAdd(hi, 1) != null || checkedAdd(lo, -1) != null { return 1; }
    if checkedSub(lo, 1) != null || checkedSub(hi, -1) != null { return 2; }
    if checkedMul(lo, -1) != null || checkedMul(-1, lo) != null ||
       checkedMul(hi, 2) != null || checkedMul(0, lo) != 0 { return 3; }
    if checkedDiv(lo, -1) != null || checkedDiv(5, 0) != null ||
       checkedDiv(-9, 2) != -4 { return 4; }
    if checkedMul(-2, -3) != 6 || checkedSub(hi, hi) != 0 ||
       checkedAdd(lo, hi) != -1 { return 5; }
    var before = memory.allocationCounts();
    Widget widget;
    int* data = unsafe memory.allocate<int>(1);
    if data == null { return 6; }
    unsafe memory.deallocate(data);
    int[] dataArray;
    bool[] boolArray;
    dataArray.reserve(8);
    boolArray.reserve(8);
    var after = memory.allocationCounts();
    if memory.allocationStatsEnabled() {
        if after.owners - before.owners != 1 ||
           after.rawBlocks - before.rawBlocks != 1 ||
           after.arrayBlocks - before.arrayBlocks != 2 ||
           after.requestedBytes <= before.requestedBytes { return 7; }
    } else if after.owners != 0 || after.rawBlocks != 0 || after.requestedBytes != 0 {
        return 8;
    }
    FixedStack32<int> work;
    if work.pop() != null { return 10; }
    for i in 0..32 { if !work.push(i) { return 11; } }
    if work.push(99) || work.pop() != 31 || work.size() != 31 { return 12; }
    work.clear();
    if !work.empty() { return 13; }
    Point point(3);
    if readPoint(point) != 3 || copyPoint(point) != 4 || point.x != 3 { return 14; }
    { Point& alias = editPoint(point); alias.x += 1; }
    if point.x != 5 { return 15; }
    if ((point.x as int) & 1) != 1 || (point.x as int & 1) != 1 { return 16; }
    if checkedInt(2147483648) != null || checkedInt(-2147483648) != -2147483648 ||
       checkedU32(-1) != null || checkedU32(4294967295) == null { return 17; }
    Arena arena(1024);
    if arena.capacity() != 1024 { return 18; }
    var aligned = arena.allocate(8, 64);
    if aligned == null || (unsafe aligned as usize) % 64 != 0 { return 19; }
    usize used = arena.used();
    if arena.allocate(1024) != null || arena.allocate(1, 3) != null ||
       arena.used() != used { return 20; }
    arena.reset();
    if arena.used() != 0 || arena.allocate(8, 64) != aligned { return 21; }
    if ((-0.75) as u32) != 0 || (127.75 as i8) != 127 || ((-128.75) as i8) != -128 { return 22; }
    int[] owned = {7, 8};
    var borrowed = chooseSlice(owned[0..2], true);
    if borrowed[0] != 7 || borrowed[1] != 8 { return 23; }
    return inspectWidget(widget) == 7 ? 0 : 9;
}
""", encoding="utf-8")
    for flags in ([], ["--allocation-stats"]):
        output = path.with_suffix(".exe")
        result = compile_source(path, "-o", output, *flags)
        assert result.returncode == 0, result.stdout + result.stderr
        executed = subprocess.run([str(output)], timeout=10)
        assert executed.returncode == 0, (flags, executed.returncode)

    path.write_text("int main() { double value=18446744073709551616.0; "
                    "u64 number=value as u64; return number as int; }", encoding="utf-8")
    result = compile_source(path, "-o", output)
    assert result.returncode == 0, result.stdout + result.stderr
    ran = subprocess.run([str(output)], capture_output=True, timeout=10)
    assert ran.returncode == 70 and b"out of integer range" in ran.stderr, ran.stderr

    for name, source in {
        "user method": """
class Buffer {
    int[] items = {1};
    const int[..] view() const { return items[0..1]; }
    void refresh() { items.clear(); }
};
int main() { Buffer b; const int[..] saved = b.view(); b.refresh(); return saved[0]; }
""",
        "mutable argument": """
void refresh(&string value) { value = "x"; }
int main() { string value = "ab"; const char[..] saved = value[0..2];
    refresh(value); return saved[1]; }
""",
        "implicit struct const borrow": """
struct Point { int x; };
void change(Point p) { p.x = 8; }
int main() { return 0; }
""",
        "string replacement": """
int main() { string value = "ab"; const char[..] saved = value[0..2];
    value += "more"; return saved[1]; }
""",
    }.items():
        path.write_text(source, encoding="utf-8")
        result = compile_source(path, "--check")
        expected = "constant" if name == "implicit struct const borrow" else "while borrowed"
        assert result.returncode != 0 and expected in result.stderr, (name, result.stderr)
        print("PASS", name)
    print("PASS checked i64 arithmetic and allocation counters")
