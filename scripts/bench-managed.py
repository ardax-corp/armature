#!/usr/bin/env python3
"""Linux x86-64. Build the typed adapter with scripts/build-library.sh first."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
from statistics import median
import subprocess
import tempfile

os.chdir(Path(__file__).resolve().parents[1])
parser = argparse.ArgumentParser(
    description="Compare generated unique and shared vector updates with typed flags 0 and 1.")
parser.add_argument("--iterations", type=int, default=200000, help="updates per process")
parser.add_argument("--repeat", type=int, default=5)
parser.add_argument("--warmups", type=int, default=1)
parser.add_argument("--json", type=Path, help="write metadata and individual samples")
args = parser.parse_args()
if not 1 <= args.iterations <= 10**9 or args.repeat < 1 or args.warmups < 0:
    parser.error("expected 1..10^9 iterations, positive repeat and nonnegative warmups")
if platform.system() != "Linux" or platform.machine() != "x86_64":
    parser.error("requires Linux x86-64")
library = Path("target/libarmature.so")
if not library.exists() or not Path("target/armature.h").exists():
    parser.error("run scripts/build-library.sh first (rebuild after compiler changes)")

def output(*command):
    return subprocess.check_output(command, text=True).strip()

def sha(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
        return h.hexdigest()

def stats(samples, key, divisor=1):
    values = [s[key] / divisor for s in samples]
    mid = median(values)
    return mid, median(abs(x - mid) for x in values)

flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror"]
modes = ("unique", "shared")
report = dict(target="x86_64-linux", revision=output("git", "rev-parse", "HEAD"),
              dirty=bool(output("git", "status", "--porcelain")),
              adapter_sha256=sha(library), cc=output("cc", "--version").splitlines()[0],
              cc_flags=flags, warmups=args.warmups, repeat=args.repeat, iterations=args.iterations,
              validation_calls_per_process=128, measurements={})
rows = report["measurements"]
with tempfile.TemporaryDirectory(dir="target") as tmp:
    work = Path(tmp)
    emit = work / "emit"
    subprocess.run(["cc", *flags, "-DEMIT_MANAGED", "-Itarget", "-Iadapters",
                    "benchmarks/managed.c", "-Ltarget", "-larmature", "-Wl,-rpath,$ORIGIN/..",
                    "-o", emit], check=True)
    for trial in range(args.warmups + args.repeat):
        observed = set()
        for opt in ([0, 1] if trial % 2 == 0 else [1, 0]):
            obj, run = work / f"{opt}.o", work / f"run{opt}"
            compiler = json.loads(output(emit, str(opt), obj))
            if not trial:
                subprocess.run(["cc", *flags, "benchmarks/managed.c", obj, "-o", run], check=True)
                sizes = {name: int(size, 16) for _, size, kind, name in
                         (line.split() for line in output("nm", "-S", "--defined-only", obj).splitlines())
                         if kind == "T"}
                rows[opt] = dict(flags=opt, code_bytes=sum(sizes.values()), symbols=sizes,
                                 object_sha256=sha(obj), compiler=[], unique=[], shared=[])
            r = rows[opt]
            if sha(obj) != r["object_sha256"]:
                raise SystemExit(f"unstable output for flags {opt}")
            if trial >= args.warmups:
                r["compiler"].append(compiler)
            for case in (modes if trial % 2 == 0 else reversed(modes)):
                sample = json.loads(output(run, case, str(args.iterations)))
                observed.add(sample["sum"])
                if trial >= args.warmups:
                    r[case].append(sample)
        if len(observed) != 1:
            raise SystemExit("unique/shared or optimization result mismatch")

print(f"Linux x86-64, {args.iterations} updates, {args.warmups} warmups, "
      f"{args.repeat} samples, median and MAD. RSS in KiB covers each process.")
print("Object bytes identical:", rows[0]["object_sha256"] == rows[1]["object_sha256"])
print("flags   compile_us     MAD  compiler_RSS   code_B")
for opt, r in rows.items():
    mid, mad = stats(r["compiler"], "compiler_ns", 1000)
    rss, _ = stats(r["compiler"], "compiler_peak_kib")
    print(f"{opt:5} {mid:12.1f} {mad:7.1f} {rss:13.0f} {r['code_bytes']:8}")
print("Per update including vector creation and final release. Counts cover benchmark hooks.")
print("flags  case     run_ns     MAD   run_RSS  retain release copy alloc bytes free")
for opt, r in rows.items():
    for case in modes:
        mid, mad = stats(r[case], "runtime_ns", args.iterations)
        rss, _ = stats(r[case], "peak_rss_kib")
        counts = [r[case][0][key] // args.iterations for key in
                  ("retains", "releases", "copies", "alloc_calls", "requested_bytes", "free_calls")]
        print(f"{opt:5}  {case:6} {mid:8.2f} {mad:7.2f} {rss:9.0f} "
              + " ".join(f"{count:5}" for count in counts))
if args.json:
    args.json.write_text(json.dumps(report, indent=2) + "\n")
