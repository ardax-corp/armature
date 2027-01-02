"""Measure what each graph pass costs to run and what it saves in generated code.

Every configuration must return the result computed by cost_reference.py
before any measurement counts. Sizes, stack traffic, executed instructions
and allocator calls are deterministic for one toolkit. Timings and peak
memory vary, so the report prints quartiles over fresh processes.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import json
import os
from pathlib import Path
import platform
from statistics import fmean, geometric_mean, median, quantiles
import struct
import subprocess
import sys
import tempfile

import capstone
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

sys.path.insert(0, str(Path(__file__).parent))
from cost_reference import CASES, COUNTED, MASK, SCALE, initial
import ratios
from report import code_counts

TARGETS = ("x86_64", "aarch64", "riscv64")
# The same code can run 20% faster or slower after moving by 16 bytes.
PLACEMENTS = range(1, 5)
LIMITS = Path(__file__).with_name("costs.txt")
BUILDER, COUNTER, RUNNER = "target/bench-costs", "target/count-costs", "target/run-costs"

# The list a client gets from pipeline::scalar_graphs(false), then reorder. It
# checks the graph once, where the separate passes below check after each.
LIBRARY = ("library",)
STANDARD = ("fold", "branches", "jumps", "merge", "divisions", "reuse", "dead", "schedule")
# pipeline::level_graphs(Level::Fast) and Level::FullPageReads. The vector loop passes
# need the loop's original shape, with each element read once. Offset folding
# exposes private fields to slot promotion and dead-store elimination. Slot
# promotion leaves empty blocks, and a rotated loop needs its blocks merged.
FAST = ("fold", "branches", "jumps", "merge", "separate", "offsets", "slots", "jumps:2", "rotate",
        "merge:3", "divisions", "reciprocals", "reuse", "addresses", "dead", "updates", "schedule")
FULL = ("fold", "branches", "jumps", "merge", "reuse:2", "counted", "searches", "separate",
        "offsets", "slots", "jumps:2", "across", "merge:2", "rotate", "merge:3", "hoist", "merge:4",
        "indices", "merge:5", "masks", "divisions", "reciprocals", "reuse", "stores",
        "coalesce", "slp", "addresses", "dead", "updates", "schedule")
LIMITED = ("none", "standard", "fast", "full", "inlined")
OPTIONAL = tuple(name for name in FULL if name not in STANDARD and ":" not in name)
# What an optional pass needs to have an effect.
NEEDS = {"slots": {"offsets", "jumps:2"}, "stores": {"offsets"}, "rotate": {"merge:3"},
         "across": {"merge:2"}, "hoist": {"rotate", "merge:3", "merge:4"},
         "indices": {"rotate", "merge:3", "merge:5"}}
COLUMNS = ("object", "text", "unwind", "relocations", "stack_sites", "stack_accesses",
           "stack_depth", "instructions", "allocations", "allocated_bytes")
# The runtime written in Coil also allocates, and the toolkit can move.
HEADROOM = {"allocations": 1.05, "allocated_bytes": 1.05}


def configurations():
    """Map a label to its pass list. Extra passes keep their order in FULL."""
    result = {"none": (), "standard": STANDARD}
    for name in STANDARD:
        result["-" + name] = tuple(p for p in STANDARD if p != name)
    for name in OPTIONAL:
        extra = {name} | NEEDS.get(name, set())
        result["+" + name] = tuple(p for p in FULL if p in STANDARD or p in extra)
    result["fast"] = FAST
    result["full"] = FULL
    result["inlined"] = ("inline:16", *FULL)
    return result


def compile_case(arch, case, passes, mode, rounds, path, binary=BUILDER):
    run = subprocess.run([binary, arch, case, ",".join(passes) or "none", mode, str(rounds), path],
                         capture_output=True, text=True)
    if run.returncode:
        raise SystemExit(f"{arch} {case} {mode}: {run.stdout}{run.stderr}")
    rows = {name: int(value) for name, value in map(str.split, run.stdout.splitlines())}
    return rows, path.read_bytes(), run.stderr


def sections(data):
    """Split the object size by section type and return each function's code."""
    if data[:6] != b"\x7fELF\x02\x01":
        raise ValueError("expected a little-endian ELF64 object")
    table, = struct.unpack_from("<Q", data, 40)
    stride, count, names = struct.unpack_from("<HHH", data, 58)
    rows = [struct.unpack_from("<IIQQQQIIQQ", data, table + i * stride) for i in range(count)]
    strings = rows[names][4]
    sizes = {"object": len(data), "text": 0, "unwind": 0, "relocations": 0}
    text, symbols = b"", b""
    for row in rows:
        name = data[strings + row[0]:].split(b"\0", 1)[0].decode()
        start, size = row[4:6]
        if name == ".text":
            text = data[start:start + size]
            sizes["text"] = size
        elif name == ".eh_frame":
            sizes["unwind"] = size
        elif row[1] == 4:
            sizes["relocations"] += size
        elif row[1] == 2:
            symbols = data[start:start + size]
    # Padding between functions need not decode as instructions.
    bodies = [text[start:start + size] for _, info, _, index, start, size in
              struct.iter_unpack("<IBBHQQ", symbols) if info & 15 == 2 and index]
    return sizes, bodies


BASE, DATA, TOP, STACK = 0x40000000, 0x50000000, 0x60000000, 65536
STOP = TOP + 4096


def emulate(arch, name, image, entry, data, count):
    """Call `run(data, count)` and count its instructions and stack accesses.

    Return the counts, the unsigned result and the final contents of `data`.
    """
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        args, result = (x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI), x86.UC_X86_REG_RAX
        sp, pc, link = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP, None
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        args, result = (arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X1), arm.UC_ARM64_REG_X0
        sp, pc, link = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC, arm.UC_ARM64_REG_LR
    else:
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)  # Enable F and D.
        args, result = (rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1), rv.UC_RISCV_REG_A0
        sp, pc, link = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC, rv.UC_RISCV_REG_RA
    cpu.mem_map(BASE, (len(image) + 4095) & -4096, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.mem_write(BASE, image)
    cpu.mem_map(DATA, len(data), u.UC_PROT_READ | u.UC_PROT_WRITE)
    cpu.mem_write(DATA, bytes(data))
    cpu.mem_map(TOP - STACK, STACK, u.UC_PROT_READ | u.UC_PROT_WRITE)
    cpu.mem_map(STOP, 4096, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.reg_write(args[0], DATA)
    cpu.reg_write(args[1], count)
    if link is None:
        cpu.mem_write(TOP - 8, struct.pack("<Q", STOP))
        cpu.reg_write(sp, TOP - 8)
    else:
        cpu.reg_write(link, STOP)
        cpu.reg_write(sp, TOP)
    accesses, instructions, lowest = 0, 0, TOP

    def touch(_cpu, _kind, address, _size, _value, _data):
        nonlocal accesses, lowest
        accesses += 1
        lowest = min(lowest, address)

    def step(_cpu, _address, _size, _data):
        nonlocal instructions
        instructions += 1

    cpu.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, touch, begin=TOP - STACK, end=TOP - 1)
    cpu.hook_add(u.UC_HOOK_CODE, step)
    try:
        cpu.emu_start(BASE + entry, STOP, count=10_000_000)
    except u.UcError as error:
        raise RuntimeError(f"{arch} {name}: {error} at {cpu.reg_read(pc):#x}") from None
    if cpu.reg_read(pc) != STOP or cpu.reg_read(sp) != TOP:
        raise SystemExit(f"{arch} {name}: did not return with a balanced stack")
    counts = {"stack_accesses": accesses, "stack_depth": TOP - lowest, "instructions": instructions}
    return counts, cpu.reg_read(result) & MASK, bytes(cpu.mem_read(DATA, len(data)))


def execute(arch, image, entry, case):
    reference, count, _ = (CASES | SCALE)[case]
    data = initial(case)
    counts, result, final = emulate(arch, case, image, entry, data, count)
    expected = reference(data, count)
    if result != expected or final != data:
        raise SystemExit(f"{arch} {case}: wrong result {result:#x}, expected {expected:#x}")
    return counts


def allocations(arch, case, passes, path, code):
    def total(rounds):
        _, body, log = compile_case(arch, case, passes, "build", rounds, path, COUNTER)
        if body != code:
            raise SystemExit(f"{arch} {case}: allocation probe changed the object")
        lines = log.splitlines()
        return [int(line.removeprefix(f"allocation {kind} "))
                for line, kind in zip(lines, ("calls", "bytes"), strict=True)]

    # Subtract startup, construction of the inputs and file output.
    first, last = total(2), total(6)
    calls, size = ((b - a) / 4 for a, b in zip(first, last))
    return {"allocations": round(calls), "allocated_bytes": round(size)}


def inspect(arch, case, label, passes, directory, count):
    """Collect every deterministic measurement for one configuration."""
    stem = f"{arch}-{case}-{label}"
    _, code, _ = compile_case(arch, case, passes, "build", 1, directory / f"{stem}.o")
    row, bodies = sections(code)
    row["stack_sites"] = sum(code_counts(arch, body)[1] for body in bodies)
    layout, image, _ = compile_case(arch, case, passes, "image", 1, directory / f"{stem}.img")
    row.update(execute(arch, image, layout["entry"], case))
    if count:
        row.update(allocations(arch, case, passes, directory / f"{stem}.count", code))
    row["entry"] = layout["entry"]
    return row, code


def inspect_all(targets, cases, configs, directory, counted):
    rows, objects = {}, {}
    # Emulator hooks run in Python, so threads would take turns.
    with ProcessPoolExecutor(os.cpu_count()) as pool:
        jobs = {(arch, case, label): pool.submit(inspect, arch, case, label, passes, directory,
                                                 label in counted)
                for arch in targets for case in cases for label, passes in configs.items()}
        try:
            for key, job in jobs.items():
                rows[key], objects[key] = job.result()
        except BaseException:
            pool.shutdown(cancel_futures=True)
            raise
    for arch in targets:
        for case in cases:
            for name, label in (("library", "standard"), ("library fast", "fast"), ("library full", "full")):
                _, code, _ = compile_case(arch, case, (name,), "build", 1, directory / "library.o")
                if (arch, case, label) in objects and code != objects[arch, case, label]:
                    raise SystemExit(f"the {label} passes differ from those in pipeline.coil")
    return rows, objects


def native_mean(case, images, rounds, directory):
    return fmean(native(case, path, entry, rounds, directory) for path, entry in images)


def native(case, path, entry, rounds, directory):
    """Time one process on the build host and check its result."""
    reference, _, count = CASES[case]
    data = initial(case)
    result, final, elapsed = time_image(RUNNER, path, entry, data, count, rounds, directory)
    if result != reference(data, count) or final != data:
        raise SystemExit(f"{case}: wrong native result")
    return elapsed


def time_image(runner, path, entry, data, count, rounds, directory):
    """Return the unsigned result, the final data and the nanoseconds per call."""
    buffer = directory / "data"
    buffer.write_bytes(data)
    out = subprocess.check_output([runner, path, str(entry), buffer, str(count), str(rounds)], text=True)
    result, elapsed = out.split()
    return int(result) & MASK, buffer.read_bytes(), float(elapsed)


def callgrind(arch, case, lists, mode, rounds, directory):
    """Count host instructions between each pair of clock reads in one process."""
    profiles = directory / f"{case}-{mode}"
    profiles.mkdir()
    command = ["valgrind", "--quiet", "--tool=callgrind", "--dump-before=clock_gettime*",
               f"--callgrind-out-file={profiles / 'part'}", BUILDER, arch, case, lists, mode,
               str(rounds), directory / f"{case}-{mode}.o"]
    names = [line.split()[0] for line in subprocess.check_output(command, text=True).splitlines()]
    counts = []
    for i in range(1, len(list(profiles.iterdir()))):
        text = (profiles / f"part.{i}").read_text()
        counts.append(int(text.split("\nsummary: ", 1)[1].split("\n", 1)[0]))
    return names, counts


def build_instructions(pool, arch, cases, configs, directory):
    """Count host instructions per build. Load on the host has no effect."""
    lists = ";".join(",".join(passes) or "none" for passes in configs.values())
    jobs = {case: pool.submit(callgrind, arch, case, lists, "builds", 2, directory) for case in cases}
    builds = {}
    for case, job in jobs.items():
        _, counts = job.result()
        # A warm-up build and a measured one each start with a clock read.
        if len(counts) != 3 * len(configs):
            raise SystemExit(f"{case}: expected three clock reads per build")
        builds.update({(case, label): n for label, n in zip(configs, counts[2::3], strict=True)})
    return builds


def stage_instructions(pool, arch, cases, directory):
    passes = ",".join(FULL)
    jobs = {case: pool.submit(callgrind, arch, case, passes, "stages", 2, directory) for case in cases}
    stages = {}
    for case, job in jobs.items():
        names, counts = job.result()
        # Every second part starts at the clock read before a stage.
        if len(counts) != 2 * len(names):
            raise SystemExit(f"{case}: expected two clock reads per stage")
        stages.update({(case, name): n // 2 for name, n in zip(names, counts[1::2])})
    return stages


def leave_out(pool, cases, directory):
    """Build and run every workload without one pass of the full level at a time."""
    configs = {"full": FULL} | {name: tuple(p for p in FULL if p.split(":")[0] != name)
                                for name in FULL if ":" not in name and name != "schedule"}
    rows, _ = inspect_all(TARGETS, cases, configs, directory, ())
    builds = build_instructions(pool, "x86_64", cases, configs, directory)

    def ratio(name, value):
        return f"{geometric_mean(value(case, name) / value(case, 'full') for case in cases):.3f}"

    table("Without one pass of the full level", ["without", "compile work", *(f"executed, {t}" for t in TARGETS), "bytes, x86_64"],
          [[name, ratio(name, lambda case, label: builds[case, label]),
            *(ratio(name, lambda case, label, t=t: rows[t, case, label]["instructions"]) for t in TARGETS),
            ratio(name, lambda case, label: rows["x86_64", case, label]["text"])]
           for name in configs if name != "full"])


def measure_times(arch, cases, configs, samples, directory, runtime):
    """Interleave configurations so drift on the host affects each alike."""
    times = {}
    for case in cases:
        labels = list(configs)
        rounds, loops, images = {}, {}, {}
        for label in labels:
            stem = directory / f"{arch}-{case}-{label}"
            # The unmeasured first run sets a round count of a few milliseconds.
            row, _, _ = compile_case(arch, case, configs[label], "build", 1, Path(f"{stem}.time"))
            rounds[label] = max(2, 6_000_000 // row["build"])
            times[case, label] = {"build": [], "growth": [], "rss": []}
            if runtime:
                images[label] = []
                for at in PLACEMENTS:
                    path = Path(f"{stem}.{at}.img")
                    row, _, _ = compile_case(arch, case, configs[label], "image", at, path)
                    images[label].append((path, row["entry"]))
                loops[label] = max(2, int(2e6 // native_mean(case, images[label], 2, directory)))
                times[case, label]["run"] = []
        for i in range(samples):
            shift = i * len(labels) // samples
            for label in labels[shift:] + labels[:shift]:
                out = times[case, label]
                stem = directory / f"{arch}-{case}-{label}"
                path = Path(f"{stem}.time")
                row, code, _ = compile_case(arch, case, configs[label], "build", rounds[label], path)
                if code != Path(f"{stem}.o").read_bytes():
                    raise SystemExit(f"{arch} {case} {label}: output changed between samples")
                out["build"].append(row["build"])
                # One build per process, so leftovers of earlier rounds do not count.
                row, _, _ = compile_case(arch, case, configs[label], "build", 1, path)
                out["growth"].append(row["growth"])
                out["rss"].append(row["rss"])
                if runtime:
                    out["run"].append(native_mean(case, images[label], loops[label], directory))
                if label in LIMITED:
                    row, _, _ = compile_case(arch, case, configs[label], "stages", rounds[label], path)
                    for name, value in row.items():
                        out.setdefault("stage " + name, []).append(value)
    return times


def spread(values, scale=1.0):
    if len(values) < 2:
        return f"{values[0] / scale:.1f}"
    low, _, high = quantiles(values, n=4, method="inclusive")
    return f"{median(values) / scale:.1f} [{low / scale:.1f}–{high / scale:.1f}]"


def change(value, base):
    return f"{(value / base - 1) * 100:+.1f}%" if base else ("0" if not value else "new")


def table(title, header, body):
    print(f"\n{title}\n")
    print("| " + " | ".join(header) + " |")
    print("| --- |" + " ---: |" * (len(header) - 1))
    for row in body:
        print("| " + " | ".join(map(str, row)) + " |")


def print_programs(arch, cases, configs, rows, times, builds):
    for case in cases:
        base = rows[arch, case, "standard"]
        body = []
        for label in configs:
            row = rows[arch, case, label]
            line = [label]
            if times:
                sample = times[case, label]
                line.append(spread(sample["build"], 1000))
                # Compare medians. The quartiles show how far to trust them.
                line.append(change(median(sample["build"]), median(times[case, "standard"]["build"])))
            if builds:
                line.append(change(builds[case, label], builds[case, "standard"]))
            line += [row["text"], row["object"] - row["text"], row["stack_accesses"],
                     row["stack_depth"], row["instructions"],
                     change(row["instructions"], base["instructions"])]
            if times and "run" in times[case, label]:
                line.append(spread(times[case, label]["run"]))
            body.append(line)
        header = ["passes"] + (["build µs", "Δ build"] if times else [])
        header += ["Δ build instructions"] if builds else []
        header += ["text", "other bytes", "stack accesses", "stack depth", "executed", "Δ executed"]
        if times and "run" in times[case, "standard"]:
            header.append("run ns")
        table(f"{arch} {case}", header, body)


def print_stages(cases, times, stages):
    names = ("verify", *FULL, "plan", "emit", "link", "hash", "lookup")
    if times:
        table("Stage medians with every pass enabled, µs per module. `plan` repeats work inside "
              "`emit`. `lookup` includes `hash`.", ["stage", *cases],
              [[name, *(spread(times[case, "full"]["stage " + name], 1000) for case in cases)]
               for name in names])
        table("Memory per process, KiB. Growth excludes startup and input construction.",
              ["passes", *cases],
              [[f"{label} {kind}", *(round(median(times[case, label][kind])) for case in cases)]
               for label in LIMITED for kind in ("rss", "growth")])
    if stages:
        table("Host instructions per stage and module with every pass enabled", ["stage", *cases],
              [[name, *(f"{stages[case, name]:,}" for case in cases)] for name in names])


def output(*command):
    try:
        return subprocess.check_output(command, text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def environment():
    cpu = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
                if line.startswith("model name")), platform.machine())
    coil = os.environ.get("COIL", "coil")
    return dict(armature=output("git", "rev-parse", "HEAD"),
                dirty=bool(output("git", "status", "--porcelain")),
                coil=output(coil, "targets").splitlines()[0], cpu=cpu, cpus=os.cpu_count(),
                kernel=platform.release(), cc=output("cc", "--version").splitlines()[0],
                python=platform.python_version(), unicorn=u.__version__, capstone=capstone.__version__)


def record(rows):
    lines = ["# Generated by scripts/bench-costs.sh --record. Lower is better in every column.",
             "# target case passes " + " ".join(COLUMNS)]
    lines += [" ".join(map(str, (*key, *(row[name] for name in COLUMNS)))) for key, row in rows.items()]
    LIMITS.write_text("\n".join(lines) + "\n")


def recorded():
    limits = {}
    for line in LIMITS.read_text().splitlines():
        if not line.startswith("#"):
            arch, case, label, *values = line.split()
            limits[arch, case, label] = dict(zip(COLUMNS, map(int, values), strict=True))
    return limits


def regressions(rows, limits):
    if rows.keys() != limits.keys():
        return [f"measured and recorded configurations differ: {sorted(rows.keys() ^ limits.keys())}"]
    failures = []
    for key, row in rows.items():
        for name in COLUMNS:
            limit = limits[key][name]
            if row[name] > limit * HEADROOM.get(name, 1):
                failures.append(f"{' '.join(key)}: {name} increased from {limit} to {row[name]}")
    return failures


def ratio_failures(pool, rows, cases, directory):
    """Compare geometric means against the numbers recorded for other compilers."""
    builds = {}
    if platform.machine() == "x86_64":
        counted = build_instructions(pool, "x86_64", [*COUNTED, *cases], {"standard": LIBRARY}, directory)
        builds = {case: n for (case, _), n in counted.items()}
    programs = {key: (row["text"], row["instructions"]) for key, row in rows.items()}
    reference, limits = ratios.load()
    found = ratios.means(programs, builds, reference)
    same = environment()["coil"] == reference.toolkit
    # Half the recorded limit must fail, whatever the code costs now.
    halved = {label: limit / 2 for label, limit in limits.items()}
    if len(ratios.compare(found, halved, same)) != len(found):
        raise SystemExit("the limits missed a doubled ratio")
    return ratios.compare(found, limits, same)


def main():
    parser = argparse.ArgumentParser(prog="scripts/bench-costs.sh", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--target", choices=TARGETS,
                        help="time compilation for this target. Programs are timed on a matching host")
    parser.add_argument("--case", choices=CASES, action="append", help="default: all fifteen workloads")
    parser.add_argument("--samples", type=int, default=5, help="fresh processes per measurement")
    parser.add_argument("--instructions", action="store_true",
                        help="count host instructions with Callgrind instead of taking timings")
    parser.add_argument("--json", type=Path, help="also save every sample and the environment")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="validate all targets and compare deterministic costs with costs.txt and ratios.txt")
    mode.add_argument("--record", action="store_true", help="replace costs.txt with the current costs")
    mode.add_argument("--without", action="store_true",
                      help="leave out one pass of the full level at a time, on all targets")
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("samples must be positive")
    if (args.check or args.record) and (args.case or args.target or args.instructions or args.json):
        parser.error("--check and --record always cover every target and workload, without timings")
    configs = configurations()
    cases = args.case or list(CASES)
    limited = LIMITED
    with tempfile.TemporaryDirectory(dir="target") as tmp, \
            ThreadPoolExecutor(os.cpu_count()) as pool:
        directory = Path(tmp)
        if args.check or args.record:
            rows, _ = inspect_all(TARGETS, cases, configs, directory, limited)
            kept = {key: row for key, row in rows.items() if key[2] in limited}
            if args.record:
                record(kept)
            limits = recorded()
            failures = regressions(kept, limits)
            if failures:
                raise SystemExit("\n".join(failures))
            # One stack access above the recorded limit must fail, even when
            # the measured code has improved since.
            key = next(iter(limits))
            worse = {**limits, key: {**limits[key], "stack_accesses": limits[key]["stack_accesses"] + 1}}
            if len(regressions(worse, limits)) != 1:
                raise SystemExit("the limits missed an extra stack access")
            checked = ""
            if args.check:
                failures = ratio_failures(pool, kept, cases, directory)
                if failures:
                    raise SystemExit("\n".join(failures))
                checked = ", and so did the ratios against Cranelift and GCC"
            print(f"{len(rows)} programs returned the reference result on {len(TARGETS)} targets. "
                  f"{len(kept)} sets of size, stack and allocation limits passed{checked}.")
            return
        if args.without:
            leave_out(pool, cases, directory)
            return
        host = platform.machine()
        arch = args.target or host
        if arch not in TARGETS:
            parser.error(f"unsupported host {host}, choose a --target")
        rows, _ = inspect_all([arch], cases, configs, directory, limited)
        times = builds = stages = None
        if args.instructions:
            builds = build_instructions(pool, arch, cases, configs, directory)
            stages = stage_instructions(pool, arch, cases, directory)
        else:
            times = measure_times(arch, cases, configs, args.samples, directory, arch == host)
    facts = environment()
    print("\n".join(f"{name}: {value}" for name, value in facts.items()))
    if times:
        print(f"Medians of {args.samples} fresh processes with [first–third quartile].")
    print_stages(cases, times, stages)
    print_programs(arch, cases, configs, rows, times, builds)
    table("Allocator calls and requested bytes per module build", ["passes", *cases],
          [[label, *(f"{rows[arch, case, label]['allocations']} / "
                     f"{rows[arch, case, label]['allocated_bytes']:,}" for case in cases)]
           for label in limited])
    if args.json:
        def named(values):
            return {" ".join(key): value for key, value in (values or {}).items()}
        args.json.write_text(json.dumps(dict(
            environment=facts, target=arch, samples=args.samples, passes=configs, programs=named(rows),
            times_ns=named(times), host_instructions=named(builds), stage_instructions=named(stages)),
            indent=1) + "\n")


if __name__ == "__main__":
    main()
