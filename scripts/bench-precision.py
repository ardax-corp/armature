#!/usr/bin/env python3
"""Measure private field promotion and fixed-call specialization on Linux x86-64."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CASES = ("single", "wide", "carried", "call1", "call8")
MODES = ("stack", "ssa")
LINK = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
        "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free"]


def output(*cmd):
    return subprocess.check_output(cmd, text=True).strip()


def inspect(obj, entry):
    # These fixtures use one balanced prologue/epilogue per function and
    # have no dynamic stack adjustments or recursion. Count nested frames
    # at the actual call site, including the return PC pushed by CALL.
    sizes = {}
    for row in output("nm", "-S", "--defined-only", obj).splitlines():
        fields = row.split()
        if len(fields) == 4 and fields[2] in ("T", "t"):
            sizes[fields[3]] = int(fields[1], 16)
    frames, calls, conversions = {}, {}, {}
    name = None
    moves = memory = 0
    text = output("objdump", "-dr", "--no-show-raw-insn", obj)
    for line in text.splitlines():
        header = re.match(r"^[0-9a-f]+ <(.+)>:$", line)
        if header:
            if name and depth:
                raise ValueError(f"unbalanced frame in {name}")
            name = header[1]
            depth = frames[name] = conversions[name] = 0
            calls[name] = []
            continue
        if not name or ":" not in line:
            continue
        insn = line.split(":", 1)[1].strip()
        if re.search(r"\bmov[a-z0-9]*\s", insn):
            moves += 1
            if "(%rsp" in insn or "(%rbp" in insn:
                memory += 1
        if insn.startswith("push"):
            depth += 8
        elif insn.startswith("pop"):
            depth -= 8
        elif insn.endswith(",%rsp"):
            change = re.fullmatch(r"(sub|add)\s+\$(0x[0-9a-f]+|\d+),%rsp", insn)
            if not change:
                raise ValueError(f"unexpected stack adjustment: {insn}")
            depth += int(change[2], 0) * (1 if change[1] == "sub" else -1)
        elif insn.startswith("R_X86_64_PLT32"):
            calls[name].append((depth, insn.split()[1].split("-")[0]))
        elif "cvtss2sd" in insn or "cvtsd2ss" in insn:
            conversions[name] += 1
        frames[name] = max(frames[name], depth)
    if depth or set(frames) != set(sizes):
        raise ValueError(f"unrecognized frame layout in {obj}")

    def peak(fn):
        return max([frames[fn]] + [at + 8 + (0 if dest == "reset_pairs" else peak(dest))
                                  for at, dest in calls[fn]])

    expected = 0 if entry.endswith("carried") else 1
    actual = sum(map(len, calls.values()))
    if actual != expected:
        raise ValueError(f"unexpected call layout for {entry}")
    return dict(code_bytes=sum(sizes.values()), entry_bytes=sizes[entry],
                stack_bytes=peak(entry), static_calls=actual,
                fp_width_conversions=sum(conversions.values()),
                static_moves=moves, stack_moves=memory)


def profile_run(profile, args, directory, coil):
    binary = directory / ("compiler-" + profile)
    flags = (["--release"] if profile == "release" else []) + [
        "--fold-calls", "off", "--allow-read", "--allow-write", "--root", "src",
        "--root", "testing", "--root", os.getenv("COIL_STDLIB", "../coil-stdlib/src")]
    subprocess.run([coil, "package", *flags, "benchmarks/precision.coil", "-o", binary], check=True)
    runtime = directory / "runtime"
    data = {}
    objects = []
    for case in CASES:
        for mode in MODES:
            name = mode + "_" + case
            obj = directory / (name + ".o")
            output(binary, case, mode, "1", obj)
            data[name] = dict(**inspect(obj, name), samples=[], object_sha256=hashlib.sha256(obj.read_bytes()).hexdigest())
            if mode == "ssa" and case.startswith("call"):
                # Both builds retain a public pointer entry. Resolve the
                # duplicate locally only in the copy used for timing.
                copy = directory / ("link-" + name + ".o")
                subprocess.run(["objcopy", "--localize-symbol=read_pairs" + case[4:], obj, copy], check=True)
                obj = copy
            objects.append(obj)
    subprocess.run(["cc", *LINK, "benchmarks/precision.c", *objects, "-o", runtime], check=True)
    print(f"{profile}: times per definition batch and per invocation, RSS in KiB")
    print("entry            def_us   pass_us   run_ns   code  stack   cc_RSS  run_RSS   def_delta")
    modes = (*MODES, "steps") if args.compare_passes else MODES
    for case in CASES:
        if args.compare_passes:
            data["steps_" + case] = dict(samples=[], object_sha256=data["ssa_" + case]["object_sha256"])
        for trial in range(args.warmups + args.repeat):
            fingerprints = set()
            for mode in (modes if trial % 2 == 0 else reversed(modes)):
                name = mode + "_" + case
                row = data[name]
                obj = directory / "repeat.o"
                elapsed, passes, rss = map(int, output(binary, case, mode, str(args.count), obj).split())
                if hashlib.sha256(obj.read_bytes()).hexdigest() != row["object_sha256"]:
                    raise ValueError(f"unexpected object for {name}")
                sample = dict(definition_ns=elapsed / args.count, transform_ns=passes / args.count,
                              compiler_peak_kib=rss)
                # The separate passes must produce exactly the SSA object.
                # Timing the same linked code twice adds no execution coverage.
                if mode != "steps":
                    sample.update(json.loads(output(runtime, case, mode, str(args.iterations))))
                    fingerprints.add(sample["fingerprint"])
                    sample["ns_per_call"] = sample["runtime_ns"] / args.iterations
                if trial >= args.warmups:
                    row["samples"].append(sample)
            if len(fingerprints) != 1:
                raise ValueError(f"output mismatch for {case}")
        for mode in modes:
            name = mode + "_" + case
            row = data[name]
            med = row["median"] = {}
            for key, value in row["samples"][0].items():
                if isinstance(value, int | float):
                    med[key] = statistics.median(s[key] for s in row["samples"])
            row["mad"] = {k: statistics.median(abs(s[k] - med[k]) for s in row["samples"])
                          for k in ("definition_ns", "transform_ns", "ns_per_call") if k in med}
            if mode == "steps":
                combined = data["ssa_" + case]["samples"]
                ratios = [a["transform_ns"] / b["transform_ns"]
                          for a, b in zip(combined, row["samples"])]
                row["paired_transform_ratio"] = statistics.median(ratios)
                print(f"{name:15} {med['definition_ns']/1000:7.2f} {med['transform_ns']/1000:9.2f}"
                      f"   combined/separate pass time {row['paired_transform_ratio']:.2%}", flush=True)
                continue
            delta = med["definition_ns"] / data["stack_" + case]["median"]["definition_ns"] - 1
            row["definition_delta"] = delta
            row["transform_fraction_of_baseline"] = (
                med["transform_ns"] / data["stack_" + case]["median"]["definition_ns"])
            print(f"{name:15} {med['definition_ns']/1000:7.2f} {med['transform_ns']/1000:9.2f}"
                  f" {med['ns_per_call']:8.2f} {row['code_bytes']:6} {row['stack_bytes']:6}"
                  f" {med['compiler_peak_kib']:8} {med['peak_rss_kib']:8} {delta:10.1%}", flush=True)
    return dict(flags=flags, measurements=data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compare-passes", action="store_true",
                        help="time separate validation steps and require identical SSA objects")
    parser.add_argument("--profile", choices=("dev", "release", "both"), default="both")
    parser.add_argument("--count", type=int, default=50, help="definitions per sample")
    parser.add_argument("--iterations", type=int, default=200000, help="calls per sample")
    parser.add_argument("--repeat", type=int, default=5)
    parser.add_argument("--warmups", type=int, default=1)
    parser.add_argument("--output", type=Path, default=ROOT / "target/precision.json")
    args = parser.parse_args()
    if min(args.repeat, args.iterations, args.count) < 1 or args.warmups < 0:
        parser.error("positive counts and nonnegative warmups required")
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("requires Linux x86-64, GNU binutils and a linker supporting --wrap")
    destination = args.output.resolve()
    os.chdir(ROOT)
    os.environ["LC_ALL"] = "C"
    os.environ["PATH"] = str(ROOT / ".tools") + os.pathsep + os.environ["PATH"]
    coil = os.getenv("COIL", "coil")
    kit = Path(shutil.which(coil) or coil)
    cpu = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
                if line.startswith("model name")), "unknown")
    report = dict(cpu=cpu, target="x86_64-linux", armature=output("git", "rev-parse", "HEAD"),
                  dirty=bool(output("git", "status", "--porcelain")), coil=output(coil, "--version"),
                  coil_sha256=hashlib.sha256(kit.read_bytes()).hexdigest(), cc=output("cc", "--version").splitlines()[0],
                  link_flags=LINK, count=args.count, iterations=args.iterations, warmups=args.warmups,
                  repeat=args.repeat, compare_passes=args.compare_passes, profiles={},
                  managed_operations=dict(retains=None, releases=None, copy_on_write=None))
    Path("target").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        for profile in (("dev", "release") if args.profile == "both" else [args.profile]):
            report["profiles"][profile] = profile_run(profile, args, Path(tmp), coil)
    destination.write_text(json.dumps(report, indent=2) + "\n")
    print(f"Samples, medians and median absolute deviations saved to {destination}")


if __name__ == "__main__":
    main()
