# What each graph pass costs and saves

Run one command on Linux to compile fifteen independent workloads with
every graph pass turned on and off. A second command
[compares the results with Cranelift, GCC and Clang](#compare-with-other-compilers),
and a third does so for [62 small kernels](#compare-kernels).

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
| `--check` | Compare deterministic costs on all three Linux targets with the [recorded limits](../benchmarks/costs.txt), and on x86-64 hosts check the [ratios against other compilers](#recorded-ratios). The ratios need Valgrind |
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
| `probe` | Lookups in an open-addressing hash table |
| `interpreter` | A bytecode loop with eight registers and nine opcodes |
| `sort` | Heap sort of signed words |
| `parser` | Signed decimal numbers from bytes |
| `matrix` | An F64 matrix product |
| `search` | Every match of a short needle in a text |

The first nine are kernels that each stress one part of the backend. The
last six are small programs of a kind that clients compile.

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

They cover the kernels. Compile time per module for x86-64 in
microseconds.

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

### Where compile work goes

The target for compile work was 1.5 times Cranelift's instructions over the
scorecard and no workload above 2. The larger inputs are close to the first
number. The fifteen small workloads are at about 2.2, and these profiles show
why. They are Callgrind counts of a `standard` build, without reading the
input.

- **Memory management takes 33% to 43%.** Coil allocates arrays and most
  records one by one, counts the references to each and frees it when the
  last one goes. In `tuples` that is 1.3 of 3.0 million instructions. An
  empty array costs about 790 from allocation to release. Cranelift keeps its
  tables in a few arrays that it reuses for every function.
- **The second register plan takes 53% of `tuples`, 54% of `calls`, 63% of
  `recursion` and 65% of `pressure`.** A function with values that do not
  fit in registers is [planned twice](design.md#split-live-ranges), and the
  cheaper plan is used. These are the workloads furthest above 2.
- **The passes take 45% of a large module**, and no single one stands out.
  Dead code removal takes 9%, turning branches into selects 7.5%, the first
  check of the graph 6%, merging blocks 5% and the check after the rewrites
  4%.

To get further, either the second plan has to start from the results of the
first, or Coil has to allocate less. Rewriting a single pass will not do it.

### Where compile memory goes

A process that compiles 512 functions peaks at 32 MB. Of that, 18 MB are pages
of the executable itself, 12 MB are in use before compilation starts, mostly for
the input graphs, and compilation adds 1.2 MB. It adds 0.3 MB for 64 functions,
6.3 MB for 4,096 and 0.7 MB for one function of 5,000 blocks, so it grows with
the output. The target of 16 MB for the whole process is out of reach while the
program alone takes 18.

### Compiling on several threads

[define_scalar](parallel-scalar.md) compiles 512 functions with 25 to 37
blocks on four threads 2.5 times as fast as on one. The rest goes to handing
graphs and code over, to installing the results in order, and to the collector
of reference cycles, which runs on one thread.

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

## Compare with other compilers

```sh
scripts/bench-compare.sh
```

It compiles the same programs with Armature, Cranelift, GCC and Clang, and
takes about 90 seconds after the first build. It needs an x86-64 Linux host
with Rust, Valgrind, Clang, and GCC for x86-64, AArch64 and RV64. The other
compilers' versions of each workload are in
[C](../benchmarks/c) and in [Cranelift IR](../benchmarks/cranelift/src/workloads.rs).

| Option | Effect |
| --- | --- |
| `--case NAME` | Compare one workload. Repeat the option for more |
| `--samples 9` | Take more samples of each timing. The default is 5 |
| `--no-times` | Leave out the timings and peak memory |
| `--json FILE` | Also save every number |
| `--check` | Fail if a ratio is more than 1% above the recorded one |
| `--record` | Replace the [recorded ratios](../benchmarks/ratios.txt) |

### How the comparison is made fair

- Every output must return the reference result before it counts.
- Instructions are counted in the same emulator for all compilers. Run time
  is the mean of four [code placements](#code-placement-changes-run-time).
- Cranelift 0.139.1 uses `opt_level=speed` without its verifier. The
  compile cost starts at finished graphs or finished Cranelift IR and ends
  at an object with unwind tables.
- GCC and Clang use `-O2`. They keep each call and its ABI, also in tail
  position and in recursive functions, and do not
  vectorize loops or turn them into library calls, because the graphs do
  neither. Hardening that Ubuntu turns on by default is off. It costs GCC
  one more instruction per call on x86-64.
- GCC for RV64 emits no compressed instructions, because Armature has none.
- Code size includes constants and jump tables in read-only data.
- Peak memory is split at the start of compilation. The first number
  covers start-up and the input, the second what compilation adds.

### Results

Taken on 1 January 2027 from revision `e6458e7`, with the tools and the
kind of host of the [baseline](#baseline) and Clang 18.1.3. Ratios are geometric
means. Lower is better. `standard` and `full` are the configurations above.
Later changes keep more values in registers around calls and lower several of
these ratios. [ratios.txt](../benchmarks/ratios.txt) has the current ones.

| | Against | Nine kernels | Six programs | All |
| --- | --- | ---: | ---: | ---: |
| Compile work, `standard` | Cranelift | 3.30 | 2.65 | 3.02 |
| x86-64 executed, `standard` | GCC | 1.63 | 1.44 | 1.56 |
| x86-64 executed, `full` | GCC | 1.51 | 1.41 | 1.47 |
| x86-64 executed, Cranelift | GCC | 1.42 | 1.25 | 1.35 |
| x86-64 code size, `standard` | GCC | 1.28 | 1.17 | 1.24 |
| x86-64 run time, `standard` | Cranelift | 1.15 | 1.27 | 1.20 |
| AArch64 executed, `standard` | GCC | 1.66 | 1.49 | 1.59 |
| AArch64 code size, `standard` | GCC | 1.50 | 1.28 | 1.41 |
| RV64 executed, `standard` | GCC | 1.72 | 1.39 | 1.58 |
| RV64 code size, `standard` | GCC | 1.53 | 1.21 | 1.40 |

Instructions executed on x86-64, and compile work in millions of host
instructions.

| Workload | standard | full | Cranelift | GCC | Clang | Compile, standard | Compile, Cranelift |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| arrays | 669 | 419 | 584 | 385 | 328 | 3.38 | 1.29 |
| tuples | 421 | 418 | 329 | 225 | 239 | 3.59 | 0.96 |
| tagged | 615 | 595 | 489 | 383 | 430 | 2.19 | 0.93 |
| tiny | 840 | 840 | 839 | 477 | 455 | 18.12 | 7.46 |
| large | 1,628 | 1,627 | 1,426 | 1,437 | 2,204 | 85.39 | 20.04 |
| pressure | 1,046 | 1,005 | 1,205 | 751 | 1,142 | 12.10 | 4.03 |
| calls | 674 | 663 | 691 | 541 | 546 | 6.58 | 1.87 |
| recursion | 2,282 | 2,282 | 2,671 | 1,250 | 1,358 | 3.25 | 0.58 |
| locals | 458 | 383 | 197 | 181 | 165 | 1.96 | 0.59 |
| probe | 1,668 | 1,645 | 1,213 | 1,051 | 1,021 | 2.10 | 0.86 |
| interpreter | 1,701 | 1,483 | 1,852 | 1,148 | 1,117 | 7.11 | 2.19 |
| sort | 4,298 | 4,298 | 2,602 | 2,902 | 2,045 | 4.00 | 1.68 |
| parser | 1,203 | 1,203 | 1,295 | 1,145 | 1,439 | 2.25 | 0.85 |
| matrix | 2,607 | 2,607 | 2,008 | 1,421 | 1,799 | 2.42 | 0.96 |
| search | 1,607 | 1,606 | 1,698 | 1,187 | 1,597 | 1.83 | 0.67 |

Larger inputs are modules of 64, 512 and 4,096 functions with 25 to 37
blocks each, and one function of about 5,000 blocks. Times are single builds on a
shared host. Revision `8a86b26` is the one before live ranges were split.

| Input | `8a86b26` ms | `e6458e7` ms | Cranelift ms | `e6458e7` MiB | Cranelift MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| 64 functions | 28 | 132 | 16 | 9.9 + 10.2 | 5.0 + 2.4 |
| 512 functions | 209 | 990 | 114 | 18.9 + 11.3 | 10.9 + 3.2 |
| 4,096 functions | 1,636 | 7,744 | 1,432 | 94.1 + 14.5 | 56.1 + 9.8 |
| 5,000 blocks | 67 | 68 | 15 | 16.9 + 9.5 | 5.4 + 10.1 |

What stands out:

- Splitting live ranges had made modules of ordinary functions with a call
  four to five times more expensive to compile. This revision still has the
  problem. It is fixed since: the emitter skips the second plan where it
  cannot save a memory access
  ([issue #72](https://github.com/ardax-corp/armature/issues/72)). The 64
  functions now take 1.9 times the compile work of Cranelift.
- Memory for compilation barely grows with the module, but even the
  smallest one adds about 9 MiB. Start-up takes another 8 MiB, twice as
  much as in Cranelift's process.
- `sort`, `matrix` and `probe` are the programs furthest behind. They compute
  element addresses with separate multiplications.
- `recursion` costs the most to compile next to Cranelift, 5.6 times as much,
  although its output executes 15% fewer instructions.
- `interpreter` beats Cranelift, although Armature lowers a switch to a
  tree of comparisons and Cranelift to a jump table.

### Recorded ratios

[ratios.txt](../benchmarks/ratios.txt) holds the results of the other
compilers and the geometric means over all fifteen workloads. Compile work
for 64 functions and 5,000 blocks has a mean of its own. CI runs
`bench-costs.sh --check`, which builds only Armature and refuses a mean
more than 1% above the recorded one. Compilation runs the Coil runtime, so
its limit is 5% while the toolkit differs from the recorded one.

A [nightly workflow](../.github/workflows/compare.yml) runs the whole
comparison with `--check` and keeps the tables in its summary. Run
`scripts/bench-compare.sh --record` after an improvement, so that it cannot
be lost again, or to accept a higher cost. Give the reason for a
higher cost in the pull request.

## Compare kernels

`scripts/bench-kernels.sh` compares 62 small loops with GCC and Clang:
linear algebra and models, bytes, hashes, images, data structures and bits.
See [the kernels](kernels.md) for the list, the options and the rules.

Taken on 2 January 2027 from revision `ba851ad`, with the tools of the
baseline and Clang 18.1.3, on a 2.80 GHz Xeon. Ratios are geometric means, and lower is better.
*Scalar* is GCC `-O2` without vectorizing. *Strict* is the better of GCC and
Clang at `-O3`, and *relaxed* the same with `-ffast-math`.

| Family | x86-64 time, `standard` / scalar | x86-64 time, `full` / strict | x86-64 time, `full` / relaxed | AArch64 executed, `standard` / scalar | AArch64 executed, `full` / strict |
| --- | ---: | ---: | ---: | ---: | ---: |
| Models | 1.46 | 3.07 | 5.15 | 1.77 | 4.73 |
| Bytes and text | 1.45 | 2.72 | 2.75 | 1.54 | 3.64 |
| Hashes and ciphers | 1.50 | 1.73 | 1.73 | 2.08 | 2.48 |
| Images and signals | 1.84 | 6.64 | 7.02 | 1.74 | 13.31 |
| Data structures | 1.64 | 2.29 | 2.30 | 1.69 | 1.99 |
| Bits | 1.95 | 4.93 | 4.92 | 3.42 | 5.47 |
| Held back | 2.05 | 4.06 | 4.70 | 2.19 | 4.33 |
| Not held back | 1.54 | 3.13 | 3.48 | 1.89 | 4.47 |
| All | 1.63 | 3.29 | 3.69 | 1.94 | 4.44 |

### Largest gaps

How many times as long or as many instructions `full` takes as the better
compiler at `-O3`, without the kernels that are held back. The order is that
of the run time.

| Kernel | x86-64 time | x86-64 executed | AArch64 executed | What is missing |
| --- | ---: | ---: | ---: | --- |
| `clip_f32` | 17.1 | 13.1 | 10.1 | Float minimum and maximum. A float `Select` goes through integer registers |
| `hex_decode` | 16.3 | 15.0 | 31.1 | Packed `Select`, every second element, narrow results |
| `relu_f32` | 14.8 | 16.5 | 15.6 | As `clip_f32` |
| `fir_f32` | 11.3 | 14.0 | 15.3 | Inner loops of a fixed short length are neither unrolled nor packed |
| `max_i32` | 9.6 | 6.4 | 17.4 | One pass order. See below |
| `blur_u8` | 9.3 | 8.4 | 17.5 | Bytes widened, added and narrowed in a packed loop |
| `blend_u8` | 8.0 | 8.8 | 14.3 | As `blur_u8`, with products |
| `rotate_shifts` | 7.7 | 7.9 | 3.6 | Packed shifts by a constant on x86-64. See below |
| `power_f32` | 6.6 | 5.7 | 9.6 | Loads of interleaved pairs |
| `absolute_shifts` | 6.5 | 7.1 | 4.2 | As `rotate_shifts` |

Some gaps show on one target or under one rule only:

- On AArch64 `gray_u8` is 26.9 times behind, `popcount_loop` 16.7, `sad_u8`
  12.7, `saturating_add_u8` 12.6 and `dot_i8` 11.3. One instruction of the
  target does the work there: a load of three streams, a bit count, or a
  widening or saturating operation.
- With relaxed floats `matvec_f32` is 8.0 times behind, `dot_f32` 7.8 and
  `matmul_f32` 3.5, against 1.6, 1.0 and 1.6 with strict ones. A float total needs the
  client's permission to change the order of additions.

Three causes cost many kernels a little or a few a lot:

- **Loads are forwarded before equal values are merged.** Two loads
  from the same element stay apart if each computes its address. With
  another run of value reuse before load forwarding, `standard` executes 1.3%
  fewer instructions over all kernels on x86-64 and 1.7% on AArch64, and up
  to 17% on one. In `full`, both passes before the loop passes save 3.2%
  and 3.3%. `max_i32` then falls to a fifth, because the
  loop pass recognizes the maximum. No kernel gets worse. See
  [issue #79](https://github.com/ardax-corp/armature/issues/79).
- **Packed shifts on x86-64 fall back to one lane at a time,** even by a
  constant, for which SSE2 has an instruction. `full` is therefore slower
  than `standard` on `popcount_masks`, `byte_swap_shifts`, `parity_folds`
  and `bit_reverse_masks`, up to 2.5 times. See
  [issue #80](https://github.com/ardax-corp/armature/issues/80).
- **Scalar code is 1.6 times behind GCC's.** Addresses are multiplied out
  at each access and loops test at the top.

### Recorded kernels

[results.txt](../benchmarks/kernels/results.txt) holds the executed
instructions of every kernel on x86-64 and AArch64. CI runs
`bench-kernels.sh --check --armature-only` and refuses a kernel that
executes over 1% more than recorded, in `standard` or in `full`. The nightly
workflow also compiles the others, and fails if their numbers moved. Run
`scripts/bench-kernels.sh --record` after an improvement, so that it cannot
be lost again. Give the reason for a higher number in the pull request.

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
