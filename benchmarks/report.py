"""Run each case in a fresh packaged process and inspect its exact output."""
import argparse
from pathlib import Path
import statistics
import subprocess
import tempfile

import capstone as cs

CASES = ("add5", "pressure", "constants", "diamonds", "nested", "carried", "arguments", "calls", "apply", "series", "checked", "delay2", "delay4", "delay6", "delay14",
         "const8", "const12", "const20", "call_loop")
STACK_FREE = ("add5", "delay2", "diamonds", "nested", "series", "checked",
              "const8", "const12", "const20", "constants")
LIMITS = Path(__file__).with_name("code-size.txt")



def stack_accesses(arch, code):
    if arch == "x86_64":
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        stack = cs.x86.X86_REG_RSP
    elif arch == "riscv64":
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        stack = cs.riscv.RISCV_REG_SP
    else:
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        stack = cs.arm64.ARM64_REG_SP
    decoder.detail = True
    count = 0
    decoded = 0
    for insn in decoder.disasm(code, 0):
        decoded += insn.size
        if arch == "x86_64" and insn.mnemonic in ("push", "pop"):
            count += 1
        elif insn.mnemonic != "lea" and any(
            op.type == cs.CS_OP_MEM and op.mem.base == stack for op in insn.operands
        ):
            count += 1
    if not code or decoded != len(code):
        raise ValueError(f"{arch}: disassembly stopped after {decoded}/{len(code)} bytes")
    return count


def sample(arch, case, rounds, path):
    result = subprocess.run(
        ["target/bench-graphs", arch, case, str(rounds), "target/bench-series.mir", path],
        check=True, stdout=subprocess.PIPE, text=True,
    )
    line, *status = result.stdout.splitlines()
    nodes, *elapsed = map(int, line.split())
    rss = int(status[0].split()[1]) if status else None
    if len(elapsed) != 8 or nodes <= 0 or min(elapsed) <= 0:
        raise ValueError(result.stdout)
    return nodes, [t / rounds for t in elapsed], rss, path.read_bytes(), Path(str(path) + ".ordered").read_bytes()


def allocation_calls(arch, case, rounds, path, code):
    def total(n):
        run = subprocess.run(
            ["target/count-graphs", arch, case, str(n), "target/bench-series.mir",
             str(path), "--allocations"], capture_output=True, text=True,
        )
        if run.returncode or not run.stderr.startswith("allocation calls "):
            raise ValueError(f"{arch} {case}: allocation probe failed: {run.stderr}")
        if path.read_bytes() != code:
            raise ValueError(f"{arch} {case}: allocation probe changed generated code")
        return int(run.stderr.removeprefix("allocation calls "))

    # Subtract fixed startup, graph construction, warmup and file IO.
    extra = max(10, rounds)
    delta = total(extra + 1) - total(1)
    if delta <= 0:
        raise ValueError(f"{arch} {case}: no allocation calls observed")
    return delta / extra


def report(arch, case, samples, budget, path, allocations):
    nodes, _, _, code, ordered = sample(arch, case, 1, path)
    rounds = max(1, budget // nodes)
    times = []
    peaks = []
    for _ in range(samples):
        n, elapsed, rss, body, scheduled = sample(arch, case, rounds, path)
        if n != nodes or code != body or ordered != scheduled:
            raise ValueError(f"{arch} {case}: output changed between samples")
        times.append(elapsed)
        if rss is not None:
            peaks.append(rss)
    phases = [statistics.median(column) for column in zip(*times)]
    rss = str(max(peaks)) if peaks else "n/a"
    stack = stack_accesses(arch, code)
    other = stack_accesses(arch, ordered)
    calls = (f"{allocation_calls(arch, case, rounds, path, code):.1f}"
             if allocations else "n/a")
    timings = " ".join(f"{t:9.0f}" for t in phases)
    print(f"{arch:8} {case:9} {nodes:5} {rounds:6} {timings} {phases[3]/nodes:8.1f}"
          f" {len(code):6} {len(ordered):7} {stack:5} {other:7} {rss:7} {calls:>8}", flush=True)

    return (len(code), stack), (len(ordered), other)


def regressions(name, actual, limits):
    for key, value, limit in zip(("bytes", "stack accesses"), actual, limits, strict=True):
        if value > limit:
            yield f"{name} {key} increased from {limit} to {value}"


def check_limits(rows):
    limits = {}
    for line in LIMITS.read_text().splitlines():
        if line.startswith("#"):
            continue
        arch, case, size, stack = line.split()
        if (arch, case) in limits:
            raise ValueError(f"duplicate limit for {arch} {case}")
        limits[arch, case] = int(size), int(stack)
    if rows.keys() != limits.keys():
        raise ValueError(f"benchmark and limit cases differ: {rows.keys() ^ limits.keys()}")
    failures = []
    for (arch, case), actual in rows.items():
        limit = limits[arch, case]
        if case.removesuffix("-ordered") in STACK_FREE and limit[1] != 0:
            failures.append(f"{arch} {case} must remain stack-free")
        failures.extend(regressions(f"{arch} {case}", actual, limit))
    # Exercise the detector with a real stack store. Give it enough byte
    # budget to ensure that stack traffic alone is sufficient to fail.
    for arch, store in (("x86_64", "48890424"), ("aarch64", "e00300f9"), ("riscv64", "2330a100")):
        code = bytes.fromhex(store)
        actual = len(code), stack_accesses(arch, code)
        if not list(regressions(arch, actual, (len(code), 0))):
            failures.append(f"{arch} failed to detect a deliberate spill")
    if stack_accesses("x86_64", bytes.fromhex("5058")) != 2:
        failures.append("x86_64 failed to count register saves and restores")
    if failures:
        raise SystemExit("\n".join(failures))
    print(f"{len(rows)} code size and stack limits passed. All deliberate spills detected.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--nodes", type=int, default=50000, help="node budget per case per sample")
    parser.add_argument("--allocations", action="store_true",
                        help="estimate Linux allocator calls per direct compile in a separate process")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="fail on larger code or more stack accesses")
    mode.add_argument("--record", action="store_true", help="replace code-size.txt with the current counts")
    args = parser.parse_args()
    if args.samples < 1 or args.nodes < 1:
        parser.error("samples and nodes must be positive")
    print(f"Median of {args.samples} samples, phase times in ns/function, peak RSS in KiB")
    print("target   case      nodes rounds    verify     alloc      emit     total    reused       ssa    bridge  schedule  ns/node"
          "  bytes ordered stack o_stack RSS_KiB allocs")
    rows = {}
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        for case in CASES:
            for arch in ("x86_64", "aarch64", "riscv64"):
                plain, ordered = report(arch, case, args.samples, args.nodes, Path(tmp) / "code.bin", args.allocations)
                rows[arch, case] = plain
                rows[arch, case + "-ordered"] = ordered
    if args.record:
        lines = ["# target case bytes stack_accesses"]
        for (arch, case), (size, stack) in sorted(rows.items(), key=lambda row: row[0][1].endswith("-ordered")):
            lines.append(f"{arch} {case} {size} {stack}")
        LIMITS.write_text("\n".join(lines) + "\n")
    if args.check:
        check_limits(rows)


if __name__ == "__main__":
    main()
