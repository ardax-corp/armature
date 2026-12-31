#!/usr/bin/env python3
"""Check Coil's spectral norm and time the two generated matrix loops."""
import argparse
import os
from pathlib import Path
import platform
import statistics
import subprocess
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rounds", type=int, default=15)
    parser.add_argument("--baseline-object", type=Path,
                        help="also link a previous times_a,times_at object with the same harness")
    args = parser.parse_args()
    arch = platform.machine()
    if platform.system() != "Linux" or arch not in ("x86_64", "aarch64", "riscv64"):
        parser.error("requires a supported 64-bit Linux host")
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    baseline = args.baseline_object.resolve() if args.baseline_object else None
    os.chdir(Path(__file__).resolve().parents[1])
    source = Path(os.getenv("COIL_LANG", "../coil-lang")) / "examples/perf/nbody.coil"
    stdlib = os.getenv("COIL_STDLIB", "../coil-stdlib/src")
    if not source.is_file():
        parser.error("set COIL_LANG to the Coil checkout containing examples/perf/nbody.coil")
    work = Path("target/spectral")
    work.mkdir(parents=True, exist_ok=True)
    flags = ["--root", stdlib, "--auto-par", "off"]
    expected = subprocess.check_output(["coil", "--engine", "native", *flags, source]).strip()
    archive, obj = work / "norm.ccoil", work / "norm.o"
    subprocess.run(["coil", "compile", *flags, source, "-o", archive], check=True)
    with (work / "sites").open("w") as sites:
        subprocess.run(["scripts/archive-object.sh", archive, "times_a,times_at", arch, obj,
                        "--coil-unwind", "report_panic", "--optimize"], stderr=sites, check=True)

    def link(name, path):
        exe = work / name
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "benchmarks/spectral.c", path, "-lm", "-o", exe], check=True)
        return exe

    current = link("current", obj)
    commands = {"view": [current], "scalar": [current, "--scalar"]}
    if baseline:
        commands["baseline"] = [link("baseline", baseline)]
    if hasattr(os, "sched_getaffinity"):
        os.sched_setaffinity(0, {min(os.sched_getaffinity(0))})
    samples = {key: [] for key in commands}
    for i in range(args.rounds + 1):
        for key in reversed(list(commands)) if i % 2 else commands:
            start = time.perf_counter_ns()
            result = subprocess.check_output(commands[key]).strip()
            elapsed = time.perf_counter_ns() - start
            if result != expected:
                raise SystemExit(f"{key} produced {result!r}, expected {expected!r}")
            if i:
                samples[key].append(elapsed / 1e6)
    print(f"Coil and all harness runs returned {expected.decode()}")
    for key, times in samples.items():
        print(f"{key} median {statistics.median(times):.3f} ms over {len(times)} runs")


if __name__ == "__main__":
    main()
