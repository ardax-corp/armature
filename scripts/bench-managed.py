#!/usr/bin/env python3
"""Linux x86-64. Build the typed adapter with scripts/build-library.sh first."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
from statistics import median
import subprocess
import tempfile

os.chdir(Path(__file__).resolve().parents[1])
parser = argparse.ArgumentParser(
    description="Compare generated unique and shared vector updates with typed flags 0 and 1.")
parser.add_argument("--coil-runtime", action="store_true",
                    help="use the Coil shared-library Vec implementation and public allocator hooks")
parser.add_argument("--iterations", type=int, help="updates per process")
parser.add_argument("--repeat", type=int, default=5)
parser.add_argument("--warmups", type=int, default=1)
parser.add_argument("--json", type=Path, help="write metadata and individual samples")
args = parser.parse_args()
if args.iterations is None:
    args.iterations = 10000 if args.coil_runtime else 200000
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
report = dict(coil_runtime=args.coil_runtime, target="x86_64-linux", revision=output("git", "rev-parse", "HEAD"),
              dirty=bool(output("git", "status", "--porcelain")),
              adapter_sha256=sha(library), cc=output("cc", "--version").splitlines()[0],
              cc_flags=flags, warmups=args.warmups, repeat=args.repeat, iterations=args.iterations,
              validation_calls_per_process=128, measurements={})
rows = report["measurements"]
with tempfile.TemporaryDirectory(dir="target") as tmp:
    work = Path(tmp)
    emit = work / "emit"
    defines = ["-DEMIT_MANAGED"]
    harness = ["benchmarks/managed.c"]
    if args.coil_runtime:
        defines.append("-DCOIL_VALUES")
        coil = os.getenv("COIL") or (".tools/coil" if Path(".tools/coil").exists() else "coil")
        package = ["--root", os.getenv("COIL_STDLIB", "../coil-stdlib/src"),
                   "--emit", "shared", "--release", "--fold-calls", "off"]
        values = work / "libruntime_values.so"
        subprocess.run([coil, "package", *package, "benchmarks/runtime_values.coil",
                        "-o", values], check=True)
        report.update(coil=output(coil, "--version"), coil_sha256=sha(Path(shutil.which(coil))),
                      package_flags=package, values_sha256=sha(values),
                      internal_retains=None, internal_copies=None)
        harness = ["benchmarks/runtime_values.c", "-I" + str(work), "-L" + str(work),
                   "-lruntime_values", "-Wl,-rpath,$ORIGIN"]
    subprocess.run(["cc", *flags, *defines, "-Itarget", "-Iinterface",
                    "benchmarks/managed.c", "-Ltarget", "-larmature", "-Wl,-rpath,$ORIGIN/..",
                    "-o", emit], check=True)
    for trial in range(args.warmups + args.repeat):
        observed = set()
        for opt in ([0, 1] if trial % 2 == 0 else [1, 0]):
            obj, run = work / f"{opt}.o", work / f"run{opt}"
            compiler = json.loads(output(emit, str(opt), obj))
            if not trial:
                subprocess.run(["cc", *flags, obj, *harness, "-o", run], check=True)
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
                # The runtime trial also reads the pre-append snapshot.
                extra = 136 * args.iterations if args.coil_runtime and case == "shared" else 0
                observed.add(sample["sum"] - extra)
                if args.coil_runtime:
                    sample["extra_peak_bytes"] = sample["buffer_peak_bytes"] - sample["buffer_baseline_bytes"]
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
if args.coil_runtime:
    print("flags  case     run_ns     MAD   run_RSS  snapshots releases buffer_allocs resizes frees bytes peak_delta_B")
    counters = ("snapshots", "releases", "buffer_allocs", "buffer_resizes", "buffer_frees", "requested_bytes")
else:
    print("flags  case     run_ns     MAD   run_RSS  retain release copy alloc bytes free")
    counters = ("retains", "releases", "copies", "alloc_calls", "requested_bytes", "free_calls")
for opt, r in rows.items():
    for case in modes:
        mid, mad = stats(r[case], "runtime_ns", args.iterations)
        rss, _ = stats(r[case], "peak_rss_kib")
        counts = [stats(r[case], key, args.iterations)[0] for key in counters]
        if args.coil_runtime:
            counts.append(stats(r[case], "extra_peak_bytes")[0])
        print(f"{opt:5}  {case:6} {mid:8.2f} {mad:7.2f} {rss:9.0f} "
              + " ".join(f"{count:6.3f}" for count in counts))
if args.json:
    args.json.write_text(json.dumps(report, indent=2) + "\n")
