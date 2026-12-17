"""Compile and run the examples embedded in the Learn Less chapters."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
EXAMPLE = re.compile(r"^<!-- course-example: ([^\n]+) -->\n```less\n(.*?)^```$", re.MULTILINE | re.DOTALL)


def run(command, directory, content=None):
    result = subprocess.run(
        command, cwd=directory, input=content, capture_output=True,
        encoding="utf-8", errors="replace", timeout=90,
    )
    if result.returncode:
        raise SystemExit(f"{command[0]} returned {result.returncode}\n{result.stdout}{result.stderr}")
    return result.stdout


def check_chapter(chapter, directory, compiler, include, release):
    text = chapter.read_text(encoding="utf-8")
    blocks = EXAMPLE.findall(text)
    if len(blocks) != len(re.findall(r"^```less$", text, re.MULTILINE)):
        raise SystemExit(f"{chapter.name}: every Less code block needs a course-example comment")
    examples = []
    for metadata, code in blocks:
        example = json.loads(metadata)
        if release and example.get("development"):
            continue
        name = example["file"]
        if not re.fullmatch(r"[\w.-]+\.(?:les|lss|less)", name):
            raise SystemExit(f"{chapter.name}: expected a Less filename without a directory")
        source = directory / name
        if source.exists():
            raise SystemExit(f"{chapter.name}: duplicate example {name}")
        source.write_text(code, encoding="utf-8")
        examples.append((example, source))

    for example, source in examples:
        mode = example.get("mode", "run")
        if mode == "module":
            continue
        if mode not in {"run", "test"}:
            raise SystemExit(f"{chapter.name}: unknown example mode {mode}")
        print(f"Checking {chapter.name}: {source.name}", flush=True)
        target = source.with_suffix(".exe")
        if mode == "test":
            run([compiler, "test", source, *include, "-o", target], directory)
        else:
            run([compiler, source, *include, "-o", target], directory)
            output = run([target], directory, example.get("stdin"))
            if output.rstrip("\n") != example["stdout"]:
                raise SystemExit(f"{source.name}: expected {example['stdout']!r}, got {output!r}")
    return sum(example.get("mode") != "module" for example, _ in examples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build" / "lessc.exe")
    parser.add_argument("--release", action="store_true", help="Use an SDK and skip development examples")
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    if not compiler.is_file():
        parser.error(f"compiler not found: {compiler}")
    include = [] if args.release else ["-I", ROOT / "library"]
    total = 0
    with tempfile.TemporaryDirectory(prefix="less course ") as temporary:
        for chapter in sorted((ROOT / "docs" / "learn").glob("*.md")):
            directory = Path(temporary) / chapter.stem
            directory.mkdir()
            total += check_chapter(chapter, directory, compiler, include, args.release)
    if not total:
        raise SystemExit("No course examples were checked")
    print(f"Passed {total} course examples.")


if __name__ == "__main__":
    main()
