"""Compare Armature with GCC and Clang on the kernels of testing/kernels.

Every program must return the result and leave the memory of the C version in
benchmarks/kernels before it counts. Three rulers show what other compilers
make of the same loop with the target's baseline instructions:

  scalar   GCC -O2 without vectorization, as in bench-compare.sh
  strict   the better of GCC -O3 and Clang -O3
  relaxed  the same with -ffast-math, which may change a float result slightly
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

from compare import GCC, link, parse
import costs
from costs import FULL, PLACEMENTS, STANDARD, TARGETS, table
from kernel_inputs import FAMILIES, FAMILY, HELD_BACK, KERNELS, MASK, ROUNDED, kernel_input, output

RESULTS = Path("benchmarks/kernels/results.txt")
RUNNER = "target/run-kernels"
# One per cent lets a change elsewhere in a function move an instruction.
ROOM = 1.01
# A loop matches more often once each element is loaded only once. The passes
# for counted loops and for searches come right after the two older ones, which
# accept less.
FIRST, AFTER = FULL.index("maps"), FULL.index("reductions") + 1
ARMATURE = {"standard": STANDARD,
            "full": (*FULL[:FIRST], "reuse", *FULL[FIRST:AFTER], "counted", "searches", *FULL[AFTER:])}
RULERS = {"scalar": ("gcc -O2",), "strict": ("gcc -O3", "clang -O3"),
          "relaxed": ("gcc -O3 fast", "clang -O3 fast")}
COLUMNS = (*ARMATURE, *RULERS)
COMPARED = ("x86_64", "aarch64")

# The graphs call no library, so a loop must not become a call to memset and a
# square root needs no errno.
CLANG = ("-fno-stack-protector", "-fno-optimize-sibling-calls")
STRICT = ("-O3", "-ffp-contract=off", "-fno-math-errno", "-ffreestanding", "-ffunction-sections", "-fdata-sections")
FAST = ("-O3", "-ffast-math", "-ffreestanding", "-ffunction-sections", "-fdata-sections")
PACKED_GCC = tuple(flag for flag in GCC if flag not in ("-O2", "-ffp-contract=off", "-fno-tree-vectorize"))
DRIVERS = {"x86_64": "gcc", "aarch64": "aarch64-linux-gnu-gcc"}
# A distribution can build its compiler to assume more, such as AVX or a
# landing pad at each function.
BASELINE = {"x86_64": ("-march=x86-64", "-fcf-protection=none"),
            "aarch64": ("-march=armv8-a", "-mbranch-protection=none")}


def command(arch, compiler):
    if compiler.startswith("clang"):
        return ("clang", f"--target={arch}-linux-gnu", *(FAST if compiler.endswith("fast") else STRICT), *CLANG)
    if compiler == "gcc -O2":
        return (DRIVERS[arch], *GCC, *STRICT[2:], *BASELINE[arch])
    return (DRIVERS[arch], *PACKED_GCC, *(FAST if compiler.endswith("fast") else STRICT), *BASELINE[arch])


def compile_family(arch, compiler, family, directory):
    path = directory / f"{arch}-{compiler}-{family}.o".replace(" ", "")
    subprocess.run([*command(arch, compiler), "-std=c11", "-Wall", "-Wextra", "-Werror", "-c",
                    f"benchmarks/kernels/{family}.c", "-o", path], check=True)
    return path


def close(got, expected):
    """Whether F32s differ by no more than rounding, next to the largest of them."""
    got, expected = (struct.unpack(f"<{len(x) // 4}f", x) for x in (got, expected))
    limit = 1e-5 * max(map(abs, expected))
    return all(x == y or abs(x - y) <= limit for x, y in zip(got, expected, strict=True))


def rounded(name, found, expected):
    """Whether only the F32 results of a kernel differ, and only by rounding."""
    (got, memory), (want, final) = found, expected
    if name not in ROUNDED:
        return False
    if ROUNDED[name] is None:
        return memory == final and got < 1 << 32 and close(struct.pack("<I", got), struct.pack("<I", want))
    at, count = ROUNDED[name]
    end = at + count * 4
    return (got == want and memory[:at] == final[:at] and memory[end:] == final[end:]
            and close(memory[at:end], final[at:end]))


def check(arch, compiler, name, found, expected):
    if found == expected or compiler.endswith("fast") and rounded(name, found, expected):
        return
    raise SystemExit(f"{arch} {compiler} {name}: wrong result {found[0]:#x}, expected {expected[0]:#x}, "
                     f"memory {'matches' if found[1] == expected[1] else 'differs'}")


def reference(name, directory):
    """The result and memory of plain C, checked against Python where it can tell.

    It runs on the host, so a fault in the emulator can't hide in it.
    """
    data, count = kernel_input(name)
    image, entry, _ = other_image("x86_64", "gcc -O2", name, 1, directory)
    path = directory / f"{name}.reference.img"
    path.write_bytes(image)
    with tempfile.TemporaryDirectory(dir=directory) as own:
        result, final, _ = costs.time_image(RUNNER, path, entry, data, count, 1, Path(own))
    known, memory = output(name)
    if known is not None and known != result:
        raise SystemExit(f"{name}: the C version returned {result:#x}, Python {known:#x}")
    if memory and final[memory[0]:memory[0] + len(memory[1])] != memory[1]:
        raise SystemExit(f"{name}: the C version and Python left different memory")
    return result, final


def other_image(arch, compiler, name, placement, directory):
    """Link the kernel and its caller alone, and return their size too."""
    source = directory / f"{arch}-{compiler}-{FAMILY[name]}.o".replace(" ", "")
    path = directory / f"{arch}-{compiler}-{name}.{placement}.elf".replace(" ", "")
    image, entry = link(DRIVERS[arch], source, placement, path, f"run_{name}")
    found, _ = parse(path.read_bytes())
    return image, entry, sum(len(body) for label, _, _, body in found if label == ".image")


def inspect(arch, compiler, name, expected, placements, directory):
    """Measure one program and keep an image of it for each placement."""
    data, count = kernel_input(name)
    stem = directory / f"{arch}-{compiler}-{name}".replace(" ", "")
    images = []
    for at in placements:
        path = Path(f"{stem}.{at}.img")
        if compiler in ARMATURE:
            layout, _, _ = costs.compile_case(arch, name, ARMATURE[compiler], "image", at, path)
            entry = layout["entry"]
        else:
            image, entry, size = other_image(arch, compiler, name, at, directory)
            path.write_bytes(image)
        images.append((path, entry))
    if compiler in ARMATURE:
        _, code, _ = costs.compile_case(arch, name, ARMATURE[compiler], "build", 1, Path(f"{stem}.o"))
        size = costs.sections(code)[0]["text"]
    path, entry = images[0]
    counts, result, final = costs.emulate(arch, name, path.read_bytes(), entry, data, count)
    check(arch, compiler, name, (result, final), expected)
    return {"executed": counts["instructions"], "bytes": size}, images


def sample_runs(names, compilers, images, expected, samples, directory):
    """Mean over the placements, then the median over the samples. Compilers take turns."""
    found = {}
    for name in names:
        data, count = kernel_input(name)
        rounds = {}
        for i in range(samples + 1):
            for compiler in compilers[i % len(compilers):] + compilers[:i % len(compilers)]:
                total = 0
                for path, entry in images["x86_64", compiler, name]:
                    result, final, ns = costs.time_image(RUNNER, path, entry, data, count,
                                                         rounds.get(compiler, 2), directory)
                    check("native", compiler, name, (result & MASK, final), expected[name])
                    total += ns
                ns = total / len(PLACEMENTS)
                if compiler in rounds:
                    found.setdefault((name, compiler), []).append(ns)
                # The first round only finds a count that takes about a millisecond.
                rounds.setdefault(compiler, max(2, int(1e6 // ns)))
    return {key: median(values) for key, values in found.items()}


def with_rulers(value):
    """Add the better compiler for each ruler to a function of (name, column)."""
    def find(name, column):
        return min(value(name, compiler) for compiler in RULERS.get(column, (column,)))
    return find


def groups(names):
    """Whole families, then the kernels held back and the others."""
    found = [(family, members) for family, members in FAMILIES.items()]
    found += [("held back", HELD_BACK), ("not held back", tuple(n for n in KERNELS if n not in HELD_BACK)),
              ("all", KERNELS)]
    return [(label, members) for label, members in found if set(members) <= set(names)]


def print_gaps(title, names, value, form):
    """The kernels furthest behind the better compiler under the same float rules."""
    ranked = sorted((n for n in names if n not in HELD_BACK),
                    key=lambda n: value(n, "full") / value(n, "strict"), reverse=True)
    table(title, ["kernel", "full", "strict", "full / strict", "full / relaxed"],
          [[n, form.format(value(n, "full")), form.format(value(n, "strict")),
            *(f"{value(n, 'full') / value(n, ruler):.1f}" for ruler in ("strict", "relaxed"))] for n in ranked[:10]])


def census(names, directory):
    """Count the operations of the graphs that reach the emitter after `standard`."""
    found = {}
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        runs = pool.map(lambda name: subprocess.run(
            [costs.BUILDER, "x86_64", name, ",".join(STANDARD), "census", "1", directory / f"{name}.census"],
            check=True, capture_output=True, text=True).stdout, names)
        for name, lines in zip(names, runs):
            for line in lines.splitlines():
                pattern, count = line.split("\t")
                found.setdefault(pattern, {})[name] = int(count)
    for size, title in (("1", "Operations"), ("2", "Pairs: an operation on the result of another"),
                        ("3", "Triples: both inputs, or a chain")):
        rows = [(pattern[2:], uses) for pattern, uses in found.items() if pattern.startswith(size)]
        rows.sort(key=lambda row: (-len(row[1]), -sum(row[1].values()), row[0]))
        table(title, ["pattern", "kernels", "families", "uses"],
              [[f"`{pattern}`", len(uses), len({FAMILY[name] for name in uses}), sum(uses.values())]
               for pattern, uses in rows[:40]])


def print_values(title, names, value, form):
    table(title, ["kernel", *COLUMNS], [
        [name + (" \\*" if name in HELD_BACK else ""), *(form.format(value(name, c)) for c in COLUMNS)]
        for name in names])


def print_means(title, names, value):
    """Geometric means of Armature's values against each ruler."""
    body = []
    for label, members in groups(names):
        body.append([label, *(f"{geometric_mean(value(n, ours) / value(n, ruler) for n in members):.2f}"
                              for ours in ARMATURE for ruler in RULERS)])
    if body:
        table(title, ["family", *(f"{ours} / {ruler}" for ours in ARMATURE for ruler in RULERS)], body)


def recorded():
    rows = {}
    for line in RESULTS.read_text().splitlines():
        if not line.startswith("#"):
            arch, name, *values = line.split()
            rows[arch, name] = dict(zip(COLUMNS, map(int, values), strict=True))
    return rows


def record(rows):
    lines = ["# Generated by scripts/bench-kernels.sh --record. Instructions executed, lower is better.",
             "# target kernel " + " ".join(COLUMNS)]
    lines += [" ".join(map(str, (*key, *(row[c] for c in COLUMNS)))) for key, row in rows.items()]
    RESULTS.write_text("\n".join(lines) + "\n")


def regressions(rows, limits, columns):
    """Armature may not execute more than recorded. Other compilers may not change."""
    if rows.keys() != limits.keys():
        return [f"measured and recorded kernels differ: {sorted(rows.keys() ^ limits.keys())}"]
    failures = []
    for key, row in rows.items():
        for column in columns:
            count, limit = row[column], limits[key][column]
            if column in ARMATURE and count > limit * ROOM:
                failures.append(f"{' '.join(key)} {column}: executed increased from {limit} to {count}")
            if column in RULERS and count != limit:
                failures.append(f"{' '.join(key)} {column}: another compiler moved from {limit} to {count}, "
                                "so record the results again")
    return failures


def main():
    parser = argparse.ArgumentParser(prog="scripts/bench-kernels.sh", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--kernel", choices=KERNELS, action="append", help="default: all kernels")
    parser.add_argument("--family", choices=FAMILIES, action="append", help="all kernels of a family")
    parser.add_argument("--samples", type=int, default=5, help="fresh processes per timing")
    parser.add_argument("--no-times", action="store_true", help="leave out everything that varies with the host")
    parser.add_argument("--armature-only", action="store_true",
                        help="with --check, use the recorded numbers of the other compilers")
    parser.add_argument("--census", action="store_true",
                        help="only count which operations of the optimized graphs use each other")
    parser.add_argument("--json", type=Path, help="also save every number and the environment")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help=f"fail if a kernel executes more than in {RESULTS}")
    mode.add_argument("--record", action="store_true", help="replace the recorded results")
    args = parser.parse_args()
    if os.uname().machine != "x86_64":
        parser.error("the comparison needs an x86-64 host")
    if args.samples < 1:
        parser.error("samples must be positive")
    if args.armature_only and not args.check:
        parser.error("--armature-only needs --check")
    chosen = {*(args.kernel or ()), *(n for family in args.family or () for n in FAMILIES[family])}
    if chosen and (args.check or args.record):
        parser.error("--check and --record cover every kernel")
    names = [name for name in KERNELS if not chosen or name in chosen]
    if args.census:
        with tempfile.TemporaryDirectory(dir="target") as tmp:
            census([name for name in names if name not in HELD_BACK], Path(tmp))
        return
    others = [] if args.armature_only else [c for ruler in RULERS.values() for c in ruler]
    timed = not (args.no_times or args.armature_only)
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        directory = Path(tmp)
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            families = sorted({FAMILY[name] for name in names})
            jobs = [pool.submit(compile_family, arch, compiler, family, directory)
                    for arch in COMPARED for compiler in others or ["gcc -O2"] for family in families
                    if others or arch == "x86_64"]
            for job in jobs:
                job.result()
        rows, images = {}, {}
        with ProcessPoolExecutor(os.cpu_count()) as pool:
            expected = dict(zip(names, pool.map(reference, names, [directory] * len(names))))
            # No other compiler is compared on RV64, which has no packed
            # instructions in its baseline. Its results still have to be right.
            jobs = {(arch, compiler, name): pool.submit(
                        inspect, arch, compiler, name, expected[name],
                        PLACEMENTS if timed and arch == "x86_64" else PLACEMENTS[:1], directory)
                    for arch in TARGETS for name in names
                    for compiler in (*ARMATURE, *(others if arch in COMPARED else ()))}
            try:
                for key, job in jobs.items():
                    rows[key], images[key] = job.result()
            except BaseException:
                pool.shutdown(cancel_futures=True)
                raise
        # Nothing else runs now.
        times = sample_runs(names, [*ARMATURE, *others], images, expected, args.samples, directory) if timed else {}

    def measured(arch, metric):
        return with_rulers(lambda name, compiler: rows[arch, compiler, name][metric])

    columns = ARMATURE if args.armature_only else COLUMNS
    executed = {(arch, name): {c: measured(arch, "executed")(name, c) for c in columns}
                for arch in COMPARED for name in names}
    facts = costs.environment() | {
        f"{arch}-{compiler}": costs.output(command(arch, compiler)[0], "--version").splitlines()[0]
        for arch in COMPARED for compiler in dict.fromkeys(others)}
    if not args.armature_only:
        print("\n".join(f"{name}: {value}" for name, value in facts.items()))
        print("\nKernels marked with * are held back. Design nothing against them.")
        if timed:
            duration = with_rulers(lambda name, compiler: times[name, compiler])
            print_means("x86_64 run time, geometric means", names, duration)
            print_gaps("Largest gaps in x86_64 run time, ns", names, duration, "{:,.0f}")
            print_values("x86_64 run time in ns, mean of four placements", names, duration, "{:,.0f}")
        for arch in COMPARED:
            for metric in ("executed", "bytes"):
                print_means(f"{arch} {metric}, geometric means", names, measured(arch, metric))
                if metric == "executed":
                    print_gaps(f"Largest gaps in {arch} executed", names, measured(arch, metric), "{:,}")
                print_values(f"{arch} {metric}", names, measured(arch, metric), "{:,}")
    if args.json:
        args.json.write_text(json.dumps(dict(
            environment=facts, programs={" ".join(key): row for key, row in rows.items()},
            run_ns={" ".join(key): value for key, value in times.items()}), indent=1) + "\n")
    if args.record:
        record(executed)
        print(f"\nwrote {RESULTS}")
    if args.check:
        limits = recorded()
        failures = regressions(executed, limits, columns)
        if failures:
            raise SystemExit("\n".join(failures))
        # Two per cent more than the recorded limit must fail, even after an improvement.
        worse = {key: {c: n * 1.02 for c, n in row.items()} for key, row in limits.items()}
        if len(regressions(worse, limits, ARMATURE)) != len(ARMATURE) * len(limits):
            raise SystemExit("the limits missed a slower kernel")
        print(f"\n{len(rows)} programs returned the result of the C version. "
              f"{len(executed)} kernels are within the recorded limits.")


if __name__ == "__main__":
    main()
