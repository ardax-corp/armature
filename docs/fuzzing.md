# Fuzzing

`scripts/fuzz.py` runs programs that nobody has tried before through every
random generator in the repository. The checks in [CI](../.github/workflows/ci.yml)
use the same generators with fixed seeds, so a failure there comes from the
change under test. This script looks for bugs that were already present.

It needs Linux on x86-64, the [local toolkit](../README.md#run-locally), the
[Python packages](differential.md) and the emulators and cross compilers that
CI installs.

```sh
# Ten minutes from a random first seed, on every core
scripts/fuzz.py --minutes 10

# The same 200 programs on every target, from two generators
scripts/fuzz.py --only matrix --only integers --seed 5000000 --count 200
```

| Generator | Programs | Compared with |
| --- | --- | --- |
| `matrix` | [Mixed-type graphs](differential.md#mixed-types-traps-and-rounding), also with optional CPU features and as WebAssembly in Node | Python interpreter |
| `integers` | [Integer graphs](differential.md#what-is-checked) | Python interpreter |
| `loops` | [Counted loops](counted-loops.md#cost-and-testing), also on RV64 with V | Their scalar form |
| `searches` | [Search loops](search-loops.md#cost-and-testing), also on RV64 with V | Their scalar form |
| `pairs` | [Loops over two arrays and copies](search-loops.md#cost-and-testing), also on RV64 with V | Their scalar form |
| `signatures` | [Calls that mix vectors, scalars and records](vectors.md), with a stack walk | C compiler |
| `owners` | Typed programs over owned handles, with every host call failing in turn | Interpreter in the test host |
| `ranges` | Chains of checked arithmetic, on x86-64 only | Interpreter in the test host |

The first two also generate code for Windows and both macOS targets, which
[the emulator](differential.md#windows-and-macos) runs on Linux. The others need
a C compiler for the target and cover Linux only.

The time is shared between them, with half of it for `matrix`. Each batch
runs on one target and the next batch on another. With `--count` every seed runs
on every target. The first two also run the
[allocation checker](differential.md#symbolic-allocation-checks) on each Linux program.

## Findings

A wrong result, a compiler error or panic, a crash, and a hang are all
findings. When one program stops a whole batch, the script splits the batch
until it has the seed. Findings with the same kind of mismatch or the same
message form a group, and the first one in each `matrix` and `integers`
group is reduced. `target/fuzz/summary.md` lists the groups, each with the
command that repeats it, for example:

```sh
scripts/fuzz.py --only matrix --arch aarch64 --seed 5000123 --count 1
```

A generator can be wrong as well. Suspect it first when every target and
every pipeline fails in the same way. After a fix, add the reduced program to
the fixed cases of the generator or to the tests of the component.

## Nightly run

The [Fuzz workflow](../.github/workflows/fuzz.yml) runs for an hour on main
every night. Each run starts a million seeds after the previous one. A
night with findings fails, keeps the report for 30 days as the `findings`
artifact and opens one issue per group with the label `fuzzing`, at most
five a night. A group that already has an open issue gets no second one.
Close the issue with the fix, and a later failure opens a new one.

To fuzz a branch, start the workflow by hand from the Actions page with that
branch, a length in minutes and optionally a first seed. Only runs on main
open issues.

## Adding a generator

Add a class to `GENERATORS` in [the script](../scripts/fuzz.py). Its `check`
method takes a target and a seed, and raises `Failure` with the message. A harness that
checks many seeds in one process can print the failure line of
[matrix.py](../testing/matrix.py) and use the `Graphs` class. The program
must depend on nothing but the seed, which can be larger than 2³¹.
