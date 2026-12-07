"""Compare equivalent Less and C++ kernels with the same GCC toolchain."""

import argparse
import json
import math
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    return subprocess.run(
        [str(arg) for arg in args], check=True, capture_output=True, text=True,
        encoding="utf-8", errors="replace", timeout=180,
    ).stdout


def timed_build(command):
    start = time.perf_counter()
    run(*command)
    return time.perf_counter() - start


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/lessc.exe")
    parser.add_argument("--backend", default="g++")
    parser.add_argument("--runs", type=int, default=7)
    parser.add_argument("--rebuilds", type=int, default=0, help="measure this many warm Less object-cache hits")
    parser.add_argument("--output", type=Path, default=ROOT / "build/benchmark.json")
    args = parser.parse_args()
    if args.runs < 3:
        parser.error("--runs must be at least 3")
    if args.rebuilds < 0:
        parser.error("--rebuilds must be nonnegative")
    backend = shutil.which(args.backend)
    if not backend:
        parser.error(f"backend not found: {args.backend}")
    common = ["-O2", "-fwrapv", "-fno-exceptions", "-fno-rtti"]
    if os.name == "nt":
        common.append("-static")

    report = {
        "host": platform.platform(),
        "cpu": os.environ.get("PROCESSOR_IDENTIFIER") or platform.processor(),
        "less": run(args.compiler.resolve(), "--version").strip(),
        "backend": run(backend, "--version").splitlines()[0],
        "flags": common,
        "runs": args.runs,
        "build": {},
        "workloads": {},
    }
    with tempfile.TemporaryDirectory(prefix="less benchmark ") as directory:
        folder = Path(directory)
        binaries = {name: folder / f"{name}.exe" for name in ("less", "cpp")}
        commands = {
            "less": [args.compiler.resolve(), ROOT / "benchmarks/kernels.les",
                     "--backend", backend, "-O2", "-I", ROOT / "library", "-o", binaries["less"]],
            "cpp": [backend, "-std=c++20", *common, ROOT / "benchmarks/kernels.cpp",
                    "-o", binaries["cpp"]],
        }
        for name, command in commands.items():
            seconds = timed_build(command)
            report["build"][name] = {"seconds": seconds, "bytes": binaries[name].stat().st_size}

        for workload in ("scalar", "grid", "text"):
            samples = {name: [] for name in binaries}
            checksums = set()
            for index in range(args.runs + 1):
                order = list(binaries) if index % 2 == 0 else reversed(binaries)
                for name in order:
                    checksum, elapsed = run(binaries[name], workload).splitlines()
                    checksums.add(int(checksum))
                    seconds = float(elapsed)
                    if not math.isfinite(seconds) or seconds <= 0:
                        raise ValueError(f"invalid timing from {name}: {elapsed}")
                    if index:
                        samples[name].append(seconds)
            if len(checksums) != 1:
                raise ValueError(f"{workload} checksum mismatch: {checksums}")
            medians = {name: statistics.median(values) for name, values in samples.items()}
            report["workloads"][workload] = {
                "checksum": checksums.pop(),
                "seconds": samples,
                "medianSeconds": medians,
                "lessToCpp": medians["less"] / medians["cpp"],
            }
        if args.rebuilds:
            incremental = [*commands["less"], "--incremental"]
            start = time.perf_counter()
            priming = run(*incremental)
            cold = time.perf_counter() - start
            if "Compiled native object" not in priming:
                raise ValueError("expected a clean object-cache build")
            warm = []
            for _ in range(args.rebuilds):
                start = time.perf_counter()
                rebuild = run(*incremental)
                warm.append(time.perf_counter() - start)
                if "Reused native object" not in rebuild:
                    raise ValueError("expected a warm object-cache hit")
            report["build"]["lessIncremental"] = {
                "coldSeconds": cold,
                "warmSeconds": warm,
                "warmMedianSeconds": statistics.median(warm),
            }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.stderr or str(error)) from error
