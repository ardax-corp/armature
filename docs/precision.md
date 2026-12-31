# Measuring field promotion and direct calls

On Linux x86-64, use Python 3.10+, GNU binutils, a C11 compiler and a
linker supporting GNU `--wrap`. Set `COIL` to the compiler executable and
`COIL_STDLIB` to the standard library source directory if they are outside
`.tools/coil` (or PATH) and `../coil-stdlib/src`. From the checkout, run

```sh
scripts/bench-precision.py
```

Read the console summary or inspect `target/precision.json` for samples,
medians, median absolute deviations (MAD), object hashes and build details.
Use `--profile release` for a shorter run or `--output FILE` to keep multiple
reports. CI uses a short run for correctness only.

### Compare validation costs

Run `scripts/bench-precision.py --compare-passes --repeat 7` to compile
the SSA case two ways. The `steps` rows time `transform_graph` with
`promote_graph_slots`, preceded for calls by `FieldCall.rewrite`. The
`ssa` rows use `promote_checked_graph` or `FieldCall.rewrite_and_promote`.
The latter path reuses inferred widths and checks the intermediate caller
once. Both validate inputs and any rebuilt graph. Each `steps` object
must match the corresponding `ssa` object byte for byte, so the program
runs just once per SSA sample. The reported ratio is the median of paired
combined and separate pass times. Values below 100% favor the combined
path. Check the variability in the JSON before acting on a small difference.

## Choosing a case

Each [input graph](../testing/precision.coil) runs first with ordinary stack
storage (`stack`) or with [field promotion](typed.md#promoting-stack-fields-to-ssa)
enabled (`ssa`). The driver alternates order between trials.

* `single` saves 24 I32/F32 pairs across a callback that clears the original
  array, then reduces them in either order. `wide` explicitly widens values
  to F64 and rounds the result back to F32. Compare each against its own
  reference because they have different rounding contracts.
* `carried` updates a counter and F32 sum across a loop backedge.
* `call1` and `call8` pass one or eight pairs to a fixed callee. The SSA
  version creates a second entry taking individual fields, rewrites the
  caller and promotes the private slot. Both versions include the public
  pointer entry. Both entries use the platform calling convention.
  Eight pairs exceed the available argument registers.

## What the counters cover

The [compiler driver](../benchmarks/precision.coil) packages Armature in
development and release modes with `--fold-calls off`. Each mode uses the
same target settings. Definition time covers declarations, optional passes
and defining all functions in a fresh module. It excludes constructing
inputs, opening the target, finishing the object, linking and file I/O.
Transform time is the portion spent running the passes, including validation
and any specialization. Each sample checks all emitted objects for equality
with the first object for that case and mode.

The [C harness](../benchmarks/precision.c) checks 128 inputs against a
reference before timing, checks callback effects and counts, and hashes
results during timing. Paired fingerprints must agree. Invocation time
includes the harness loop, fingerprint and, for reductions, restoring the
array. Peak RSS is Linux VmHWM for each full process including setup.
All variants are linked into one executable. The duplicate public pointer
symbol is localized in the specialized link input only.

Allocator wrappers count dynamic malloc, calloc, realloc and free requests
from linked objects during the timed loop. Requested bytes exclude allocator
overhead and calls internal to shared libraries. The precision fixtures have no
managed runtime. Retains, releases and copy-on-write counts are unavailable
(`null`). See [managed updates and exception cleanup](managed-costs.md) for those measurements.

## Baseline with separate passes

Armature `6ea8a7b`, AMD EPYC 9V74, x86-64 Linux, GCC 14.2.0 `-O2`,
Coil 0.1.0 executable SHA-256
`77f4c40d3e47e0ba539c0a4e49481c158df231145c919380c8278972ff9db366`.
One warmup and five measured samples per variant, each with 50 definition
batches and 200,000 invocations. Times show median ± MAD. Paired columns
list stack then SSA. Pass cost divides median SSA transform time by median
stack definition time.

| Build | Case | Definition µs | Pass µs | Pass cost | Invocation ns | Compiler KiB | Program KiB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| dev | single | 611.7 ± 28.1 / 805.6 ± 182.3 | 345.1 ± 55.1 | 56% | 130.1 ± 28.2 / 87.4 ± 10.9 | 9120 / 9544 | 664 / 664 |
| dev | wide | 680.9 ± 106.3 / 776.8 ± 65.3 | 341.8 ± 8.6 | 50% | 115.0 ± 2.0 / 88.2 ± 6.7 | 9104 / 9672 | 664 / 660 |
| dev | carried | 110.5 ± 10.1 / 232.8 ± 68.8 | 87.7 ± 20.1 | 79% | 246.8 ± 18.5 / 231.5 ± 11.2 | 8568 / 9328 | 664 / 664 |
| dev | call1 | 151.1 ± 14.1 / 270.6 ± 23.4 | 73.8 ± 5.9 | 49% | 3.5 ± 0.8 / 3.8 ± 0.6 | 8792 / 9496 | 664 / 664 |
| dev | call8 | 240.6 ± 5.8 / 844.1 ± 109.8 | 353.1 ± 46.7 | 147% | 10.1 ± 0.7 / 10.1 ± 2.9 | 8924 / 9520 | 664 / 664 |
| release | single | 1017.1 ± 13.1 / 1189.6 ± 136.1 | 481.2 ± 92.0 | 47% | 124.9 ± 13.9 / 112.9 ± 16.0 | 9176 / 9624 | 664 / 664 |
| release | wide | 652.7 ± 71.0 / 842.6 ± 53.0 | 316.6 ± 16.4 | 49% | 135.4 ± 11.2 / 96.4 ± 18.4 | 9104 / 9608 | 664 / 664 |
| release | carried | 133.1 ± 13.4 / 260.5 ± 40.2 | 88.5 ± 9.1 | 66% | 278.4 ± 16.3 / 250.2 ± 12.3 | 8656 / 9160 | 664 / 664 |
| release | call1 | 175.3 ± 49.0 / 330.9 ± 42.0 | 87.5 ± 6.6 | 50% | 4.2 ± 0.4 / 3.0 ± 0.3 | 8796 / 9600 | 664 / 660 |
| release | call8 | 329.6 ± 68.2 / 802.9 ± 79.1 | 384.2 ± 52.4 | 117% | 9.2 ± 1.8 / 8.1 ± 0.6 | 8812 / 9616 | 664 / 660 |

Both compiler builds emitted identical objects. All timed samples recorded
zero allocation requests, requested bytes and frees. Static counts below
cover all generated functions, including unused public entries. Code bytes
sum function symbol sizes without inter-function padding. Moves count MOV
instructions. Stack moves are the subset explicitly addressing RSP or RBP,
so they miss accesses through other pointers and include outgoing arguments.
Stack bytes estimate the deepest generated call chain from entry, including
pushes and nested return addresses, excluding the outer return address and
the external callback body. The estimator assumes these fixtures' fixed
frames and balanced prologues and epilogues.

| Case | Code bytes | Stack bytes | Moves | Stack moves | F32/F64 conversions | Calls |
| --- | --- | --- | --- | --- | --- | --- |
| single | 3569 / 2183 | 512 / 432 | 474 / 270 | 296 / 192 | 0 / 0 | 1 / 1 |
| wide | 3644 / 2258 | 512 / 432 | 463 / 259 | 296 / 192 | 26 / 26 | 1 / 1 |
| carried | 92 / 72 | 24 / 8 | 10 / 8 | 0 / 0 | 0 / 0 | 0 / 0 |
| call1 | 79 / 84 | 40 / 24 | 9 / 8 | 0 / 0 | 0 / 0 | 1 / 1 |
| call8 | 420 / 567 | 104 / 88 | 55 / 57 | 4 / 18 | 0 / 0 | 1 / 1 |

The pressure cases save 80 stack bytes and 1,386 code bytes each. The
eight-pair variant saves 16 stack bytes but adds 147 code bytes and 14
stack moves across the module. Its runtime benefit is uncertain. These
small inputs all exceed the proposed 5% development and 15% release budgets
for extra pass time. Reduced downstream work offsets part of the cost in
some cases. Keep both passes opt-in and measure representative applications
before choosing defaults. This single shared-host run cannot establish
timing thresholds or predict other ABIs.

## Checked promotion comparison

On the same CPU model and compiler version as the baseline, Armature
`697a2d2` ran the following command with no concurrent builds. Substitute
an allowed CPU number for 2 on your machine.

```sh
taskset -c 2 scripts/bench-precision.py --compare-passes --repeat 11
```

Each row gives median pass times in µs with median absolute deviations
across eleven samples. The ratio uses the paired samples before taking
the median. It can differ from the ratio of the displayed medians.

| Build | Case | Separate µs | Combined µs | Combined / separate |
| --- | --- | ---: | ---: | ---: |
| dev | single | 495.0 ± 110.1 | 360.2 ± 58.5 | 63.8% |
| dev | wide | 368.1 ± 40.1 | 357.7 ± 62.2 | 98.5% |
| dev | carried | 116.8 ± 50.7 | 114.8 ± 33.9 | 107.4% |
| dev | call1 | 103.5 ± 25.4 | 98.8 ± 56.3 | 80.7% |
| dev | call8 | 513.5 ± 249.3 | 479.9 ± 129.2 | 81.4% |
| release | single | 389.6 ± 91.0 | 280.8 ± 47.9 | 72.9% |
| release | wide | 316.1 ± 61.7 | 250.2 ± 13.2 | 77.9% |
| release | carried | 63.1 ± 7.4 | 62.7 ± 8.8 | 99.8% |
| release | call1 | 77.4 ± 15.1 | 65.8 ± 15.1 | 87.5% |
| release | call8 | 299.3 ± 58.8 | 278.2 ± 35.3 | 89.6% |

The combined pass reduced median paired time for both call fixtures
in this run. The carried loop saw essentially no change in release and
a small slowdown in development. With this much variability, measure
your own inputs before choosing a pipeline. Both paths emitted identical
objects. The combined pass still exceeded the proposed analysis budgets.
