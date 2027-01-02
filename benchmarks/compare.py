"""Compare Armature with Cranelift, GCC and Clang on the workloads of costs.py.

Each compiler gets the same program in its own input language. Every output
must return the result computed by cost_reference.py before it counts.
Instruction counts are deterministic for one set of tools. Timings are not.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import json
import os
from pathlib import Path
from statistics import geometric_mean, median
import struct
import subprocess
import tempfile

import costs
from cost_reference import CASES, COUNTED, SCALE
from costs import FULL, LIBRARY, PLACEMENTS, STANDARD, TARGETS, table
from ratios import RATIOS, Reference, compare, load, means, save

CRANELIFT = "target/cranelift/release/compare-cranelift"
CONFIGS = {"standard": STANDARD, "full": FULL}
KERNELS, PROGRAMS = list(CASES)[:9], list(CASES)[9:]

# Calls keep their ABI, and loops and copies stay scalar, as in the graphs.
# Ubuntu turns on hardening that no other compiler here emits.
GCC = ("-O2", "-ffp-contract=off", "-fno-tree-vectorize", "-fno-tree-loop-distribute-patterns",
       "-fno-ipa-cp", "-fno-ipa-sra", "-fno-ipa-ra", "-fno-stack-protector",
       "-fno-optimize-sibling-calls")
COMPILERS = {
    ("x86_64", "gcc"): ("gcc", *GCC, "-march=x86-64", "-fcf-protection=none"),
    ("x86_64", "clang"): ("clang", "-O2", "-ffp-contract=off", "-fno-vectorize", "-fno-slp-vectorize",
                          "-fno-optimize-sibling-calls", "-mllvm", "-disable-loop-idiom-all"),
    ("aarch64", "gcc"): ("aarch64-linux-gnu-gcc", *GCC, "-mbranch-protection=none"),
    # Armature does not emit compressed instructions.
    ("riscv64", "gcc"): ("riscv64-linux-gnu-gcc", *GCC, "-march=rv64imafd", "-mabi=lp64d"),
}


def parse(data):
    """Yield the name, flags, address and contents of each ELF section, then its symbols."""
    table_at, = struct.unpack_from("<Q", data, 40)
    stride, count, names = struct.unpack_from("<HHH", data, 58)
    rows = [struct.unpack_from("<IIQQQQIIQQ", data, table_at + i * stride) for i in range(count)]
    text = rows[names][4]
    found, symbols = [], {}
    for name, kind, flags, address, start, size, link, *_ in rows:
        label = data[text + name:].split(b"\0", 1)[0].decode()
        body = data[start:start + size]
        found.append((label, flags, address, body))
        if kind == 2:
            strings = rows[link][4]
            for at, _, _, _, value, _ in struct.iter_unpack("<IBBHQQ", body):
                symbols[data[strings + at:].split(b"\0", 1)[0].decode()] = value
    return found, symbols


def sizes(data):
    """Code with its constants, then unwind tables."""
    code = unwind = 0
    for name, flags, _, body in parse(data)[0]:
        if name == ".eh_frame":
            unwind += len(body)
        elif flags & 2 and not name.startswith(".note"):
            code += len(body)
    return {"bytes": code, "unwind": unwind}


def link(driver, source, placement, path, symbol="run"):
    subprocess.run([driver, "-nostdlib", "-static", "-Wl,--build-id=none", "-Wl,-z,noexecstack",
                    f"-Wl,--defsym=placement={placement * 16}", "-Wl,-T,benchmarks/image.ld",
                    f"-Wl,--gc-sections,-e,{symbol}", source, "-o", path], check=True)
    found, symbols = parse(path.read_bytes())
    (address, body), = ((address, body) for name, _, address, body in found if name == ".image")
    return bytes(address - costs.BASE) + body, symbols[symbol] - costs.BASE


def compile_other(arch, compiler, case, path):
    """Compile with another compiler. Return the driver that links its object."""
    if compiler == "cranelift":
        subprocess.run([CRANELIFT, case, "0", path], check=True, stdout=subprocess.DEVNULL)
        return "gcc"
    command = COMPILERS[arch, compiler]
    subprocess.run([*command, "-Wall", "-Wextra", "-Werror", "-c", f"benchmarks/c/{case}.c", "-o", path],
                   check=True)
    return "gcc" if compiler == "clang" else command[0]


def inspect(arch, compiler, case, directory):
    """Measure one program and keep an image of it for each placement."""
    stem = directory / f"{arch}-{case}-{compiler}"
    path = Path(f"{stem}.o")
    images = []
    placements = PLACEMENTS if case in CASES else PLACEMENTS[:1]
    if compiler in CONFIGS:
        passes = CONFIGS[compiler]
        costs.compile_case(arch, case, passes, "build", 1, path)
        for at in placements:
            layout, _, _ = costs.compile_case(arch, case, passes, "image", at, Path(f"{stem}.{at}.img"))
            images.append((Path(f"{stem}.{at}.img"), layout["entry"]))
    else:
        driver = compile_other(arch, compiler, case, path)
        for at in placements:
            image, entry = link(driver, path, at, Path(f"{stem}.{at}.elf"))
            Path(f"{stem}.{at}.img").write_bytes(image)
            images.append((Path(f"{stem}.{at}.img"), entry))
    image, entry = images[0]
    run = costs.execute(arch, image.read_bytes(), entry, case)
    return sizes(path.read_bytes()) | {"executed": run["instructions"]}, images


def cranelift_instructions(case, directory):
    log = subprocess.run(["valgrind", "--tool=callgrind", "--callgrind-out-file=/dev/null",
                          "--toggle-collect=measured_build", CRANELIFT, case, "1", directory / f"{case}.count"],
                         check=True, capture_output=True, text=True).stderr
    line, = (line for line in log.splitlines() if "Collected :" in line)
    return int(line.split(":")[1])


def compile_instructions(pool, cases, configs, directory):
    """Host instructions from finished graphs or IR to an object."""
    other = {case: pool.submit(cranelift_instructions, case, directory) for case in cases}
    builds = costs.build_instructions(pool, "x86_64", cases, configs, directory)
    return builds | {(case, "cranelift"): job.result() for case, job in other.items()}


def build_rows(compiler, case, rounds, path):
    """Time builds, then take memory from a process that builds once."""
    def run(count):
        if compiler == "cranelift":
            out = subprocess.check_output([CRANELIFT, case, str(count), path], text=True)
            return {name: int(value) for name, value in map(str.split, out.splitlines())}
        rows, _, _ = costs.compile_case("x86_64", case, CONFIGS[compiler], "build", count, path)
        return rows | {"before": rows["rss"] - rows["growth"]}
    once = run(1)
    timed = run(rounds) if rounds > 1 else once
    return timed["build"] / 1e6, once["before"], once["growth"]


def sample_builds(cases, samples, directory):
    found = {}
    for case in cases:
        rounds = 1 if case in SCALE else 20
        # One build of the largest module already takes more than a second.
        for i in range(1 if case == "functions4096" else samples):
            for compiler in ("standard", "cranelift")[::1 if i % 2 else -1]:
                row = build_rows(compiler, case, rounds, directory / "build.o")
                found.setdefault((case, compiler), []).append(row)
    return {key: tuple(map(median, zip(*rows))) for key, rows in found.items()}


def sample_runs(cases, compilers, images, samples, directory):
    """Mean over the placements, then the median over the samples. Compilers take turns."""
    found, rounds = {}, {}
    for case in cases:
        for i in range(samples + 1):
            for compiler in compilers[i % len(compilers):] + compilers[:i % len(compilers)]:
                key = case, compiler
                ns = costs.native_mean(case, images["x86_64", compiler, case], rounds.get(key, 2), directory)
                if key in rounds:
                    found.setdefault(key, []).append(ns)
                # The first round only finds a count that takes a few milliseconds.
                rounds.setdefault(key, max(2, int(2e6 // ns)))
    return {key: median(values) for key, values in found.items()}


def versions():
    facts = {"cranelift": next(
        line.split('"')[1].lstrip("=") for line in Path("benchmarks/cranelift/Cargo.toml").read_text().splitlines()
        if line.startswith("cranelift-codegen"))}
    for (arch, compiler), command in COMPILERS.items():
        facts[f"{arch}-{compiler}"] = costs.output(command[0], "--version").splitlines()[0]
    return costs.environment() | facts


def ratio_table(title, cases, columns, value, base, form="{:,}"):
    """Print values and, below them, geometric means against `base`."""
    body = [[case, *(form.format(value(case, c)) for c in columns)] for case in cases]
    for name, group in (("nine kernels", KERNELS), ("six programs", PROGRAMS), ("all", cases)):
        if set(group) <= set(cases):
            body.append([f"**{name} against {base}**", *(
                f"{geometric_mean(value(case, c) / value(case, base) for case in group):.2f}" for c in columns)])
    table(title, ["workload", *columns], body)


def main():
    parser = argparse.ArgumentParser(prog="scripts/bench-compare.sh", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--case", choices=CASES, action="append", help="default: all workloads")
    parser.add_argument("--samples", type=int, default=5, help="fresh processes per timing")
    parser.add_argument("--no-times", action="store_true", help="leave out everything that varies with the host")
    parser.add_argument("--json", type=Path, help="also save every number and the environment")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="fail if a ratio is above the one in ratios.txt")
    mode.add_argument("--record", action="store_true", help="replace ratios.txt")
    args = parser.parse_args()
    if os.uname().machine != "x86_64":
        parser.error("the comparison needs an x86-64 host")
    if args.case and (args.check or args.record):
        parser.error("--check and --record cover every workload")
    cases = args.case or list(CASES)
    scale = [] if args.case else list(SCALE)
    compilers = {arch: [*CONFIGS, *(["cranelift"] if arch == "x86_64" else []),
                        *(name for target, name in COMPILERS if target == arch)] for arch in TARGETS}
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        directory = Path(tmp)
        rows, images = {}, {}
        with ProcessPoolExecutor(os.cpu_count()) as pool:
            jobs = {(arch, compiler, case): pool.submit(inspect, arch, compiler, case, directory)
                    for arch in TARGETS for case in cases for compiler in compilers[arch]}
            jobs |= {("x86_64", compiler, case): pool.submit(inspect, "x86_64", compiler, case, directory)
                     for case in scale for compiler in ("standard", "cranelift")}
            for key, job in jobs.items():
                rows[key], images[key] = job.result()
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            builds = compile_instructions(pool, cases, CONFIGS, directory)
            if scale:
                builds |= compile_instructions(pool, COUNTED, {"standard": LIBRARY}, directory)
        builds = {(compiler, case): n for (case, compiler), n in builds.items()}
        times = runs = None
        if not args.no_times:
            # Nothing else runs now.
            times = sample_builds(cases + scale, args.samples, directory)
            runs = sample_runs(cases, compilers["x86_64"], images, args.samples, directory)

    facts = versions()
    print("\n".join(f"{name}: {value}" for name, value in facts.items()))
    ratio_table("Host instructions to compile for x86-64, in thousands", cases, [*CONFIGS, "cranelift"],
                lambda case, c: builds[c, case] // 1000, "cranelift")
    for arch in TARGETS:
        for name, title in (("executed", "instructions executed"), ("bytes", "bytes of code and constants")):
            ratio_table(f"{arch} {title}", cases, compilers[arch],
                        lambda case, c, name=name: rows[arch, c, case][name], "gcc")
    ratio_table("x86_64 bytes with unwind tables", cases, compilers["x86_64"],
                lambda case, c: rows["x86_64", c, case]["bytes"] + rows["x86_64", c, case]["unwind"], "cranelift")
    if times:
        ratio_table("Run time in ns, mean of four placements", cases, compilers["x86_64"],
                    lambda case, c: runs[case, c], "cranelift", "{:,.0f}")
        body = []
        for case in cases + scale:
            (ours, before, growth), (theirs, start, more) = (times[case, c] for c in ("standard", "cranelift"))
            body.append([case, f"{ours:,.2f}", f"{theirs:,.2f}", f"{ours / theirs:.1f}",
                         f"{before / 1024:.1f} + {growth / 1024:.1f}", f"{start / 1024:.1f} + {more / 1024:.1f}"])
        table("Compile time in ms, and peak memory in MiB as start-up and inputs + compilation",
              ["workload", "standard ms", "cranelift ms", "ratio", "standard MiB", "cranelift MiB"], body)
    if scale:
        table("Larger inputs, x86-64", ["input", "standard instructions", "cranelift instructions", "ratio",
                                        "standard bytes", "cranelift bytes"],
              [[case, *((f"{builds['standard', case]:,}", f"{builds['cranelift', case]:,}",
                         f"{builds['standard', case] / builds['cranelift', case]:.1f}")
                        if case in COUNTED else ("", "", "")),
                *(f"{rows['x86_64', c, case]['bytes']:,}" for c in ("standard", "cranelift"))] for case in scale])
    if args.json:
        def named(values):
            return {" ".join(key): value for key, value in (values or {}).items()}
        args.json.write_text(json.dumps(dict(environment=facts, programs=named(rows), builds=named(builds),
                                             compile_ms_start_growth_kib=named(times), run_ns=named(runs)),
                                        indent=1) + "\n")
    if not args.check and not args.record:
        return
    reference = Reference(
        facts["coil"],
        {(arch, compiler, case): (row["bytes"], row["executed"])
         for (arch, compiler, case), row in rows.items() if compiler not in CONFIGS and case in CASES},
        {case: builds["cranelift", case] for case in (*CASES, *COUNTED)})
    found = means({(arch, case, c): (rows[arch, c, case]["bytes"], rows[arch, c, case]["executed"])
                   for arch in TARGETS for case in CASES for c in CONFIGS},
                  {case: builds["standard", case] for case in (*CASES, *COUNTED)}, reference)
    if args.record:
        save(reference, found)
        print(f"\nwrote {RATIOS}")
        return
    recorded, limits = load()
    moved = [key for key, row in reference.programs.items() if recorded.programs.get(key) != row]
    # Cranelift's hash maps vary its count slightly from run to run.
    moved += [case for case, n in reference.builds.items() if abs(n / recorded.builds[case] - 1) > 0.01]
    if moved:
        raise SystemExit(f"Other compilers no longer give the recorded numbers, so record them again: {moved}")
    failures = compare(found, limits, recorded.toolkit == reference.toolkit)
    if failures:
        raise SystemExit("\n".join(failures))
    print(f"\n{len(found)} ratios are within their limits.")


if __name__ == "__main__":
    main()
