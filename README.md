# Armature

Armature is a native compiler backend written in Coil. It compiles
functions with integers, booleans and [F32 and F64 values](docs/floating.md),
including [branches and loops](docs/blocks.md#floating-point-branches),
to raw machine code or linkable ELF64, Mach-O and COFF objects
with one or more C-callable functions. A Linux x86-64 host can emit all listed objects without
a cross-assembler, target SDK or linker.

See the [backend handoff](docs/backend-handoff.md) for design goals, remaining
work, research issues and verification steps for contributors.

| Target | First two integer arguments | Integer result | Object |
| --- | --- | --- | --- |
| `Target::SystemV64` (x86-64 System V) | RDI, RSI | RAX | ELF64 LE |
| `Target::Aapcs64` (AArch64 AAPCS64) | X0, X1 | X0 | ELF64 LE |
| [RV64 Linux lp64d](docs/riscv64.md) (typed APIs) | a0, a1 | a0 | ELF64 LE |
| [Windows x64](docs/modules.md#windows-x64) (experimental typed APIs) | RCX, RDX | RAX | COFF AMD64 |
| [macOS arm64](docs/modules.md#apple-silicon) (typed APIs) | X0, X1 | X0 | Mach-O 64 LE |
| [macOS x86-64](docs/modules.md#macos-x86-64) (typed APIs) | RDI, RSI | RAX | Mach-O 64 LE |

For source breakpoints, use DWARF maps on [Linux](docs/modules.md#linux-source-maps)
and [macOS](docs/modules.md#macos-source-maps), or [CodeView on Windows](docs/modules.md#windows-x64-source-maps).
The [archive driver](docs/coil.md#debug-a-coil-archive) selects the format with `--debug-lines`.
Object and Linux JIT clients can [describe local variables](docs/modules.md#inspect-local-variables)
in registers, stack slots or constants. DWARF can describe
[function pointers](docs/modules.md#inspect-function-pointers),
[untagged unions](docs/modules.md#inspect-untagged-unions) and
[tagged variants](docs/modules.md#inspect-tagged-variants) in memory.
Windows x64 supports [data and function pointers](docs/modules.md#windows-x64-data-and-function-pointers),
[records and unions](docs/modules.md#windows-x64-records-and-unions),
[tagged variants](docs/modules.md#windows-x64-tagged-variants),
[integer enums](docs/modules.md#windows-x64-integer-enums)
and [fixed arrays](docs/modules.md#windows-x64-fixed-arrays) in CodeView and linked PDBs.
For scalar functions and [control-flow graphs](docs/modules.md#inspect-branches-and-loops),
[watch values by ID at selected lines](docs/modules.md#inspect-allocated-values)
and let Armature find their locations. To keep locals visible while stepping
through instructions, request [statement ranges](docs/modules.md#step-through-a-statement)
or [track saved values across calls](docs/modules.md#step-over-a-call).
On Linux, inspect [suspended callers](docs/modules.md#inspect-a-suspended-caller)
in linked programs and [live JIT images](docs/jit.md#inspect-suspended-jit-callers).
Preserve [source locations](docs/blocks.md#preserve-source-locations-through-inlining) and [watched variables](docs/blocks.md#watch-variables-through-inlining) through inlining,
[step through an inlined statement](docs/blocks.md#step-through-an-inlined-statement),
[unwind an expanded Linux graph](docs/blocks.md#unwind-an-expanded-graph)
or [describe inlined calls](docs/modules.md#inspect-inline-calls) for a custom optimizer.
For system backtraces see [Linux DWARF unwind tables](docs/modules.md#linux-stack-walking),
[macOS compact unwind](docs/modules.md#macos-compact-unwind) and [Windows x64 stack walking](docs/modules.md#windows-x64-stack-walking).

## Compile a Coil function

The [experimental Coil adapter](docs/coil.md) can [cross-compile](docs/coil.md#cross-compile-a-coil-object) individual
functions using `int`, [`bool`](docs/coil.md#pass-booleans-from-c) and [`float`](docs/coil.md#compile-a-floating-point-loop) with branches, loops and [checked arithmetic](docs/coil.md#integer-traps)
to C-callable ELF, Mach-O and COFF objects.

```sh
scripts/coil-object.sh adapters/fixtures/integer.coil series x86_64 series.o
scripts/coil-object.sh adapters/fixtures/floating.coil blend_steps riscv64 blend.o
scripts/coil-object.sh adapters/fixtures/integer.coil series x86_64-windows windows.o
```

For several functions or separate compilation, the optional
[archive driver](docs/coil.md#compile-selected-functions-from-a-coil-archive)
selects optimized bodies from a trusted `.ccoil` file by name. Use
[`--jobs` and `--cache-dir`](docs/coil.md#reuse-archive-functions-and-compile-in-parallel)
to compile independent functions concurrently and reuse them across builds.
On Linux, compile [borrowed calls](docs/coil.md#compile-borrowed-callees-separately),
[region constructors](docs/coil.md#compile-a-region-child-separately)
and [numeric option providers](docs/coil.md#transfer-both-option-words-across-objects)
into separate objects. Both trapping and unwinding callers can
[import checked option tags](docs/coil.md#import-a-numeric-option-with-a-checked-tag).
For options that can return either raw or retained words, use [mixed imports](docs/coil.md#compile-a-mixed-option-provider-separately).
The [Linux shared library](docs/coil.md#compile-in-process-on-linux)
accepts native MIR from a C or Rust host process. The optional
[source driver](docs/coil.md#compile-from-source-without-creating-an-archive)
runs Coil's frontend and Armature together without an intermediate archive.
Both input modes support optional source breakpoints and unwind tables.
For temporary Coil objects, the archive emitter can generate a bounded
allocator for [class instances](docs/coil.md#build-class-instances-in-a-region)
and [enum trees](docs/coil.md#build-trees-in-a-region) in caller-owned storage.
The [mixed package experiment](docs/mixed.md) lets a separate Coil compiler
use Armature for selected scalar functions in a Linux executable, including
[functions returning up to sixteen fields](docs/mixed.md#return-multiple-scalar-fields)
and [scalar work after direct calls](docs/mixed.md#keep-leading-calls-in-coil).
Hosts can [get stack bounds for independent functions](docs/handoff.md#compile-independent-leaves-from-c)
or [compile direct calls as a group](docs/mixed.md#compile-functions-that-call-each-other)
with [stack bounds](docs/handoff.md#budget-the-stack-for-a-group-of-direct-calls)
and optional [failure propagation](docs/handoff.md#propagating-check-failures-129).
The [C example](examples/closed_text.c) installs the group in two JIT mappings.
For groups of functions, use `--typed --jobs 2` or set a
[thread budget](docs/handoff.md#compile-several-functions-in-parallel)
when compiling typed words to an object or a JIT image.
Repeated compilations can [reuse typed functions](docs/handoff.md#reuse-typed-functions)
through a bounded in-memory cache or a Coil host's own storage.
Use [`--typed`](docs/coil.md#send-coil-scalars-directly-to-the-typed-interface)
to send selected scalar functions directly from Coil's frontend, including
[checked integer arithmetic](docs/handoff.md#checked-arithmetic-111),
[wrapping arithmetic and square root](docs/coil.md#numeric-intrinsics)
and [F32 bit conversions](docs/coil.md#convert-between-a-c-float-and-its-bits).
The [typed C interface](docs/handoff.md) accepts standalone
functions with native F32, explicit precision changes,
[vector values](docs/handoff.md#vector-values-119),
[opt-in scalar memory](docs/handoff.md#scalar-memory-16),
[overlap-safe moves](docs/handoff.md#overlap-safe-moves-120),
[signed and unsigned switches](docs/handoff.md#integer-switches-121),
[aligned local storage](docs/handoff.md#local-stack-storage-17),
[checked opaque handles](docs/handoff.md#opaque-handles-18),
[variadic C calls with live owners](docs/handoff.md#variadic-calls-with-live-owners-131),
[borrowed helper results and local views](docs/handoff.md#local-projections-130),
[managed pair arguments and results](docs/handoff.md#managed-pair-transfers-124),
[borrowed pair parameters](docs/handoff.md#borrowed-pair-parameters-132),
[borrowed pair results](docs/handoff.md#borrowed-pair-results-133),
[conditional ownership transfers](docs/handoff.md#fallible-handle-calls-19),
[failure returns](docs/handoff.md#failure-returns-110),
[compact F32 pairs](docs/handoff.md#compact-f32-pairs-15),
[two-field results](docs/handoff.md#two-field-results-13) and [arguments](docs/handoff.md#by-value-pair-arguments-14),
[C imports and callbacks](docs/handoff.md#c-imports-and-callbacks-12),
[trap reporting](docs/handoff.md#report-a-trap-to-the-host) and
[debug lines for calls and traps](docs/handoff.md#source-locations).
Standalone functions can [return two scalar fields](docs/coil.md#return-two-scalar-words)
or [larger flattened tuples](docs/coil.md#return-three-to-sixteen-scalar-words)
using the target C ABI.
[Runtime calls returning up to sixteen scalars](docs/coil.md#return-three-to-sixteen-scalars-with-a-runtime-context)
can cross object boundaries using [`--import-borrowed`](docs/coil.md#compile-borrowed-callees-separately)
with either `--coil-rc` or `--coil-unwind`.
The [runtime integration test](docs/coil.md#retain-through-coils-native-runtime)
runs borrowed and owning selectors, [scalar vector literals](docs/coil.md#return-a-scalar-vector-literal),
[class constructors](docs/coil.md#return-a-new-class-instance),
[heap-backed tuples](docs/coil.md#use-heap-backed-tuples),
[enum construction](docs/coil.md#return-an-enum-variant) and
[matching](docs/coil.md#match-a-borrowed-enum),
[one-word options and results](docs/coil.md#use-one-word-options-and-results),
[borrowed object fields](docs/coil.md#read-fields-from-borrowed-objects),
[two scalar results from borrowed objects](docs/coil.md#return-two-scalars-from-a-borrowed-object),
[scalar field writes](docs/coil.md#write-scalar-fields),
[borrowed reference stores](docs/coil.md#store-a-borrowed-reference),
[direct managed calls](docs/coil.md#call-another-managed-function),
[scalar vector appends](docs/coil.md#append-scalar-values-to-vectors),
[loop updates to vector fields](docs/coil.md#update-a-vector-field-in-a-loop),
checked [scalar](docs/coil.md#read-a-vector-element) and [nested reads](docs/coil.md#read-nested-vectors),
[borrowed row selection](docs/coil.md#borrow-a-selected-row),
[retained string and row results](docs/coil.md#return-a-string-or-row-from-a-vector), [writes](docs/coil.md#write-a-scalar-vector-element),
[nested vector replacements](docs/coil.md#replace-a-nested-vector),
[string stores](docs/coil.md#store-a-string-in-a-vector),
[integer](docs/coil.md#reduce-an-integer-vector) and [F64 and float32 reductions](docs/coil.md#reduce-a-floating-point-vector)
inside an x86-64 Linux Coil program. The adapter can also read a
[temporary scalar vector](docs/coil.md#read-a-temporary-vector-without-a-heap-allocation)
built from arguments and constants without allocating a heap object.
The integration test checks ownership transfers against Coil's native
runtime. The [panic test](docs/coil.md#propagate-a-panic-to-coil)
compares bounds, division and negative exponent errors, including caller traces,
with Coil native and Wasm.
It also checks that [deferred releases](docs/coil.md#defer-releases-after-an-owning-read-fails)
run once for the references still owned at failure.
Linux C++17 hosts can [detect Coil panics](docs/handoff.md#catch-a-coil-panic-in-a-native-host)
and unwind through generated objects and JIT code.

Both Coil object wrappers accept [`--optimize`](docs/coil.md#optimize-imported-code)
to run Armature’s optional optimization passes after MIR import.

## Choose an API

- Use [typed functions](docs/typed.md) for [Bool](docs/typed.md#booleans), I32 and I64 parameters, reusable
  values, [checked arithmetic](docs/typed.md#checked-arithmetic),
  [signed and unsigned comparisons](docs/typed.md#integer-comparisons),
  [constant folding](docs/typed.md#integer-constant-folding) and third-party backends. The built-in
  targets accept up to 256 scalar parameters per function.
- Use [integer and floating-point vector kernels](docs/vectors.md) for SSE2, NEON, [opt-in RISC-V V](docs/riscv64.md#opting-into-the-vector-extension) and portable scalar lowering, including [typed vector values](docs/vectors.md#vector-values) and [inline operations in loops](docs/vectors.md#inline-operations-in-functions-and-graphs). Optional passes vectorize [adjacent scalar operations](docs/vectors.md#automatic-straight-line-vectorization), [counted loops](docs/vectors.md#automatic-loop-vectorization) and [integer reductions](docs/vector-reductions.md). All six built-in ABIs can [pass and return fixed-size C vectors by value](docs/vectors.md#passing-vectors-by-value), [broadcast scalar arguments](docs/vectors.md#mixing-vectors-and-floating-point-scalars) and [call C vector functions](docs/vectors.md#calling-a-c-function-pointer-with-vectors).
- Use [I128](docs/typed.md#128-bit-integers) for wrapping arithmetic,
  [division and remainder](docs/typed.md#i128-division), comparisons, memory operations, block parameters and [C arguments and results](docs/calls.md#128-bit-integer-arguments).
- Use [limb arithmetic](docs/typed.md#limb-arithmetic) for carry, borrow
  and full products of 64-bit integers. See the [limb array example](docs/typed.md#arithmetic-on-limb-arrays) for multiword arithmetic.
- Use [floating-point functions](docs/floating.md) for F32 and F64
  arithmetic, [comparisons](docs/floating.md#comparisons),
  [integer inputs](docs/floating.md#converting-integers-to-floats),
  [saturating casts](docs/floating.md#converting-floats-to-integers), [mixed C calls](docs/calls.md#mixed-scalar-calls) and memory access.
- [Choose optimization passes](docs/pipeline.md) once for an emitter or per definition.
- Use [typed blocks](docs/blocks.md) for conditional jumps, loops and explicit
  values passed between blocks. Use [integer switches](docs/switches.md)
  to dispatch on signed or unsigned keys and ranges. Use a [trap exit](docs/blocks.md#runtime-traps)
  for a check that must stop execution on failure.
  An [optional optimization](docs/blocks.md#validation-passes-and-emission)
  removes unused block arguments and computations across loops.
- Use [function-wide IDs](docs/blocks.md#function-wide-value-ids) for
  direct references to dominating definitions, use counts and live inputs.
  [Loop-aware layout](docs/blocks.md#loop-aware-layout) keeps loop bodies
  contiguous and reports which values survive a back edge.
- Use [memory operations](docs/memory.md) to read and update 8-, 16-, 32- or
  64-bit fields in caller-owned buffers from typed functions or blocks.
  [Overlap-safe copies](docs/memory.md#overlap-safe-copies) can be shared or [inlined](docs/blocks.md#inlining-direct-calls).
  Use [atomic helpers](docs/memory.md#atomic-word-operations) for shared 64-bit counters, exchange, compare-exchange and [bitwise updates](docs/atomic-bits.md).
  Reserve [local stack storage](docs/memory.md#local-stack-storage) for temporary buffers.
  Optional passes [reuse known loads](docs/graph-forward.md) and
  [remove overwritten private stores](docs/dead-stores.md).
  Compute offsets for [C structs and arrays](docs/memory.md#c-structs-and-arrays) at compile time.
- [Register target factories](docs/targets.md#registering-a-target-by-name) and
  supply [custom ELF relocations](docs/targets.md#external-elf-relocations).
- [Reuse compiled functions](docs/cache.md) between builds with a local
  directory or a caller-provided store.
- [Compile functions independently](docs/modules.md#compile-functions-independently)
  and assemble worker results in source order for object files or JIT images.
- Use [object modules](docs/modules.md) to export several functions and
  [static data](docs/modules.md#export-static-data) in one object.
- [Link a flat image](docs/images.md) at an explicit base with separate code, constants and writable data.
- [Compile a typed image](docs/handoff.md#compile-a-typed-image) with managed handles and optional source maps.
- [Run a macOS JIT function](docs/jit.md#macos) on Intel and Apple Silicon.
- [Run a Windows x64 JIT function](docs/jit.md#windows-x64) with native stack walking.
- [Resolve a JIT program counter](docs/jit.md#resolve-a-program-counter) to a function and source line after unloading code.
- [Run a Linux JIT function](docs/jit.md) with host imports and [access named data](docs/jit.md#access-named-data) in each mapping.
  [Select RISC-V vectors](docs/jit.md#select-risc-v-vectors-on-linux) when the host and calling thread support them.
- See [adding a native target](docs/targets.md) to reuse the allocator and graph lowering.
- Use [named symbols or C function pointers](docs/calls.md) for outgoing calls.
  Pass [small integer structs](docs/calls.md#small-structs-by-value),
  [floating-point structs](docs/calls.md#floating-point-structs) and
  [large records](docs/calls.md#large-struct-arguments) by value.
- Use the postfix API below for structured branches and loops with two
  64-bit arguments.

## Postfix API

Add `src` to the Coil module roots. The core emitter uses only the prelude.
The ELF writer and examples also use coil-stdlib.

```coil
use armature::{Target, Op, compile};
use armature::elf::emit_object;

fn main() {
    // uint64_t scale(uint64_t a, uint64_t b) { return (a - b) * 3; }
    let ops: Vec<Op> = [Op::Arg(0), Op::Arg(1), Op::Sub, Op::Imm(3), Op::Mul];
    let body = compile(Target::SystemV64, ops)?;
    let object = emit_object(Target::Aapcs64, "scale", ops)?;
}
```

Both calls return `Result<Vec<byte>, CompileError>`. The argument index is
zero or one. `Imm` consumes a Coil int as a 64-bit bit pattern. Each of
`Add Sub Mul And Or Xor` pops the right operand, then the left, and pushes
one result. Arithmetic wraps modulo 2⁶⁴. The final depth must be one.
The compiler validates as it emits. It reports the offending operation
index for invalid arguments, underflow and register exhaustion, or the
final depth for a result count error. Empty and NUL-containing ELF names fail.

Seven scratch registers bound the number of simultaneously live values.
Postfix functions use no frame, heap, runtime calls or relocations.
Typed functions can [spill to the stack](docs/typed.md#stack-use).
The caller owns the returned buffer. Raw bytes require a host code loader
before execution. Objects need a linker for the selected target.

## Comparisons and control flow

The stack is a way to describe data dependencies. Values live in registers
at run time. A branch joins by leaving each result in the same register on
both paths. Nested constructs need one pair of integers per open construct
during compilation.

| Operation | Semantics |
| --- | --- |
| `Dup` | Push a copy of the top value. |
| `Eq`, `LtS`, `LtU` | Pop right and left, push 0 or 1 for equality, signed less-than or unsigned less-than. |
| `If … Else … End` | Pop a condition. Execute the first arm for nonzero, the second for zero. Both start with the remaining values and must end at equal depth. |
| `Loop … RepeatIf` | Execute the body once, pop a condition, and repeat for nonzero. After the pop, the depth must match loop entry. Values in those slots carry over. |

For example, `[Op::Arg(0), Op::Loop, Op::Dup, Op::Add, Op::Dup,
Op::Imm(15), Op::And, Op::RepeatIf]` doubles the input until its low four
bits are clear. Loops can run indefinitely if their condition stays nonzero.

`BadControl` reports a misplaced delimiter or the input length when a
construct remains open. `DepthMismatch` identifies a mismatched join.
`BranchRange` rejects a jump beyond the target encoding's reach.

## Run locally

Use the [Coil edge toolkit](https://github.com/ardax-corp/coil-lang/releases/tag/edge)
on PATH or unpack its binaries into `.tools/`. Check out
[coil-stdlib](https://github.com/ardax-corp/coil-stdlib) at the revision
in `coil.toml` alongside Armature. Override `COIL_STDLIB` with its absolute
`src` path for the test script. Linux tests use Bash, binutils and a C compiler.

```sh
export PATH="$PWD/.tools:$PATH"
scripts/test.sh
# Optional emulation in a Python virtual environment
python3 -m pip install unicorn==2.1.4
scripts/test.sh --cross
```

The script generates typed functions for three targets, links the host objects
into C tests and compares imported functions with Coil native and wasm. Emulated execution checks all three targets against
Python references. Tests cover signed boundaries, loops, spilled values,
stack writes, stack pointer restoration, wide argument lists, overlapping buffers and callback argument order.

For macOS cross-linking from Linux, run `scripts/check-macho.sh` with
Clang, ld64.lld and Unicorn. See the [Mach-O example](docs/modules.md#macos-x86-64).

For [Windows x64](docs/modules.md#windows-x64), run `scripts/check-coff.sh`
with Clang, lld-link and Unicorn. Both checks run on Linux without target SDKs.
After `scripts/test.sh --cross`, append `--adapter` to either check to include
Coil imports from both drivers in the linked C program.

### Differential tests

[The seeded test harness](docs/differential.md) varies function and graph
shapes, interprets them independently, and checks all three targets in Unicorn.
With the emulation dependencies above, add Capstone and run the CI batch.

```sh
python3 -m pip install capstone==5.0.6
scripts/differential.sh --seed 0 --count 48
scripts/check-matrix.sh --seed 0 --count 200
scripts/check-encodings.sh
```

[The mixed-type matrix](docs/differential.md#mixed-types-traps-and-rounding)
adds I128, Bool and floating values, checked arithmetic, traps, rounding modes,
switches, inlining and automatic vectorization to the same comparison.

The [encoding checks](docs/differential.md#instruction-encodings) disassemble
the emitted instructions for all three targets, including register combinations
and displacement boundaries.

The [limit checks](docs/differential.md#representable-limits) run branches,
frames and relocations just inside and just outside each representable range.

### Inspect an object

To generate an AArch64 object independently, run

```sh
coil --root ../coil-stdlib/src examples/emit.coil -- aarch64 > example.o
readelf -hWs example.o
```

For a quick compilation baseline, run

```sh
coil --release --fold-calls off --root ../coil-stdlib/src benchmarks/compile.coil
coil --release --fold-calls off --root ../coil-stdlib/src benchmarks/typed.coil
```

The first benchmark emits 100,000 five-operation postfix bodies per target.
The second compiles 10,000 typed functions per size. The six-node case
fits in registers. The 108-node case forces spilling on both targets.
The timed loops include input mutation and output disposal. They exclude
Coil startup, ELF writing, linking and execution. Compare repeated runs
on the same machine and record the Coil build ID. No memory or throughput
comparison with Cranelift has been established.

See [the roadmap](ROADMAP.md) for the staged Coil migration.

## Compare recursive Fibonacci AOT performance

On Linux with a native Coil kit, Python 3.10+ and a C compiler, run
`scripts/bench-fib.sh 20`. Both paths compile the [same Coil function](benchmarks/fib/fib.coil)
in release mode with `--auto-par off --fold-calls off`. Coil packages a
Cranelift static library. Armature compiles the function's optimized MIR
to an ELF object with [recursive calls](docs/coil.md#recursive-calls).
Compiler drivers can pass a [versioned binary MIR section](docs/coil.md#binary-mir-from-a-compiler-driver) directly.
Both link to the same C timing harness. The C compiler builds only the driver.

The script pins each pair to the same CPU, reverses order for the next pair,
then rotates across available CPUs.
Each sample checks inputs 0 through 16 and warms up with `fib(32)` before timing
five more calls. It checks the sum against five times 2,178,309 and reports
median wall and process CPU time per call, quartiles and the median of
paired time ratios. A ratio below 1 means Armature took less time.
Startup, runtime initialization, compilation and linking are outside the timer.

This measures recursion, calls and checked arithmetic on the current AOT paths.
Coil includes its export wrapper, runtime stack checks and panic handling.
Armature calls directly and traps on arithmetic overflow. It lacks equivalent
runtime stack checks. The benchmark cannot isolate instruction selection
or predict overall application performance.

## Compare graph compilation

On Linux, run `scripts/bench-costs.sh` to see what each graph pass costs
to run and what it saves in code size, stack traffic and run time. See the
[workloads, baseline and limits](docs/costs.md).

On Linux x86-64, run `scripts/bench-precision.py` to measure private field
promotion and direct call specialization. See the [baseline and measurement
limits](docs/precision.md) for compiler time, program time, memory and code size.
The [managed benchmarks](docs/managed-costs.md) measure unique and shared
vector updates with C hooks or [Coil runtime vectors](docs/managed-costs.md#coil-runtime-vectors),
checked failures and cleanup during exception unwinding.

On Linux, run `scripts/bench-parallel.sh` to compare direct graph emission
with [ordered batches](docs/modules.md#compile-a-list-of-graphs) at one,
two and four threads. The script checks complete objects and measures
wall time, CPU time and peak memory. See the [sample measurements](docs/design.md#batch-compilation-costs)
before choosing a thread budget.

To measure verification and [pass batching](docs/blocks.md#validation-passes-and-emission)
on a chain of 256 blocks, run

```sh
coil --release --fold-calls off --root ../coil-stdlib/src benchmarks/pipeline.coil
```

Each timing averages 200 rounds. Compare `full` (return every block’s widths)
with `validation` (reuse one row). Compare `single` (four separate pass
calls) with `batch` (the same four passes in one list). Both apply constant
folding, branch propagation, block merging and dead value removal. Timings
exclude graph construction and machine code emission.

On Linux, `scripts/bench-validation.sh` counts allocator calls in a separate
process for 100 function and 100 single-block graph pipelines. Each input
has 256 additions and runs eight identity passes to isolate validation
overhead. The count includes startup and fixture construction. Compare
runs with the same compiler and standard library.

### Instruction counts for small functions

On x86-64 Linux, install Valgrind with Callgrind and run the following
command to profile the [branching loop](benchmarks/stages.coil) from
[issue #35](https://github.com/ardax-corp/armature/issues/35).

```sh
scripts/bench-graphs.sh --instructions --rounds 100 --output /tmp/before.bin
```

Each row reports native elapsed nanoseconds and host instructions per
invocation of one scalar pass, block scheduling, or verified x86-64
emission. Each stage receives the output of the preceding stages. The
script runs Callgrind separately at one and 101 iterations and divides
the difference by 100 to exclude startup and the other stages. Use
`--rounds 5000` for longer samples. The total sums these isolated
measurements and excludes frontend work and graph construction.

The script checks that every run emits identical machine code. To check
a change across revisions, repeat with the same compiler, standard
library and settings, save to `/tmp/after.bin`, and run
`cmp /tmp/before.bin /tmp/after.bin`. Keep the benchmark source identical
on both revisions.

### Graph size and throughput

Install the Python disassembler once with `python3 -m pip install capstone==5.0.6`.
Run the following on each revision, keeping the same host, Coil build,
stdlib and sample settings. Save the first run outside the checkout and
use a different filename for the second.

```sh
scripts/bench-graphs.sh --samples 5 --nodes 100000 | tee /tmp/armature-before.txt
```

Compare matching case and target rows side by side. Start with `total`
(ns/function), `bytes` and `stack`. Use `ns/node` for graphs of different
sizes. Repeat on an idle host before drawing conclusions from timing or
RSS changes. For example, after saving the second run, use
`diff -u /tmp/armature-before.txt /tmp/armature-after.txt`.

The command builds a release executable and runs twenty cases for each
target. They cover a small add, 24 live computed values, 24 live constants,
64 chained diamonds, nested loops, a loop carrying 32 values plus a counter,
20 indirect calls, a single call with a live value and two versions of
the same loop. `series` fixes the original wrapping graph for comparisons.
`checked` imports the loop from optimized Coil MIR with overflow guards.
`mixed` tracks register copies in a branching loop with five invariant
arguments and three changing values.
`call_loop` calls a function pointer once per iteration. Its static stack
count includes entry and exit. The [execution tests](docs/differential.md)
separately measure per-iteration stack traffic.
The `arguments` case passes four computed values in reverse order to measure
[call argument placement](docs/calls.md#argument-placement).
The four `delay` cases hold five of six inputs until the end of three
batches of 2, 4, 6 or 14 temporary sums. Use these to compare
[spill decisions](docs/typed.md#stack-use) across register budgets.
`const8`, `const12` and `const20` repeat the 24-constant case at lower
pressure to check [constant rematerialization](docs/design.md#constant-rematerialization).
Input construction and MIR import happen before timing. A node is an IR instruction or block
exit. Parameters are excluded. Each sample compiles the graph at least
once, using the requested node budget divided by its node count.

| Column | Measurement |
| --- | --- |
| `verify` | Validate the graph and infer types |
| `alloc` | Compute and retain one register and spill assignment per block |
| `emit` | Emit instructions, edge moves and branch fixups using saved assignments |
| `total` | Independent end-to-end `generate_graph` timing including placement and frame planning |
| `reused` | End-to-end `generate_graph` with a [GraphCompiler](docs/targets.md) constructed once outside the timed loop |
| `ssa` | Verify a pre-numbered procedure and compute dominance, widths and use counts |
| `bridge` | Convert a pre-numbered procedure to a local graph and compile it, including both verification steps |
| `schedule` | Convert and compile the same procedure with loop-aware block ordering |
| `ordered` | Raw code bytes after loop-aware ordering |
| `o_stack` | Static stack accesses in the ordered code |
| `bytes` | Raw machine code size, excluding ELF metadata |
| `stack` | Static instructions with an RSP or SP memory operand plus x86-64 PUSH and POP. Excludes address calculations and implicit call/return accesses |
| `moves`, `o_moves` | Register-to-register MOV or MV instructions across the whole function in original and ordered layouts. Excludes memory transfers and immediate loads |
| `RSS_KiB` | Highest Linux process peak RSS across samples, including runtime, inputs and saved assignments, excluding the build and disassembler |
| `allocs` | Estimated host allocator calls per direct compilation with `--allocations`, otherwise `n/a` |

On Linux with a C11 compiler and a linker supporting GNU `--wrap`, run

```sh
scripts/bench-graphs.sh --allocations --samples 1 --nodes 5000 --check
```

The timing executable runs without instrumentation. A second executable
links the same packaged object with counters for `malloc`, `calloc` and
`realloc`. For each target and case it warms up, compiles the graph once
in one process and repeats with at least ten extra compilations in another.
The report divides the difference in call counts by the extra rounds and
checks the generated bytes against the timing executable. This estimate
includes Coil runtime and output comparison work. It excludes allocations
internal to shared libraries and cannot count individual objects served
from a pool. Use it to compare matching builds. It measures neither live
memory nor the allocation behavior of generated programs.

Phase times are medians in ns/function. They need not sum to the total.
Each sample runs in a fresh process, checks replay, reused compilation and the function-wide round trip against normal output
byte for byte and includes a warmup. The report rejects changing output
or incomplete disassembly.

### Check generated code quality

Run the same static checks as CI with the benchmark dependencies above.

```sh
scripts/bench-graphs.sh --check --samples 1 --nodes 5000
```

CI fails when code bytes, stack accesses or register moves exceed the
[checked-in limits](benchmarks/code-size.txt) for either layout on any target. Timing and
RSS are informational. The add, delay2, diamonds, nested loops, both versions
of the series loop and all four constant reductions must stay stack-free. The checker also
disassembles a stack store and a register copy on each architecture and
verifies that the corresponding zero limits reject them.

When optimizing the compiler itself, compare the exact machine code
before and after your change. Use the same toolkit and benchmark inputs.
On the baseline revision, save the raw function bodies in a new directory.

```sh
scripts/bench-graphs.sh --save-code /tmp/armature-baseline --samples 1 --nodes 5000
```

On the revised checkout, run the comparison and the usual size checks.

```sh
scripts/bench-graphs.sh --compare-code /tmp/armature-baseline --check --samples 1 --nodes 5000
```

Each target and case has a `.bin` file and a `.bin.ordered` file for
the scheduled layout. The comparison stops at the first missing or
different body. It covers raw instructions, excluding object metadata.

When accepting a change, inspect the disassembly and confirm the tradeoff.
Use `scripts/bench-graphs.sh --record --samples 1 --nodes 5000` to replace
the limits with measured counts. Review `git diff -- benchmarks/code-size.txt`,
rerun the check and commit the reviewed limits with the change. The
checked loop depends on the Coil toolkit, so compare its MIR if only
that case changed.
