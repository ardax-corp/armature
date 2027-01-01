#!/usr/bin/env bash
# Linux host. Compare whole objects from fresh processes at each thread budget.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
python3 - "$@" <<'PY'
import argparse
import os
from pathlib import Path
import resource
from statistics import median
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(prog="scripts/bench-parallel.sh",
    description="Compare serial graph emission with 1, 2 and 4 total compilation threads.")
parser.add_argument("--target", default="x86_64")
parser.add_argument("--workload", choices=["small", "mixed", "large"],
                    help="default: all three. Mixed contains one large graph per four functions")
parser.add_argument("--scalar", action="store_true",
                    help="compare serial and worker scalar passes at 1, 2 and 4 threads")
parser.add_argument("--cache", action="store_true",
                    help="compare cold and warm file caches before and after scalar passes")
parser.add_argument("--slots", action="store_true",
                    help="add private stack fields and enable slot promotion (implies --scalar)")
parser.add_argument("--schedule", action="store_true",
                    help="schedule blocks after scalar passes (implies --scalar)")
parser.add_argument("--functions", type=int, default=512)
parser.add_argument("--repeat", type=int, default=3)
parser.add_argument("--no-unwind", action="store_true", help="omit optional unwind tables")
parser.add_argument("--no-build", action="store_true", help="reuse target/bench-parallel")
args = parser.parse_args()
scalar = args.scalar or args.slots or args.schedule or args.cache
if min(args.functions, args.repeat) < 1:
    parser.error("functions and repeat must be positive")
if not Path("/proc/self/status").exists():
    parser.error("peak RSS measurement requires Linux /proc")
binary = "target/bench-parallel"
if not args.no_build:
    coil = os.environ.get("COIL", "coil")
    print(subprocess.check_output([coil, "targets"], text=True).splitlines()[0], flush=True)
    subprocess.run([coil, "package", "--release", "--auto-par", "off", "--fold-calls", "off",
                    "--allow-read", "--allow-write", "--root", "src", "--root", "testing", "--root",
                    os.environ.get("COIL_STDLIB", "../coil-stdlib/src"),
                    "benchmarks/parallel.coil", "-o", binary], check=True)

def cpu():
    r = resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime + r.ru_stime

def run(case, workers, placement, path, state=""):
    command = [binary, args.target, case, str(args.functions), str(workers),
               str(int(not args.no_unwind)), path]
    if scalar:
        command.extend([placement, str(int(args.slots)), str(int(args.schedule))])
    if state:
        command.append(path.parent / "store")
    before = cpu()
    start = time.perf_counter()
    result = subprocess.run(command, check=True, stdout=subprocess.PIPE, text=True)
    wall = time.perf_counter() - start
    used = cpu() - before
    lines = result.stdout.splitlines()
    if state:
        counts = tuple(map(int, lines.pop(1).split()))
        expected = (0, args.functions, 0) if state == "cold" else (args.functions, 0, 0)
        if counts != expected:
            raise SystemExit(f"{case} {placement} {state}: hits/misses/write failures "
                             f"{counts}, expected {expected}")
    elapsed, rss = lines
    key, kib, unit = rss.split()
    if key != "VmHWM:" or unit != "kB":
        raise ValueError(rss)
    return int(elapsed) / 1e6, wall * 1000, used * 1000, int(kib)

def measure(case, directory):
    budgets = ([(n, mode) for n in (1, 2, 4) for mode in ("serial", "worker")]
               if scalar else [(n, "raw") for n in (0, 1, 2, 4)])
    states = ("cold", "warm") if args.cache else ("",)
    samples = {(n, mode, state): [] for n, mode in budgets for state in states}
    reference = None
    if args.cache:
        path = directory / "reference.o"
        run(case, 1, "serial", path)
        reference = path.read_bytes()
        path.unlink()
    for i in range(args.repeat):
        # Rotate order to distribute warm-cache and scheduling effects.
        shift = i % len(budgets)
        for n, placement in budgets[shift:] + budgets[:shift]:
            # Each pair starts with an empty directory. A fresh process
            # reopens the same store immediately for the warm build.
            with tempfile.TemporaryDirectory(dir=directory) as trial:
                path = Path(trial) / "output.o"
                for state in states:
                    sample = run(case, n, placement, path, state)
                    samples[n, placement, state].append(sample)
                    data = path.read_bytes()
                    path.unlink()
                    if not data:
                        raise SystemExit("empty object")
                    if reference is None:
                        reference = data
                    elif data != reference:
                        raise SystemExit(f"{case}, {placement} {state}, threads={n}, "
                                         f"trial={i+1}: bytes differ from serial")
    for (n, placement, state), trials in samples.items():
        elapsed, wall, used, rss = map(median, zip(*trials))
        label = f"{case:7} {placement:6}" if scalar else f"{case:7}"
        if state:
            label += f" {state:5}"
        print(f"{label} {n:7} {elapsed:10.2f} {wall:9.2f} {used:9.2f} "
              f"{rss:12.1f} {len(reference):12}", flush=True)

mode = f"scalar passes, slots={args.slots}, schedule={args.schedule}" if scalar else "0=serial graph"
print(f"{args.target}, {args.functions} functions, optional unwind={not args.no_unwind}, "
      f"medians of {args.repeat} runs, {mode}")
if args.cache:
    print(f"Cold: {args.functions} misses. Warm: {args.functions} hits. Timings include cache I/O.")
print("define_ms excludes graph generation, object finishing and output. Wall/CPU/RSS cover the process.")
label = "case    passes" if scalar else "case   "
if args.cache:
    label += " cache"
print(f"{label} threads  define_ms   wall_ms    cpu_ms peak_RSS_KiB object_bytes")
with tempfile.TemporaryDirectory(dir="target") as tmp:
    for case in [args.workload] if args.workload else ["small", "mixed", "large"]:
        measure(case, Path(tmp))
PY
