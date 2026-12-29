"""Run each case in a fresh packaged process and inspect its exact output."""
import argparse
from pathlib import Path
import statistics
import subprocess
import tempfile

import capstone as cs


def stack_accesses(arch, code):
    if arch == "x86_64":
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        stack = cs.x86.X86_REG_RSP
    else:
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        stack = cs.arm64.ARM64_REG_SP
    decoder.detail = True
    count = 0
    decoded = 0
    for insn in decoder.disasm(code, 0):
        decoded += insn.size
        if insn.mnemonic != "lea" and any(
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
    if len(elapsed) != 4 or nodes <= 0 or min(elapsed) <= 0:
        raise ValueError(result.stdout)
    return nodes, [t / rounds for t in elapsed], rss, path.read_bytes()


def report(arch, case, samples, budget, path):
    nodes, _, _, code = sample(arch, case, 1, path)
    rounds = max(1, budget // nodes)
    times = []
    peaks = []
    for _ in range(samples):
        n, elapsed, rss, body = sample(arch, case, rounds, path)
        if n != nodes or code != body:
            raise ValueError(f"{arch} {case}: output changed between samples")
        times.append(elapsed)
        if rss is not None:
            peaks.append(rss)
    phases = [statistics.median(column) for column in zip(*times)]
    rss = str(max(peaks)) if peaks else "n/a"
    stack = stack_accesses(arch, code)
    timings = " ".join(f"{t:9.0f}" for t in phases)
    print(f"{arch:8} {case:9} {nodes:5} {rounds:6} {timings} {phases[-1]/nodes:8.1f}"
          f" {len(code):6} {stack:5} {rss:7}    n/a", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--nodes", type=int, default=50000, help="node budget per case per sample")
    args = parser.parse_args()
    if args.samples < 1 or args.nodes < 1:
        parser.error("samples and nodes must be positive")
    print(f"Median of {args.samples} samples, phase times in ns/function, peak RSS in KiB")
    print("target   case      nodes rounds    verify     alloc      emit     total  ns/node"
          "  bytes stack RSS_KiB allocs")
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        for case in ("diamonds", "nested", "carried", "calls", "series"):
            for arch in ("x86_64", "aarch64"):
                report(arch, case, args.samples, args.nodes, Path(tmp) / "code.bin")


if __name__ == "__main__":
    main()
