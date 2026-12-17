"""Assemble a Windows SDK and VSIX release, then test the unpacked SDK."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zipfile


def run(*args, cwd=None, expected=0, env=None):
    result = subprocess.run(args, cwd=cwd, env=env, capture_output=True, timeout=120)
    if result.returncode != expected:
        print(result.stdout.decode("utf-8", errors="replace"), file=sys.stderr)
        print(result.stderr.decode("utf-8", errors="replace"), file=sys.stderr)
        raise RuntimeError(f"{args[0]} exited with {result.returncode}, expected {expected}")
    return result.stdout, result.stderr


def write_zip(tree, destination):
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for source in sorted(path for path in tree.rglob("*") if path.is_file()):
            entry = zipfile.ZipInfo(source.relative_to(tree).as_posix())
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, source.read_bytes(), compresslevel=9)


def smoke(sdk, work, version):
    work.mkdir()
    compiler = sdk / "lessc.exe"
    stdout, _ = run(compiler, "--version", cwd=work)
    assert stdout.decode().strip() == f"lessc {version}"
    source = work / "hello.les"
    shutil.copy2(sdk / "examples/hello.les", source)
    output = work / "hello.exe"
    stdout, stderr = run(compiler, source, "--run", "-o", output, cwd=work)
    assert "Hello, Less! ✓" in stdout.decode("utf-8")
    assert not stderr, stderr
    data = output.read_bytes()
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe_offset:pe_offset + 6] == b"PE\0\0\x64\x86"
    _, stderr = run(compiler, source, "--backend", work / "missing-g++.exe", expected=1, cwd=work)
    assert b"backend" in stderr and b"--backend" in stderr, stderr

    runtime = work / "runtime only"
    shutil.copytree(sdk / "include", runtime / "include")
    runtime_compiler = Path(shutil.copy2(compiler, runtime))
    standalone = Path(shutil.copy2(sdk / "examples/standalone.lss", work))
    graph = work / "deps.json"
    run(runtime_compiler, standalone, "--emit-deps", graph, "--run", "-o", work / "standalone.exe", cwd=work)
    assert [m["name"] for m in json.loads(graph.read_text(encoding="utf-8"))["modules"]] == ["__root"]
    run(compiler, standalone, "-c", "-o", work / "standalone.obj", cwd=work)
    assert (work / "standalone.obj").read_bytes()[:2] == b"\x64\x86"
    run(compiler, "test", sdk / "examples/builtin_tests.les", "-o", work / "tests.exe", cwd=work)

    shutil.copy2(sdk / "examples/game.les", work)
    (work / "assets").mkdir()
    shutil.copy2(sdk / "examples/game-controls.txt", work / "assets/controls.txt")
    (work / "less.toml").write_text('''
[project]
entry = "game.les"
[build]
output = "build/game.exe"
[package]
assets = ["assets"]
output = "build/game.zip"
''', encoding="utf-8")
    env = dict(os.environ, PYTHONIOENCODING="cp1252:strict")
    stdout, _ = run(sys.executable, sdk / "tools/less.py", "package", "--compiler", compiler, cwd=work, env=env)
    assert str((work / "build/game.zip").resolve()) in stdout.decode("utf-8")
    packaged = work / "game package"
    with zipfile.ZipFile(work / "build/game.zip") as archive:
        assert "assets/controls.txt" in archive.namelist()
        archive.extractall(packaged)
    run(packaged / "game.exe", "--smoke", cwd=packaged)
    print("PASS unpacked SDK, standalone runtime, native object, tests and packaged game", flush=True)


def smoke_editor(sdk, vsix, work, code):
    repo = Path(__file__).resolve().parents[1]
    project = work / "workspace"
    project.mkdir(parents=True)
    source = 'import std.array;\nint main() { Array<int> items; items.push(7); return 0; }\n'
    (project / "main.les").write_text(source, encoding="utf-8")
    (project / "main.lss").write_text(source, encoding="utf-8")
    settings = project / ".vscode/settings.json"
    settings.parent.mkdir()
    settings.write_text(json.dumps({"lessLanguage.compilerPath": str(sdk / "lessc.exe")}), encoding="utf-8")

    profile = work / "profile"
    extensions = work / "extensions"
    driver = work / "host-driver"
    driver.mkdir()
    (driver / "package.json").write_text(
        '{"name":"less-release-test-driver","publisher":"less-test","version":"0.0.1","engines":{"vscode":"*"}}',
        encoding="utf-8")
    host_test = Path(shutil.copy2(repo / "editors/vscode-less/test/extension-host.cjs", driver))
    args = ["--user-data-dir", profile, "--extensions-dir", extensions]
    cli = code.parent / "resources/app/out/cli.js"
    if not cli.is_file():
        cli = next(code.parent.glob("*/resources/app/out/cli.js"))
    env = os.environ.copy()
    env.pop("VSCODE_DEV", None)
    run(code, cli, *args, "--install-extension", vsix, cwd=work, env=dict(env, ELECTRON_RUN_AS_NODE="1"))
    report_path = project / "host-result.json"
    log_path = work / "code.log"
    with log_path.open("wb") as log:
        process = subprocess.Popen(
            [code, *args, "--disable-workspace-trust", "--skip-welcome", "--skip-release-notes",
             f"--extensionDevelopmentPath={driver}", f"--extensionTestsPath={host_test}", project],
            cwd=work, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 90
            while not report_path.is_file() and process.poll() is None and time.monotonic() < deadline:
                time.sleep(0.25)
            if not report_path.is_file():
                raise RuntimeError(log_path.read_text(encoding="utf-8", errors="replace")[-4000:])
            report = json.loads(report_path.read_text(encoding="utf-8"))
        finally:
            try:
                process.wait(timeout=8)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=8)
    assert report["ok"] and Path(report["extensionPath"]).is_relative_to(extensions), report
    print(f"PASS VSIX installed in a clean VS Code profile ({len(report['checks'])} checks)", flush=True)


def smoke_projects(sdk, work):
    projects = sdk / "examples/sdk_projects"
    work.mkdir()
    tool = [sys.executable, sdk / "tools/less.py"]
    for name, arguments, expected in (
        ("log_summary", ["8,-3,5"], b"sum=10"),
        ("dispatch_board", [], b"courier=17"),
    ):
        project = work / name
        shutil.copytree(projects / name, project)
        stdout, _ = run(*tool, "test", cwd=project)
        assert b"tests passed" in stdout, stdout
        stdout, _ = run(*tool, "run", "--", *arguments, cwd=project)
        assert expected in stdout.splitlines(), stdout
        if name == "log_summary":
            run(*tool, "run", "--", "8,broken", cwd=project, expected=3)
        print(f"PASS installed SDK project {name}", flush=True)

    game = work / "pulse_courier"
    shutil.copytree(projects / "pulse_courier", game)
    compiler = sdk / "lessc.exe"
    stdout, _ = run(compiler, "test", game / "tests.les", "-I", work,
                    "-o", game / "tests.exe", cwd=game)
    assert b"tests passed" in stdout, stdout
    run(compiler, game / "main.les", "-I", work, "-o", game / "pulse-courier.exe", cwd=game)
    run(game / "pulse-courier.exe", "--smoke", cwd=game)
    print("PASS installed SDK project pulse_courier", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--vsix", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--tag")
    parser.add_argument("--code", type=Path, help="Also smoke test with this installed VS Code executable")
    args = parser.parse_args()
    build = args.build.resolve()
    version = (build / "less-version.txt").read_text(encoding="utf-8").strip()
    if args.tag and args.tag != f"v{version}":
        parser.error(f"tag {args.tag} differs from compiler version v{version}")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="Less release ", ignore_cleanup_errors=True) as temporary:
        staging = Path(temporary)
        install = staging / "install"
        run("cmake", "--install", build, "--prefix", install, "--config", "Release")
        archive = staging / f"less-sdk-{version}-windows-x64.zip"
        write_zip(install, archive)
        sdk = staging / "unpacked SDK Кириллица"
        with zipfile.ZipFile(archive) as package:
            package.extractall(sdk)
        smoke(sdk, staging / "project Юникод 🚀 & spaces", version)
        smoke_projects(sdk, staging / "independent projects Пространство")

        with zipfile.ZipFile(args.vsix) as package:
            manifest = json.loads(package.read("extension/package.json"))
            assert manifest["name"] == "less-language-tools"
            for path in (sdk / "library/std").rglob("*"):
                if path.is_file():
                    assert package.read("extension/stdlib/" + path.relative_to(sdk / "library").as_posix()) == path.read_bytes(), path
        if args.code:
            smoke_editor(sdk, args.vsix.resolve(), staging / "VS Code smoke", args.code.resolve())
        assets = [archive.name, f"less-language-tools-{manifest['version']}.vsix"]
        shutil.copy2(archive, output / assets[0])
        shutil.copy2(args.vsix, output / assets[1])
        checksums = "".join(f"{hashlib.sha256((output / name).read_bytes()).hexdigest()}  {name}\n"
                            for name in assets)
        (output / "SHA256SUMS.txt").write_text(checksums, encoding="utf-8", newline="\n")
        print(f"PASS matching VSIX and SDK sources. Release assets ready in {output}", flush=True)


if __name__ == "__main__":
    main()
