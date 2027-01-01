# What each graph pass costs and saves

Run one command on Linux to compile nine independent workloads with
every graph pass turned on and off.

```sh
python3 -m pip install unicorn==2.1.4 capstone==5.0.6
scripts/bench-costs.sh --json target/costs.json
```

It needs a C compiler and the [Coil toolkit](../README.md#run-locally).
The default run takes under a minute after the build. Use these options
to change what it measures.

| Option | Effect |
| --- | --- |
| `--case NAME` | Measure one workload. Repeat the option for more |
| `--target riscv64` | Time compilation for another target. Programs are only timed for the build host |
| `--samples 9` | Start more fresh processes per measurement. The default is 5 |
| `--instructions` | Count host instructions with Callgrind instead of taking timings. Results barely vary with load on the host |
| `--check` | Compare deterministic costs on all three Linux targets with the [recorded limits](../benchmarks/costs.txt) |
| `--record` | Replace the limits. Review the diff before committing it |

## What it measures

The [workloads](../testing/cost_cases.coil) are written the way a simple
frontend would emit them, with the redundancy left in.

| Workload | Contents |
| --- | --- |
| `arrays` | F32 multiply-add over three arrays and an ordered F32 dot product |
| `tuples` | Integer and F64 pairs returned across calls |
| `tagged` | A match over four kinds of tagged values |
| `tiny` | Many functions of a few instructions |
| `large` | One function with several hundred blocks |
| `pressure` | A loop that carries more values than there are registers |
| `calls` | Twelve calls per iteration with twelve values live across them |
| `recursion` | Two recursive calls behind an early return |
| `locals` | Accumulators in a private stack record |

A configuration is a list of passes. `none` runs no passes and `standard`
runs the [scalar pipeline](pipeline.md) with block scheduling. `-reuse`
removes one pass from `standard` and `+slots` adds one. `full` enables
every optional pass as well, including loop vectorization. Adding slot
promotion or dead-store elimination also adds offset folding, because
neither can see through unfolded addresses.

Before any number counts, every program runs in an emulator and must
return the result and leave the memory computed by an
[independent model](../benchmarks/cost_reference.py). The report then lists

- compile time for each stage and for the whole build
- peak resident memory, and its growth during compilation
- code bytes and the remaining object bytes, which are unwind tables,
  relocations, symbols and headers
- stack accesses, deepest stack use and instructions executed by the
  program under emulation
- native run time of the program on a matching host, as the mean of four
  [code placements](#code-placement-changes-run-time)
- allocator calls and requested bytes per build

Timings are medians over fresh processes with the first and third
quartile. The order of configurations rotates between samples. Each
timed build must produce the same object as the checked one.

## Baseline

These results are from revision `eb368e2` on a shared Intel Xeon host at
2.10 GHz with four CPUs and Linux 6.18.44. The tools were Coil
`0.1.0-a798e38240454edc10440a55feb22b78`, the standard library at
`0181c4a`, GCC 13.3.0, Python 3.13.18, Unicorn 2.1.4, Capstone 5.0.6 and
Valgrind 3.22.0. The commands were
`scripts/bench-costs.sh --samples 9` and `scripts/bench-costs.sh --instructions`.
The second table is newer than the first. It was taken after values that do
not fit got [split live ranges](design.md#split-live-ranges), and after
[calls and small leaf functions](design.md#registers-around-internal-calls)
got cheaper. `tuples`, `pressure` and `calls` take longer to compile than
the first table shows. The `recursion` workload is newer than that table.

Compile time per module for x86-64 in microseconds.

| Workload | none | standard | full |
| --- | ---: | ---: | ---: |
| arrays | 472 [463–492] | 754 [719–800] | 1,305 [1,261–1,331] |
| tuples | 393 [379–407] | 538 [482–580] | 564 [560–617] |
| tagged | 301 [276–320] | 503 [483–593] | 533 [481–550] |
| tiny | 1,863 [1,771–1,960] | 2,382 [2,343–2,558] | 2,625 [2,469–2,643] |
| large | 7,545 [6,984–7,656] | 7,524 [6,618–8,447] | 7,802 [7,136–7,814] |
| pressure | 472 [430–514] | 618 [600–623] | 616 [584–644] |
| calls | 501 [463–545] | 726 [660–903] | 744 [709–760] |
| locals | 225 [222–232] | 466 [404–586] | 487 [434–499] |

Code bytes and executed instructions for the same three configurations.

| Workload | x86-64 bytes | x86-64 executed | AArch64 executed | RV64 executed |
| --- | ---: | ---: | ---: | ---: |
| arrays | 292 / 276 / 548 | 712 / 660 / 413 | 657 / 618 / 416 | 700 / 661 / 576 |
| tuples | 274 / 271 / 260 | 286 / 285 / 282 | 291 / 290 / 287 | 302 / 301 / 298 |
| tagged | 260 / 244 / 228 | 659 / 615 / 595 | 505 / 461 / 441 | 547 / 503 / 483 |
| tiny | 1,741 / 1,353 / 1,353 | 817 / 552 / 552 | 723 / 578 / 578 | 625 / 456 / 456 |
| large | 5,858 / 3,792 / 3,789 | 2,062 / 1,625 / 1,624 | 2,063 / 1,545 / 1,544 | 1,897 / 1,379 / 1,378 |
| pressure | 1,038 / 1,035 / 942 | 1,047 / 1,046 / 1,005 | 594 / 571 / 548 | 695 / 672 / 631 |
| calls | 474 / 468 / 435 | 532 / 530 / 519 | 497 / 495 / 484 | 637 / 635 / 624 |
| recursion | 139 / 139 / 139 | 2,282 / 2,282 / 2,282 | 2,390 / 2,390 / 2,390 | 2,885 / 2,885 / 2,885 |
| locals | 232 / 213 / 173 | 539 / 458 / 383 | 576 / 491 / 418 | 560 / 475 / 402 |

The [limits file](../benchmarks/costs.txt) lists metadata, relocation,
stack and allocation counts for all three targets.

### Analysis cost budgets

[Issue #32](https://github.com/ardax-corp/armature/issues/32) proposed that
added analysis should cost under 5% in development and under 15% in
release. The Callgrind counts do not support either number as a threshold
for the whole pipeline.

- `standard` takes 14% to 31% more host instructions than `none`. On
  `large` it takes slightly fewer, because the smaller graph is cheaper to
  compile. These percentages cover the backend alone. A frontend's own
  work would make them smaller.
- `full` takes up to 14% more than `standard` and sometimes less, except
  71% more on `arrays`, where the vectorizer also creates more code to
  compile.
- Removing a pass that changes nothing in a workload saves at most 2% of
  the `standard` build. Passes return the blocks they leave alone, and
  only other blocks are [validated again](pipeline.md#validation-and-module-state).
  Load forwarding is the exception at 1% to 7%. It examines every memory
  access, so it costs most on `locals`.
- Time grows more than the instruction count on small modules. In a build
  of `tagged`, the passes add 19% more instructions and, in Callgrind's
  cache model, 20% more instruction cache misses and 29% more branch
  mispredictions. No single function accounts for them. Each pass runs
  its own code once over a few blocks.

A limit per pass is more useful. Compare its row in the report with the
bytes, stack accesses and instructions it saves on the same workload.

### Where to look next

- Native run time differs by less than the spread on `pressure` and
  `calls`.

### Code placement changes run time

An earlier baseline showed `tagged` about 15% slower with value reuse,
although it executes 44 fewer instructions. Reuse is not the cause. Moving
the same bytes of either program to another offset within 64 bytes changed
its run time by up to 40% between the best and the worst offset. Over all
64 offsets, the medians with and without reuse were within 2% of each
other. The 15% came from the single offset at which each image was loaded.

The report therefore runs every program at four offsets, 16 bytes apart,
and each sample is their mean. Do not draw conclusions from the run time of
one image, here or in another benchmark.

## Limits

- Choices inside the emitter have no switch, so the report cannot turn
  them off one at a time. Examples are immediates, addressing modes,
  loop registers and branch sizes.
- `plan` repeats register allocation that `emit` also performs, and
  `lookup` includes `hash`. Do not add these rows together.
- The stage table covers work on finished graphs. It excludes frontend
  work and the validation that a build runs between passes.
- Allocator counts cover `malloc`, `calloc` and `realloc`. Small objects
  that the Coil runtime serves from a pool do not appear individually.
  The requested bytes can differ by a few bytes between runs.
- Emulated instruction counts are not cycle counts.
- The workloads do not allocate. Use the [managed benchmarks](managed-costs.md)
  for retains, releases, copies and cleanup in generated programs.

CI runs `scripts/bench-costs.sh --check`, which covers only deterministic
numbers. Sizes, stack traffic and executed instructions may not increase.
Allocator counts may grow by 5%, since the toolkit contributes to them.
