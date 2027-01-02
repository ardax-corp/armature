# Reproduce a generated code failure

Run from the checkout with the [local toolkit and stdlib](../README.md#run-locally).
The harness uses Python 3.12 in CI. Use the same Python version, Coil
toolkit and checkout for comparisons.

```sh
python3 -m pip install unicorn==2.1.4 capstone==5.0.6
scripts/differential.sh --seed 0 --count 48
```

Each seed selects one function or graph and one set of runtime inputs.
CI covers seeds 0 through 47. For a longer local run, start at another
seed and increase the count. The following run covers 48 through 2047.

```sh
scripts/differential.sh --seed 48 --count 2000
```

## What is checked

The [generator and interpreter](../testing/cases.py) use Python integers
with explicit wrapping and signed comparisons. The [Coil test driver](../testing/compile.coil)
constructs the same IR and calls `generate` or `generate_graph`. It compiles
each case separately for the three Linux targets, Windows x64 and both macOS
targets. No Windows or macOS system is needed, because the emulator only runs
the generated instructions. Each case runs as supplied and again after
[folding constants](typed.md#integer-constant-folding),
[propagating branch conditions, merging blocks and removing dead values](blocks.md#propagating-branch-conditions-across-blocks). Both runs
use the original interpreter result. The driver only reads fixtures created by this harness. Its integer records are
private test data and have no compatibility guarantee.

- Arithmetic fixtures store each result separately, including high products,
  shifts by negative and oversized counts, division by zero, and signed
  minimum divided by −1. The interpreter checks the full sequence of stores.
- Fixed cases exercise all ten integer comparisons at both widths. A
  store before each branch checks effect preservation, and the two edges
  pass different arguments to a shared destination. Cross-block cases cover
  a loop whose predicate changes after the first iteration and a join with
  one constant and one runtime argument.
- Cases mix 32- and 64-bit arithmetic, comparisons, conversions,
  byte swaps, bit counts, unused nodes, repeated operands and values live across indirect calls.
- Each seed selects a signed displacement and adjusts the base so all
  loads and stores still reach the same word. This checks address
  generation under register pressure without changing the memory oracle.
- Graphs vary the number of blocks and edge widths. They include
  permutations, repeated arguments, forward branches and bounded loops.
  Each loop executes at most four times. Odd seeds reverse the layout
  after entry and renumber every destination. The driver checks that the
  block-local ordering pass and function-wide scheduler emit identical
  bytes and executes the scheduled code against the original interpreter.
- The [runner](../testing/differential.py) compares the return value, final
  memory word and ordered trace of stores and ten-argument callbacks.
  The callback checks stack alignment and overwrites volatile registers.
  The runner seeds all callee-saved registers with distinct 64-bit words
  and checks that every word and the stack pointer survive the function.
  On Windows these include RDI and RSI. On macOS arm64 X18 must not change.
- A chain of twelve subtractions passes each constant over a block edge.
  Merging the chain lets targets use immediate operands.
- A callback loop runs once and eight times. The difference in stack
  accesses isolates the work per additional call. It may include
  outgoing stack arguments and return-address traffic. Saving loop inputs
  on every iteration fails the test.
- Constant-pressure cases force both operands into scratch registers
  with a spilled result. They cover I32 and I64 arithmetic, conversions,
  AArch64 remainder and a constant kept across a callback. Ordered stores
  expose each intermediate result.
- Fixed functions keep four inputs live through three batches of 6 or
  16 temporary sums. They exercise late input reads both at external
  entry and after a permuted graph edge.
- Two paths pass 40 values to the same block in different orders. One
  path duplicates an input. The block makes a ten-argument call before
  storing all 40 words, exposing misplaced spills on either incoming edge.
- A fixed loop swaps 32 values in pairs, including spill slots, for one
  and two iterations. The interpreter checks the ordered stores of all
  32 words, catching permutations even when the sum is unchanged.
- Before running the seeds, the harness replaces a register move in a
  swap with a no-op on each target. All six corrupted programs must
  disagree with the interpreter. This probe exercises the reducer too.
  If instruction selection changes the swap sequence, update the probe
  to remove a move in the new sequence.

The current generator uses integer parameters, a single shared memory word,
and a fixed callback signature. Keep the dedicated narrow-memory and ABI
tests in `scripts/test.sh --cross` as additional coverage.

## Mixed types, traps and rounding

The harness above keeps one integer signature and one memory word. A second
harness covers the operations and signatures it leaves out.

```sh
scripts/check-matrix.sh --seed 0 --count 200
```

It runs the same seeds on `x86_64`, `aarch64`, `riscv64`, `x86_64-windows`,
`x86_64-macos` and `aarch64-macos`. Use `--arch` to select one of them.

Every program is compiled with unwind tables. In the emulator, the table entry
for each executed instruction must recover the caller's stack pointer, return
address and preserved registers. On Linux this needs `llvm-dwarfdump`.
[The desktop formats](#windows-and-macos) have their own readers.

CI runs this command. It first corrupts one program per kind of observable and
requires a report. Fixed cases and random seeds follow. For a longer local
run choose another seed and skip the fixed part.

```sh
scripts/check-matrix.sh --random-only --seed 200 --count 2000 --keep-going
```

The [generator and interpreter](../testing/matrix_cases.py) define every
operation with exact Python integers and fractions. The [Coil driver](../testing/matrix.coil)
only rebuilds the graph, so it shares no semantics with the interpreter.
Each target runs five versions of each graph against the interpreter.
These cover the original graph, scalar passes, Fast, Full and FullPageReads.
Even single-block returns go through the complete graph pipeline for each
level. Native allocation checks and emission use the same transformed graph.

- Parameters, block arguments, calls and results mix I32, I64, I128, Bool,
  F32 and F64. The [runner](../testing/matrix.py) assigns registers and stack
  words from the six platform ABIs. It fills the unused upper bits of
  narrow arguments with noise wherever the ABI leaves them undefined.
- On RV64 an F32 in a floating register must be NaN-boxed, with ones in the
  upper half. The runner checks this for callback arguments, results and every
  operand of a single-precision instruction. Unicorn 2.1.4 neither writes nor
  checks the boxing, so the runner applies the ISA rule after each such
  instruction. F32 values in integer registers or on the stack have no such rule.
- One profile adds seven C structs with two fields of equal size, covering every
  combination except two I32 fields. They are parameters, results, block
  arguments and call arguments. The driver lowers them with
  `pair_args`, and the runner places their fields by its own reading of
  the ABIs. Structs of 8 bytes are also loaded and stored whole.
- Two profiles add I32x4 and F64x2 vectors, one of them next to I128. They go
  through the same places as the structs, and whole-vector arithmetic runs in
  SIMD registers between them. On AArch64 a callback also overwrites the
  upper halves of V8 to V15, which the ABI does not preserve. Variadic calls
  take no vectors.
- Functions and callbacks also return three structs of more than 16 bytes, one
  with mixed fields and two with three or four doubles. The caller passes an
  address for them, except that AArch64 returns the doubles in D0 to D3. The
  runner checks that nothing outside the struct changes and that RAX holds
  the address on x86-64. Some functions pass their own address on to a callee.
- A quarter of the calls are variadic, with a random number of named arguments.
  The runner checks that AL covers the vector registers on x86-64 and that
  RV64 passes unnamed floats in integer registers.
- Some functions return the result of their last call. The driver turns that
  into a [tail call](blocks.md#tail-calls) where the stack arguments fit, on
  every target.
- Callbacks take up to 14 arguments and return any type. They overwrite all
  volatile registers and change one shared byte, so a load forwarded
  across a call fails.
- The fixed cases cross signed and unsigned add, subtract and multiply at
  I32, I64 and I128 with a join or a trap on overflow. Each passes forty live
  values to the join, more than any target has registers. The 49 input pairs
  cover zero, one, −1 and both signed limits. Two more cases add a tiny
  value to one, so each rounding mode gives its own result. Three load and
  store an 8-byte struct at an address with a scaled index. Two keep twelve
  floats live across a vector add that follows a block of integers. Six build
  or forward a large struct in a single block. Others change the order of the
  two words of a result, and rotate floats through a loop with a call so that
  the target's preserved floating registers run out.
- Seven fixed cases keep six values live across a division, high product or
  bit count in a function without calls. These may push registers on x86-64,
  which the unwind row at each instruction must account for.
- Further fixed cases cross the limits of short instruction forms one step at
  a time. Spill slots pass 128, 2048 and 32760 bytes, frames pass 2, 4 and
  32 KiB, and RV64 conditional branches pass 4 KiB in both directions.
- Random graphs add variable shifts, carry and borrow chains, division,
  conversions, private slots with partial reads, critical edges, bounded
  loops, switches, unreachable blocks and values that stay live throughout.
  A third of them also inline a second random graph.
- The same graphs also become WebAssembly modules, which
  [Node](../testing/matrix_wasm.mjs) runs. `wasm32+pointers` repeats them in a
  module that [trusts its pointers](wasm.md#control-flow-and-locals). Cases with
  structs or vectors are left out there, rounding is always to nearest, and a
  trap is compared without its site.
- Every run selects one of four rounding modes. The runner sets it in the
  control register before entry and requires the same mode afterwards.
- The comparison covers callback arguments in order, 256 bytes of shared
  memory, the result or trap site, saved registers and the stack pointer.

### Windows and macOS

The runner applies these platform rules in addition to the checks above. They
come from the [Microsoft](https://learn.microsoft.com/en-us/cpp/build/x64-calling-convention)
and [Apple](https://developer.apple.com/documentation/xcode/writing-arm64-code-for-apple-platforms)
documents and agreed with the output of Clang 18 and MinGW GCC on 800 random
signatures per target. The one exception is an old Clang rule on x86-64 for a
scalar [after an I128](calls.md#128-bit-integer-arguments).

- **Windows arguments.** The position of an argument selects its register, so
  an F64 in second place uses XMM1 and leaves RDX unused. A caller must leave
  room for four registers above the return address. Callbacks overwrite that
  area and all stack arguments.
- **Windows structs and vectors.** A 16-byte struct or vector is passed as
  the address of a private copy. The copy must be aligned to 16 bytes, and
  callbacks overwrite it. Each struct result of 16 bytes or more uses a
  buffer, whose address is returned in RAX. A vector result is in XMM0.
  Unnamed floats must be in both registers of their position.
- **Windows stack.** There is no red zone, and only the page below the last
  committed one may be touched. XMM6 to XMM15, RDI and RSI are preserved.
- **macOS arm64.** Stack arguments use their own size and alignment. Unnamed
  arguments are always on the stack. Vectors use V0 to V7, then 16-byte stack
  slots. X18 must not change.
- **Rejected signatures.** Armature has no rule for I128 in signatures on
  Windows x64. Such a program must fail with `Error::Unsupported`. The runner
  then checks the same seed without I128 in signatures. It still occurs
  inside functions. When an ABI gains a rule, remove the type from
  `Machine.banned`.
- **Unwinding.** [The readers](../testing/matrix_desktop.py) follow `.pdata`
  and `.xdata` on Windows, including epilogues, and `__compact_unwind` on
  macOS. Every function needs an entry. A compact entry describes only the
  body, so the runner skips the instructions that set up and remove the frame.
  It compares the saved registers at each call and trap, where an unwinder
  reads them.

On all targets the runner overwrites the memory below the red zone before each
new instruction, as a signal handler may. A trap ends the program inside the
function, and on Windows and macOS the frame must still unwind there.

Before the seeds, the runner damages the unwind data in several ways. On
Windows it also runs small functions that use a red zone, skip the guard page,
change XMM6 or leave no room for the register arguments. It must report each.

Arithmetic may produce any NaN encoding. The interpreter accepts each of them
in a result or argument and never stores one to compared memory.
Both harnesses execute in Unicorn. Opt-in instruction sets, the other four
vector types and results of three or four F32 fields stay with their own tests.
So do [atomics](memory.md#atomic-word-operations), because they are separate helper
functions reached by ordinary calls. Inlined bodies contain no slots or
structs. The inliner rejects slots and struct results.

A failure prints a reduced graph that still has the same kind of mismatch.
Add a confirmed backend bug to `fixed()` in the generator or to the
tests of the component that caused it.

## Symbolic allocation checks

Every case of both harnesses also runs through an allocation checker
before native execution on the Linux targets. The checker models their register
sets, so Windows and macOS depend on execution alone. [One checker](../testing/symbolic.coil) covers functions
that use integer registers only. [Another](../testing/banked.coil) covers
functions with floating-point, I128 or vector values. Both use each
target's actual allocation routine and track which local ID occupies each
register and frame slot. Two values with identical bits still have
different IDs. Each emitted use must find its own ID. At a call the checker
invalidates every volatile register outside the save mask and checks that
restoration leaves the result intact. It also checks the scheduled pointer, argument registers
and outgoing stack words against the call's original input IDs.

For a branch, the checker starts each edge with a separate copy of the
same block state. It runs the backend's parallel move scheduler against
a symbolic register file and compares the resulting registers and stack
slots with the original edge arguments at each live successor location. This covers both successors even
if the chosen input can only reach one. Independently checking each
destination block's incoming parameters closes the check across loops.

The second checker tracks both register files and the spill slots they
share. A value that occupies one register in each file has a separate ID
for each half, so swapped or stale halves are reported. Graphs go through the
same lowering as in a real compilation, which splits I128 values into words
and rewrites vectors on RV64. Each block must use its parameters from
distinct locations, and restoring a saved register may not overwrite either
half of a call result. Function entry and floating arguments passed in
integer registers or on the stack are checked too.

If the emitter prefers [split live ranges](design.md#split-live-ranges), both
checkers examine that plan as well. A [separate comparison](../testing/splits.coil)
undoes every move and requires the same instructions in the same order, and
at most one store of each value per block.

Both halves of a [two-word result](design.md#two-word-results) can go
straight to the nodes that read them. The second checker then treats each
half as a value of its own from the end of the call. It also tracks the
original contents of preserved floating registers up to each return.

The address of a large result is tracked like any other integer. Two things
are left to the execution tests: the copy between that buffer and the result
registers of AArch64, and registers used inside one instruction's own sequence.

The checkers model allocation and scheduled transfers. They assume verified
IR and correct instruction encodings. Execution tests still check the
actual ABI, stack offsets and emitted bytes. The checkers live under
`testing/` and add no analysis pass to library builds.

Run the dedicated negative tests for the [first](../tests/symbolic.coil) and
[second](../tests/banked.coil) checker without Python or an emulator. Use the
repository root and have the toolkit on PATH.

```sh
coil test --root testing --root src --root ../coil-stdlib/src tests/symbolic.coil tests/banked.coil
```

These tests inject a wrong input register, live values sharing a register
or spill slot, an out-of-frame slot, missing saves and a restore that
overwrites the result. They also exercise discarded effects and a
32-parameter transfer with cyclic copies. The second file repeats these for
floating registers, slots shared by the two files and both halves of an
I128 result, and rotates up to 70 mixed values around a loop.

## Isolate a failure

The runner reports the seed, target and mismatch category. It tries
bypassing blocks and replacing node uses with earlier same-width values.
It retains a reduction only when the interpreter terminates and the same
failure category remains on that target. The result is a smaller example
when possible, with no guarantee of minimality. A compiler timeout saves
the original case directly.

For example, if seed 52 failed on AArch64, use the first command for the
original and the second for the saved case. Both commands check all six
targets. Keep the original seed because it supplies the arguments and
initial memory even during replay.

```sh
scripts/differential.sh --seed 52 --count 1
scripts/differential.sh --seed 52 --replay target/reduced-aarch64-52.txt
```

The runner stops at the first mismatch. Copy the file out of `target/`
before repeating a failing run if you need to preserve it. Turn a confirmed
failure into a focused regression test alongside the existing fixtures.

## Instruction encodings

Run `scripts/check-encodings.sh` after installing the dependencies above.
This test packages a [Coil driver](../testing/encode.coil) and passes it
batches of register numbers, widths and immediates. The [Python checker](../testing/encodings_check.py)
uses Capstone to decode every byte and compares the mnemonic and operands
with assembly expectations. It also checks instruction lengths at stack
slots 15 and 16 and around the 128-byte x86 frame adjustment boundary.

For each constant the harness also initializes the destination to the
bitwise complement of the expected result, runs the sequence in Unicorn
and checks the full register. Cases include signed 32-bit boundaries,
sparse halfwords and inverted bit patterns. AArch64 expectations compare
zero-filled and ones-filled starting patterns, including the zero extension
from a 32-bit register write.

The immediate tests compile complete typed functions with constants on
either side of each binary operation. They check instruction selection at
the range boundaries, then execute inputs including the constant itself,
its neighbors and signed extrema. They verify the register fallback for
out-of-range values and noncommutative operations too.

The matrix covers typed arithmetic and comparisons, conversions, loads,
stores, indirect calls, stack operations, constants, branches and postfix
operations at different stack depths. On x86-64 a promoted spill slot
can give a result the same register as a right operand on its last use.
The harness executes these assignments for add, subtract, multiply and
bitwise operations, checking the result and the unchanged left operand.
Subtraction needs R11 for the saved input, so those cases exclude R11
as a source. Addressing cases also exercise all
16 x86 base registers, including bases the current allocator reserves.
Testing the encoding of a register does not enable its use by the allocator.

On failure the diagnostic gives the target, input record, emitted bytes,
expected assembly and actual disassembly. The six record fields are
operation number, operand width, first source, second source, destination
and immediate. For postfix tests the first two source fields select stack
depth and operation. When adding an instruction, extend both the driver and
the expectations. Keep the independent execution tests for semantics.

The [comparison checks](../testing/conditional_check.py) cover every
integer predicate at both widths. They execute register comparisons,
literals on either side, both graph successor orders and near and far
branch encodings. For I32 they vary the upper bits where the ABI allows
and enforce sign extension on RV64.

The [integer checks](../testing/integer_check.py) exercise register and literal
counts, including zero, negative values and counts at or beyond the word
width. They check aliased inputs, spilled values, live RCX preservation
on x86-64 and sign extension of I32 results on RV64. Division tests
include implicit x86 registers, both inputs spilled, zero divisors, signed
minimum divided by −1 and both signs of non-exact quotients. The reference
uses integer arithmetic to avoid losing precision near I64 limits.

The [offset checks](../testing/offset_check.py) disassemble and execute
all memory widths at signed displacement boundaries. They also force
spilled addresses and store inputs, and check the surrounding bytes after
partial writes. Run them with `scripts/check-encodings.sh`.

## Representable limits

Three scripts place generated code on both sides of every limit that an
encoding, a frame or an object format imposes. They need the emulators,
cross compilers and LLVM tools that [CI](../.github/workflows/ci.yml) installs.

```sh
scripts/check-branch-limits.sh
scripts/check-frame-limits.sh --cross
scripts/check-object-limits.sh
```

**Branches.** The [branch sweep](../testing/branch_limits.py) grows the gap
between a branch and its destination by one instruction at a time. It covers
forward and backward conditions, plain jumps, nested conditions over the same
gap and checked-arithmetic exits. Each result is decoded and executed. The
check fails unless some case encodes the last distance each form can hold.

| Target | Compact form | Long form |
| --- | --- | --- |
| x86-64 | −128 to 127 bytes | 32-bit displacement |
| AArch64 | Conditions, −1 MiB to 1 MiB − 4 | Inverted condition over `B`, ±128 MiB |
| RV64 | Conditions, −4096 to 4092 bytes | Inverted condition over `JAL`, −1 MiB to 1 MiB − 4 |

A longer RV64 distance returns `JumpRange`. The AArch64 `B` limit would need
a 128 MiB function, so only the encoder test in
[backend.coil](../tests/backend.coil) covers it.

**Positions.** The [position check](../testing/branch_metadata.py) widens
branches in a function that also has direct and indirect calls, a trap, a
watched value and two epilogues. It single-steps every path. Before each
instruction the DWARF unwind row must recover the caller's stack pointer,
frame pointer and return address. Source lines, recorded call and trap
positions, relocation sites and `PcMap` lookups must match the executed code.

**Frames.** The [frame emitter](../testing/frame_limits.coil) varies buffers,
spills and outgoing arguments around each immediate form, up to the exact
frame limit. A C caller checks the results, saved registers and a stack walk
from inside the callback. One group combines a large frame, stack arguments
and a far branch in the same graph. On RV64 that covers all three constraints
together.

**Objects.** The [object check](../testing/object_limits.py) links ELF,
Mach-O and COFF output with LLD and reads the addresses back. It covers
constant, writable, zero-filled, function and external symbols, negative
addends and addends wider than 32 bits, and calls at the edge of the
reachable range in ELF. COFF stores 16-bit relocation counts, so its text,
data, unwind and debug sections are tested at 65,535 entries and on either side.

**RV64 features.** The [instruction check](../testing/rv64_isa.py) classifies
every instruction and compares it with `.riscv.attributes` and the ELF
flags. It runs on baseline, A, V and Zba objects here, and on every RV64
object that `scripts/check-matrix.sh` compiles. Add an encoding there only
together with the extension that defines it.
