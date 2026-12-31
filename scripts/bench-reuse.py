#!/usr/bin/env python3
"""Time raw local CSE, optionally compiling the same driver against an earlier src/."""
import argparse
import os
from pathlib import Path
from statistics import median
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CASES = ("tiny", "dynamic", "literal", "identity", "duplicate")


def measure(program, nodes):
    text = subprocess.check_output([program, str(nodes)], text=True)
    rows = {}
    for line in text.splitlines():
        case, *fields = line.split()
        size, kept, total, fn, graph = map(int, fields)
        if total < nodes or not 0 < kept <= size or min(fn, graph) <= 0:
            raise ValueError(line)
        rows[case] = (size, kept, fn / total, graph / total)
    if tuple(rows) != CASES:
        raise ValueError(text)
    return rows


def run(args, work):
    if any((p / "coil.toml").exists() for p in work.parents):
        raise SystemExit("choose a TMPDIR outside any Coil project")
    sources = {}
    if args.baseline:
        rev = subprocess.check_output(["git", "rev-parse", "--verify", "--end-of-options",
                                       args.baseline + "^{commit}"], text=True).strip()
        archive = subprocess.check_output(["git", "archive", "--format=tar", rev, "src"])
        (work / "archive").mkdir()
        subprocess.run(["tar", "-xf", "-", "-C", work / "archive"], input=archive, check=True)
        sources[rev[:10]] = work / "archive" / "src"
    sources["working"] = ROOT / "src"
    # Coil discovers module roots from the enclosing coil.toml even with
    # --root. Keep the driver and both compiler invocations outside the repo.
    shutil.copyfile("benchmarks/reuse.coil", work / "reuse.coil")
    compiler = os.getenv("COIL", ".tools/coil")
    coil = shutil.which(compiler)
    if not coil:
        raise SystemExit(f"compiler not found: {compiler}")
    coil = Path(coil).resolve()
    stdlib = Path(os.getenv("COIL_STDLIB", "../coil-stdlib/src")).resolve()
    flags = ["--release"] if args.release else []
    samples = {}
    for name, root in sources.items():
        subprocess.run([coil, "package", *flags, "--fold-calls", "off", "--root", root,
                        "--root", stdlib, "reuse.coil", "-o", work / name], cwd=work, check=True)
        samples[name] = []

    for i in range(args.samples):
        for name in (sources if i % 2 == 0 else reversed(sources)):
            sample = measure(work / name, args.nodes)
            if name == "working" and sample["identity"][1] != 1:
                raise ValueError("working tree failed to eliminate the identity chain")
            samples[name].append(sample)

    print(f"{args.samples} samples, median ± MAD ns/input node, output nodes per block")
    print(f"{'pass':<9} {'workload':<10}", *(f"{name:>27}" for name in sources))
    for index, label in [(2, "function"), (3, "graph")]:
        for case in CASES:
            row = []
            for runs in samples.values():
                counts = {run[case][:2] for run in runs}
                if len(counts) != 1:
                    raise ValueError(f"inconsistent node counts for {case}")
                size, kept = counts.pop()
                times = [run[case][index] for run in runs]
                center = median(times)
                mad = median(abs(t - center) for t in times)
                row.append(f"{center:8.2f} ± {mad:6.2f}  {size:3}→{kept:3}")
            print(f"{label:<9} {case:<10}", *row)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", metavar="REV")
    parser.add_argument("--release", action="store_true")
    parser.add_argument("--samples", type=int, default=7)
    parser.add_argument("--nodes", type=int, default=65536, help="minimum input nodes per sample per case")
    args = parser.parse_args()
    if args.samples < 1 or args.nodes < 1:
        parser.error("samples and nodes must be positive")
    os.chdir(ROOT)
    with tempfile.TemporaryDirectory(prefix="reuse-") as directory:
        run(args, Path(directory).resolve())
