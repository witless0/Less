"""Run the native project command against a local manifest and package."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


compiler = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="less project ") as directory:
    project = Path(directory)
    (project / "main.lss").write_text("""
import numbers as numbers;
import std.system as system;
import std.testing as testing;
import separate as separate;
int main() {
    var args=system.arguments();
    if args.length()!=2 || args[1]!="two words" { return 1; }
    return addOne(answer()) - 1;
}
test "project test" { testing.expectEqual(answer(), 7); }
""", encoding="utf8")
    dependency = project / "vendor" / "numbers"
    dependency.mkdir(parents=True)
    numbers = dependency / "numbers.les"
    numbers.write_text("export int answer() { return 7; }", encoding="utf8")
    (project / "separate.lss").write_text('extern "C" { export int addOne(int x); }', encoding="utf8")
    (project / "unit.les").write_text('extern "C" { export int addOne(int x) { return x + 1; } }', encoding="utf8")
    (project / "assets").mkdir()
    (project / "assets" / "level.txt").write_text("asset", encoding="utf8")
    (project / "less.toml").write_text(f"""
[project]
entry = "main.lss"
[build]
include = [{json.dumps((root / "library").as_posix())}]
units = ["unit.les"]
[dependencies]
arithmetic = "vendor/numbers"
[package]
assets = ["assets"]
""", encoding="utf8")
    launcher = [sys.executable, root / "tools" / "less.py", "--compiler", compiler]

    def run(*args, expected=0):
        result = subprocess.run([*launcher, *args], cwd=project, capture_output=True, timeout=90)
        assert result.returncode == expected, result.stdout + result.stderr
        return result.stdout + result.stderr

    assert b"differ from the lock file" in run("build", expected=1)
    run("lock")
    run("run", "--", "two words", expected=7)
    assert run("build").count(b"Reused native object") == 2
    assert b"1/1 tests passed" in run("test")
    run("package")
    with zipfile.ZipFile(project / "build" / "main.zip") as archive:
        assert archive.namelist() == ["assets/level.txt", "main.exe"]
        assert archive.read("assets/level.txt") == b"asset"
    graph = json.loads((project / "build" / "main.deps.json").read_text(encoding="utf8"))
    assert graph["modules"][-1]["imports"] == ["numbers", "std.system", "std.testing", "separate"]
    (project / "unit.les").write_text('extern "C" { export int addOne(int x) { return x + 2; } }', encoding="utf8")
    changed = run("run", "--", "two words", expected=8)
    assert changed.count(b"Compiled native object") == 1 and changed.count(b"Reused native object") == 1
    numbers.write_text("export int answer() { return 8; }", encoding="utf8")
    assert b"differ from the lock file" in run("build", expected=1)
    run("lock")
    run("run", "--", "two words", expected=9)
    print("PASS project lock, dependency changes, run, incremental build, tests and packaging")
