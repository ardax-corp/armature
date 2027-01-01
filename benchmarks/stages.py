"""Count the host instructions used to compile one small graph, stage by stage."""
import argparse
from pathlib import Path
import subprocess
import tempfile

STAGES = (
    "fold_graph_constants", "propagate_branches", "bypass_jumps", "merge_blocks",
    "reduce_graph_divisions", "forward_graph_loads", "reuse_graph_values",
    "remove_dead_values", "reorder",
    "generate_graph",
)


def measure(binary, rounds, directory):
    code = directory / "body.bin"
    profile = directory / "callgrind.out"
    expected = None

    def run(stage, count, trace):
        nonlocal expected
        command = [binary, str(stage), str(count), code]
        if trace:
            command = ["valgrind", "--quiet", "--tool=callgrind",
                       f"--callgrind-out-file={profile}", *command]
        elapsed = int(subprocess.check_output(command, text=True))
        body = code.read_bytes()
        if expected is None:
            expected = body
        if not body or body != expected:
            raise ValueError(f"{STAGES[stage]} changed generated code")
        if not trace:
            return elapsed
        with profile.open() as source:
            for line in source:
                if line.startswith("summary:"):
                    return int(line.split()[1])
        raise ValueError("missing Callgrind instruction count")

    print(f"{'stage':24} {'ns/call':>12} {'instructions/call':>18}", flush=True)
    total = 0
    for index, name in enumerate(STAGES):
        elapsed = run(index, rounds, False)
        # Subtract startup, graph construction and the other stages, all
        # of which run exactly once regardless of the selected stage.
        baseline = run(index, 1, True)
        instructions = (run(index, rounds + 1, True) - baseline) / rounds
        if instructions <= 0:
            raise ValueError(f"{name} did not produce a positive count")
        total += instructions
        print(f"{name:24} {elapsed / rounds:12.0f} {instructions:18.0f}", flush=True)
    print(f"{'total':24} {'':12} {total:18.0f}")
    return expected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rounds", type=int, default=100)
    parser.add_argument("--output", type=Path, help="save the emitted x86-64 body for comparison")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        body = measure("target/bench-stages", args.rounds, Path(tmp))
        if args.output:
            args.output.write_bytes(body)
