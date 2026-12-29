"""Measure both linked AOT implementations on matched CPUs, alternating order."""
import os
import statistics
import subprocess
import sys

samples = int(sys.argv[1])
if samples < 2:
    raise SystemExit("use at least two samples")
cpus = sorted(os.sched_getaffinity(0))[:max(1, samples // 2)]
names = ("armature", "cranelift")
measurements = {name: [] for name in names}
print(f"fib(32) = 2178309, CPUs {cpus}, {samples} samples of 5 calls per backend")
for i in range(samples):
    os.sched_setaffinity(0, {cpus[(i // 2) % len(cpus)]})
    for name in names if i % 2 == 0 else names[::-1]:
        output = subprocess.check_output(["target/fib-" + name], text=True)
        wall, process = map(int, output.split())
        measurements[name].append((wall / 1e6, process / 1e6))
for col, label in enumerate(("wall", "process CPU")):
    print(label, "ms/call (median and interquartile range)")
    for name in names:
        values = [pair[col] for pair in measurements[name]]
        low, _, high = statistics.quantiles(values, method="inclusive")
        print(f"  {name:10} {statistics.median(values):.3f} [{low:.3f}, {high:.3f}]")
    ratios = [a[col] / c[col] for a, c in zip(*measurements.values(), strict=True)]
    print(f"  median paired Armature / Cranelift time: {statistics.median(ratios):.3f}")
