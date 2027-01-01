# What each graph pass costs and saves

Run one command on Linux to compile eight independent workloads with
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
- native run time of the program on a matching host
- allocator calls and requested bytes per build

Timings are medians over fresh processes with the first and third
quartile. The order of configurations rotates between samples. Each
timed build must produce the same object as the checked one.

## Baseline

These results are from revision `a885838` on a shared Intel Xeon host at
2.30 GHz with four CPUs and Linux 6.18.44. The tools were Coil
`0.1.0-a798e38240454edc10440a55feb22b78`, the standard library at
`0181c4a`, GCC 13.3.0, Python 3.13.18, Unicorn 2.1.4, Capstone 5.0.6 and
Valgrind 3.22.0. The commands were
`scripts/bench-costs.sh --samples 9` and `scripts/bench-costs.sh --instructions`.
The second table has newer rows for `tuples`, `pressure` and `calls`, taken
after values that do not fit got [split live ranges](design.md#split-live-ranges).
Those three take longer to compile than the first table shows.

Compile time per module for x86-64 in microseconds.

| Workload | none | standard | full |
| --- | ---: | ---: | ---: |
| arrays | 321 [316–331] | 532 [529–535] | 1,038 [1,020–1,043] |
| tuples | 278 [275–279] | 440 [430–443] | 516 [502–523] |
| tagged | 230 [225–233] | 407 [397–409] | 479 [474–482] |
| tiny | 1,485 [1,471–1,490] | 2,137 [2,120–2,153] | 2,486 [2,472–2,506] |
| large | 6,409 [6,384–6,427] | 7,125 [7,038–7,169] | 8,312 [8,252–8,348] |
| pressure | 318 [312–320] | 534 [529–542] | 612 [602–619] |
| calls | 358 [353–366] | 551 [538–553] | 620 [615–628] |
| locals | 157 [155–159] | 339 [337–339] | 415 [414–418] |

Code bytes and executed instructions for the same three configurations.

| Workload | x86-64 bytes | x86-64 executed | AArch64 executed | RV64 executed |
| --- | ---: | ---: | ---: | ---: |
| arrays | 308 / 276 / 548 | 721 / 669 / 419 | 666 / 627 / 422 | 721 / 682 / 590 |
| tuples | 302 / 299 / 290 | 422 / 421 / 418 | 421 / 420 / 417 | 520 / 519 / 516 |
| tagged | 260 / 244 / 228 | 659 / 615 / 595 | 565 / 521 / 501 | 687 / 643 / 623 |
| tiny | 2,125 / 1,353 / 1,353 | 1,105 / 840 / 840 | 1,011 / 866 / 866 | 1,297 / 1,128 / 1,128 |
| large | 5,863 / 3,797 / 3,794 | 2,065 / 1,628 / 1,627 | 2,066 / 1,548 / 1,547 | 1,904 / 1,386 / 1,385 |
| pressure | 1,038 / 1,035 / 942 | 1,047 / 1,046 / 1,005 | 594 / 571 / 548 | 695 / 672 / 631 |
| calls | 490 / 484 / 451 | 676 / 674 / 663 | 641 / 639 / 628 | 973 / 971 / 960 |
| locals | 232 / 213 / 173 | 539 / 458 / 383 | 576 / 491 / 418 | 560 / 475 / 402 |

The [limits file](../benchmarks/costs.txt) lists metadata, relocation,
stack and allocation counts for all three targets.

### Analysis cost budgets

[Issue #32](https://github.com/ardax-corp/armature/issues/32) proposed that
added analysis should cost under 5% in development and under 15% in
release. The Callgrind counts do not support either number as a threshold
for the whole pipeline.

- `standard` takes 19% more host instructions than `none` on `large` and
  35% to 84% more on the other workloads. These percentages cover the
  backend alone. A frontend's own work would make them smaller.
- `full` takes 14% to 23% more than `standard`, except 90% on `arrays`,
  where the vectorizer also creates more code to compile.
- Removing a pass that changes nothing in a workload still saves about 2%
  to 3% of the `standard` build, mostly the validation around the pass.
  Two such passes use up a 5% budget.

A limit per pass is more useful. Compare its row in the report with the
bytes, stack accesses and instructions it saves on the same workload.

### Where to look next

- On `tagged`, value reuse removes 44 executed instructions but the
  program runs about 15% slower on this host, with separate quartiles.
  The cause is not known.
- Native run time differs by less than the spread on `pressure` and
  `calls`.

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
