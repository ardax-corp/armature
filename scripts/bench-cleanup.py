#!/usr/bin/env python3
"""Run the typed guard and unwind fixture after scripts/build-library.sh."""
import argparse
import hashlib
import json
import os
import platform
from pathlib import Path
import statistics
import subprocess
import tempfile


def capture(*args):
    return subprocess.check_output(args, text=True).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iterations", type=int, default=10000)
    parser.add_argument("--repeat", type=int, default=5)
    parser.add_argument("--output", type=Path, default=Path("target/cleanup.json"))
    args = parser.parse_args()
    if not 1 <= args.iterations <= 10**9 or args.repeat < 1:
        parser.error("use 1 to 10^9 iterations and at least one repeat")
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("requires Linux x86-64")
    os.chdir(Path(__file__).resolve().parents[1])
    lib = Path(os.getenv("ARMATURE_LIBRARY_DIR", "target")).resolve()
    library = lib / "libarmature.so"
    if not library.exists():
        parser.error("run scripts/build-library.sh first")
    flags = ["-O2", "-Wall", "-Wextra", "-Werror"]
    link = ["-std=c++17", *flags, "-fomit-frame-pointer", "-fasynchronous-unwind-tables", "-Wl,-z,text"]
    modes = {"plain": 2, "optimized": 3}
    data = dict(target="x86_64-linux", revision=capture("git", "rev-parse", "HEAD"),
                dirty=bool(capture("git", "status", "--porcelain")),
                library_sha256=hashlib.sha256(library.read_bytes()).hexdigest(),
                cxx=capture("c++", "--version").splitlines()[0], link=link, modes=modes,
                iterations=args.iterations, warmup_calls=100, repeat=args.repeat, results={})
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        work = Path(tmp)
        host = work / "producer"
        subprocess.run(["cc", "-std=c11", *flags, "-I" + str(lib), "-Iinterface",
                        "tests/typed_guard_cleanup.c", "-L" + str(lib), "-larmature",
                        "-Wl,-rpath," + str(lib), "-o", host], check=True)
        for mode, bits in modes.items():
            obj = work / (mode + ".o")
            obj.write_bytes(subprocess.check_output([host, "x86_64", str(bits)]))
            subprocess.run(["c++", *link, "benchmarks/cleanup.cpp", obj, "-o", work / mode], check=True)
            sizes = {f[-1]: int(f[1], 16) for line in capture("nm", "-S", obj).splitlines()
                     if len(f := line.split()) == 4 and f[2] == "T"}
            data["results"][mode] = dict(guard_add_bytes=sizes["guard_add"])
        for path in ("success", "guard", "observer"):
            for mode in modes:
                data["results"][mode][path] = dict(samples=[])
            for trial in range(args.repeat):
                for mode in (modes if trial % 2 == 0 else reversed(modes)):
                    row = data["results"][mode][path]
                    ns, acquired, released, reports, observed = map(int, capture(
                        work / mode, path, str(args.iterations)).split())
                    row["samples"].append(dict(ns_per_call=ns / args.iterations,
                                               acquisitions=acquired, releases=released,
                                               reports=reports, observations=observed))
            for mode in modes:
                row = data["results"][mode][path]
                values = [sample["ns_per_call"] for sample in row["samples"]]
                med = row["median_ns"] = statistics.median(values)
                mad = row["mad_ns"] = statistics.median(abs(n - med) for n in values)
                print(f"{path:10} {mode:10} {med:8.1f} ± {mad:.1f} ns/call")
    args.output.write_text(json.dumps(data, indent=2) + "\n")


if __name__ == "__main__":
    main()
