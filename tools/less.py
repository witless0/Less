"""Build, run, test and package a Less project from less.toml."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib
import zipfile


def project_path(root, name):
    path = Path(name)
    return path if path.is_absolute() else root / path


def find_compiler(root, override):
    if override:
        candidate = project_path(root, override)
        if candidate.is_file():
            return candidate.resolve()
        if Path(override).name == override and shutil.which(override):
            return shutil.which(override)
        raise ValueError(f"compiler not found: {override}")
    executable = "lessc.exe" if os.name == "nt" else "lessc"
    for directory in (root / "build", Path(__file__).resolve().parent.parent):
        if (directory / executable).is_file():
            return directory / executable
    if compiler := shutil.which(executable):
        return compiler
    raise ValueError("lessc not found; set build.compiler or pass --compiler")


def filenames(table, key):
    items = table.get(key, [])
    if not isinstance(items, list) or not all(isinstance(item, str) and item for item in items):
        raise ValueError(f"{key} must be an array of file or directory names")
    return items


def source_locks(root, dependencies):
    if not isinstance(dependencies, dict):
        raise ValueError("dependencies must be a table of local directory names")
    entries = {}
    roots = []
    for name, directory in sorted(dependencies.items()):
        if not isinstance(directory, str) or not directory:
            raise ValueError(f"dependency {name!r} must name a local source directory")
        source_root = project_path(root, directory).resolve()
        if not source_root.is_dir():
            raise ValueError(f"dependency directory does not exist: {source_root}")
        digest = hashlib.sha256()
        sources = sorted((item for item in source_root.rglob("*")
                          if item.suffix in {".les", ".lss", ".less"} and item.is_file()),
                         key=lambda item: item.relative_to(source_root).as_posix())
        if not sources:
            raise ValueError(f"dependency contains no Less sources: {source_root}")
        for item in sources:
            if not item.resolve().is_relative_to(source_root):
                raise ValueError(f"dependency source escapes its directory: {item}")
            with item.open("rb") as stream:
                fingerprint = hashlib.file_digest(stream, "sha256").digest()
            digest.update(item.relative_to(source_root).as_posix().encode("utf-8") + b"\0" + fingerprint)
        entries[name] = {"path": directory, "sha256": digest.hexdigest()}
        roots.append(source_root)
    return {"version": 1, "dependencies": entries}, roots


def write_lock(destination, data):
    with tempfile.NamedTemporaryFile(dir=destination.parent, mode="w", encoding="utf-8",
                                     suffix=".tmp", delete=False) as stream:
        candidate = Path(stream.name)
    try:
        candidate.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        candidate.replace(destination)
    finally:
        candidate.unlink(missing_ok=True)


def package_files(root, manifest, executable):
    files = {executable.name: executable}
    for pattern in filenames(manifest, "assets"):
        path = project_path(root, pattern)
        if not path.exists():
            raise ValueError(f"asset does not exist: {pattern}")
        paths = sorted(path.rglob("*")) if path.is_dir() else [path]
        for item in paths:
            if not item.is_file():
                continue
            resolved = item.resolve()
            if not resolved.is_relative_to(root):
                raise ValueError(f"asset resolves outside the project: {item}")
            name = resolved.relative_to(root).as_posix()
            if files.setdefault(name, resolved) != resolved:
                raise ValueError(f"duplicate archive path: {name}")
    return files


def write_package(destination, files):
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=destination.parent, suffix=".tmp", delete=False) as stream:
        candidate = Path(stream.name)
    try:
        with zipfile.ZipFile(candidate, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for name, source in sorted(files.items()):
                entry = zipfile.ZipInfo(name)
                entry.compress_type = zipfile.ZIP_DEFLATED
                if os.name != "nt":
                    entry.create_system = 3
                    entry.external_attr = source.stat().st_mode << 16
                with source.open("rb") as src, archive.open(entry, "w") as dst:
                    shutil.copyfileobj(src, dst)
        candidate.replace(destination)
    finally:
        candidate.unlink(missing_ok=True)


def main():
    if sys.platform == "win32":
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
        sys.stderr.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("build", "run", "test", "package", "lock"))
    parser.add_argument("--project", type=Path, default=Path("less.toml"))
    parser.add_argument("--compiler")
    arguments = sys.argv[1:]
    program = []
    if "--" in arguments:
        split = arguments.index("--")
        program, arguments = arguments[split + 1:], arguments[:split]
    options = parser.parse_args(arguments)
    if program and options.action != "run":
        parser.error("arguments after -- require the run command")
    try:
        manifest = options.project.resolve()
        root = manifest.parent
        with manifest.open("rb") as stream:
            config = tomllib.load(stream)
        lock_path = manifest.with_suffix(".lock")
        if lock_path == manifest:
            raise ValueError("manifest must have a different name from its lock file")
        lock, dependency_roots = source_locks(root, config.get("dependencies", {}))
        if options.action == "lock":
            write_lock(lock_path, lock)
            print(f"Locked {lock_path}")
            return 0
        if dependency_roots or lock_path.exists():
            if not lock_path.is_file() or json.loads(lock_path.read_text(encoding="utf-8")) != lock:
                raise ValueError("local dependencies differ from the lock file; run the lock command")
        project = config["project"]
        build = config.get("build", {})
        entry = project_path(root, project["entry"]).resolve()
        if not entry.is_file():
            raise ValueError(f"entry file does not exist: {entry}")
        default_output = f"build/{entry.stem}.exe"
        executable = project_path(root, build.get("output", default_output)).resolve()
        if options.action == "test":
            executable = executable.with_name(executable.stem + "_tests.exe")
        if executable == manifest or executable.with_suffix(".deps.json") == manifest:
            raise ValueError("build output must not overwrite the manifest")
        compiler = find_compiler(root, options.compiler or build.get("compiler"))
        optimization = build.get("optimization", "2")
        if str(optimization) not in ("0", "1", "2", "3", "s"):
            raise ValueError("build.optimization must be 0, 1, 2, 3 or 's'")
        compile_flags = ["-O" + str(optimization)]
        includes = [project_path(root, directory) for directory in filenames(build, "include")]
        for directory in [*includes, *dependency_roots]:
            compile_flags.extend(("-I", str(directory)))
        if backend := build.get("backend"):
            compile_flags.extend(("--backend", backend))
        command = [str(compiler), str(entry), "-o", str(executable), *compile_flags]
        for library in filenames(build, "link"):
            command.extend(("--link", str(project_path(root, library))))
        for index, unit in enumerate(filenames(build, "units")):
            unit_path = project_path(root, unit).resolve()
            if unit_path == entry:
                raise ValueError("project entry cannot also be in build.units")
            obj = executable.parent / (executable.name + ".units") / f"{index}.obj"
            unit_command = [str(compiler), str(unit_path), "-c", "-o", str(obj), *compile_flags]
            if build.get("incremental", True):
                unit_command.append("--incremental")
            compiled = subprocess.run(unit_command, cwd=root)
            if compiled.returncode:
                return compiled.returncode
            command.extend(("--link", str(obj)))
        if options.action == "test":
            command.append("--test")
        else:
            if build.get("incremental", True):
                command.append("--incremental")
            command.extend(("--emit-deps", str(executable.with_suffix(".deps.json"))))
        if options.action == "run":
            command.extend(("--run", "--", *program))
        result = subprocess.run(command, cwd=root)
        if result.returncode != 0 or options.action != "package":
            return result.returncode
        packaging = config.get("package", {})
        destination = project_path(root, packaging.get("output", f"build/{entry.stem}.zip")).resolve()
        files = package_files(root, packaging, executable)
        if destination == manifest or destination == entry or destination in files.values():
            raise ValueError("archive path must differ from its inputs")
        write_package(destination, files)
        print(f"Packaged {destination}")
        return 0
    except (KeyError, OSError, TypeError, ValueError) as error:
        parser.exit(1, f"less: {error}\n")


if __name__ == "__main__":
    sys.exit(main())
