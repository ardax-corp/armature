# Compile selected functions inside a Coil package

> **Support is suspended.** The code described here stays in the repository
> but is not built, tested or extended. See the [adapter status](../adapters/README.md).

This experiment builds a separate Linux compiler. It exercises Armature
inside Coil's native package build, including calls from ordinary Coil
code. The installed compiler and the source checkout stay unchanged.
Set `COIL_ARMATURE_LEAVES` to a comma-separated list of exact MIR names
to try specific functions, or to `*` to try every eligible package body.
Leave it, `COIL_ARMATURE_TAILS` and `COIL_ARMATURE_BLOCKS` unset for
Coil's usual compiler.
The JIT is unchanged.

## Run the example

Use a Linux x86-64 host with a Coil toolkit, the matching Coil and
standard library sources, Cargo and a C toolchain. The integration
patch targets Coil commit `bffb8ce98d235a91210067cbe02b9cdc3b42670c`.
The script reads `COIL_LANG_REF` (default `HEAD`) from the local Git
repository at `COIL_LANG`. The revision must exist locally. Changes
in the compiler's internal APIs may require rebasing the patch.

```sh
export COIL_LANG=../coil-lang COIL_STDLIB=../coil-stdlib/src
export COIL_LANG_REF=bffb8ce98d235a91210067cbe02b9cdc3b42670c
scripts/build-adapter-library.sh
scripts/build-mixed.sh
scripts/check-mixed.sh
```

The check packages [the fixture](../adapters/fixtures/mixed.coil) three times
using automatic selection, named selection and the default compiler. It checks that the compiler
installed all 30 named fixture bodies, left a printing helper on Coil's usual path and produced
identical output. It also compares exit status, panic messages, source
positions and caller traces for failing inputs. A separate test checks
that a chain of 1,100 floating-point additions with a small frame is
installed and returns the expected sum. Try the package manually
with these commands.

```sh
LD_LIBRARY_PATH="$PWD/target/adapter" COIL_ARMATURE_LEAVES='*' \
  target/mixed-build/debug/coil package --no-build-cache \
    --fold-calls off --auto-par off --root "$COIL_STDLIB" \
    adapters/fixtures/mixed.coil -o target/mixed-demo
target/mixed-demo
# The first addition overflows. Expect a panic at checked_chain and exit 1.
target/mixed-demo chain 9223372036854775807 1 2 0 64
```

The shared library is a dependency of this experimental compiler. The
generated executable contains the machine code directly. The patch
bypasses the package cache for nonempty requests because the externally
built shared library can change independently of the compiler. The check
also uses `--no-build-cache` for the baseline.
Use `#[inline(never)]` on functions you want to observe. Inlined,
eliminated or unmatched functions have no implementation to replace.
Look for `armature: defined` on standard error to confirm dispatch.
Automatic mode reports a selection count for the package and leaves
ineligible functions on Coil's usual path. To see why a function was
declined, retry with its exact name, for example
`COIL_ARMATURE_LEAVES=leaf_bits,fallback_print`. Named mode reports
missing names separately from known functions that require fallback.

Set `COIL_ARMATURE_AUDIT=1` alongside `COIL_ARMATURE_LEAVES='*'` to
count the first refusal for each body. Each `armature: audit COUNT REASON`
line describes one category. Add the counts to the selected count to
recover the number of bodies considered in that package attempt.
A whole-package skip prints a single reason. Named selection continues
to report individual refusals.

The [Coil adapter workflow](../.github/workflows/adapter.yml)
runs these checks when started manually.

## Cross-compile the example

With an AArch64 Linux GNU toolchain and QEMU user mode on `PATH`, run
all three packages under emulation. Set the loader prefix to the directory
containing the target's `lib/ld-linux-aarch64.so.1`. A statically linked
executable does not need the loader prefix.

```sh
CC=aarch64-linux-gnu-gcc QEMU_LD_PREFIX=/usr/aarch64-linux-gnu \
  scripts/check-mixed.sh --aarch64
```

All three builds should print the following values, one per line.

```text
251
4.5
true
false
107
251
245
255
-256
```

The fixture tests an unordered comparison with NaN, signed zero, boolean
results passed into other calls and a ninth integer-class argument passed
on the stack. With the tested revision the integer and
floating-point bodies occupied 14 and 26 bytes on x86-64, and 16 and
20 on AArch64. These sizes exclude the Coil wrappers.

## Embed the producer in a Rust host

Build the [archive adapter](../adapters/archive) with default features
disabled and `leaves` enabled. Use the same path to Coil's `common` and
`compiler` crates as your host. The [build script](../scripts/build-mixed.sh)
shows the directory layout and library search path. The library feature
does not require `coil-cli`.

`armature_select::compile_leaves(bodies, indices, arch, optimize)`
takes a slice of trusted native MIR bodies, the indices to try, a Linux
target (`"x86_64"`, `"aarch64"`, `"riscv64"` or `"riscv64+v"`) and
an optimization flag. The two RISC-V profiles use LP64D and four-byte
instructions. The adapter requests [packed leaf code](handoff.md#compile-independent-leaves-from-c)
and checks the ranges, instruction alignment and stack metadata before
extracting functions. Choose the target explicitly for
the destination machine. The pinned Coil compiler can package mixed
executables only on the x86-64 and AArch64 paths above.
Results follow index order, including repeated requests. Each successful
`Leaf` owns its code bytes, required byte alignment and a conservative
`stack_bytes` bound. An inner error declines one body. An outer error
rejects the request as a whole. Install
code only after validating the results and preserve the host implementation
for every refusal. The adapter uses a scoped worker to avoid replacing the
calling thread's runtime. It borrows the input MIR and verifies each
accepted body, including transformed MIR when applicable. Temporary code batches contain at most 128 requests
and normally at most 16,384 MIR values. A larger individual request gets
a batch of its own. The example compiler separately limits frame size.

The host owns ABI selection, entry wrappers, instrumentation, runtime
state and linking. The [example integration](../adapters/mixed/leaves.rs)
excludes generators, cleanup, runtime dependencies,
debug tables and instrumentation. A normal
Coil wrapper performs the entry stack check, cancellation check and any
required GC safepoint before calling the private Armature body. Both
driver entries and direct callers use this wrapper. This adds a call
and a second stack frame. The wrapper skips the usual block and
loop analyses. It needs no array-view scratch space. A checked pair uses
one aligned eight-byte output slot. Wider results use exactly the space
needed for the fields returned in memory. Removing unused scratch space on
x86-64 eliminated a 160-byte stack adjustment and reduced the wrappers for
`leaf_bits` and `leaf_blend` from 79 and 80 bytes to 58 and 59 bytes.
The wrapper checks its stack pointer after reserving space for outgoing
arguments. The experiment accepts a private body when `leaf.code.stack_bytes`
is at most 32 KiB, leaving at least half of the pinned Coil runtime's
64 KiB stack reserve available. This is a mixed compiler policy. Other
hosts can choose their own budget. The bound reflects the actual frame
after register allocation, plus a conservative allowance for temporary
stack use and the call itself. It excludes caller-owned arguments.

The ordinary producer verifies MIR and accepts only nontrapping leaves with
forward control flow, I64, F64 or Bool parameters and one result of any
of these types. The external Coil signature stays unchanged. The wrapper
converts a word-sized Boolean argument to I32 zero or one by testing the
whole word for nonzero. For a Boolean result it takes bit zero of the I32
and zero-extends that bit to I64. The same rules apply to stack arguments
and register arguments.

### Preserve checked arithmetic diagnostics

Use `armature_select::compile_package_leaves` with the same arguments
when the host can route failures to its own runtime. Each success contains
a `PackageLeaf`. Install its `code` using the ordinary scalar signature
when `sites` is empty. Otherwise the private body returns two I64 words
using the target ABI. This path supports checked integer addition, subtraction, multiplication, negation,
division, remainder, powers and shifts.

- A zero second word means the first word holds the result. Read an
  integer directly, interpret a Boolean as zero or one and reinterpret
  the bits of a double without converting the number. This preserves
  signed zero and NaN payloads.
- A nonzero second word is the [failure reason](handoff.md#returning-check-failures-128).
  The first word identifies the failing MIR instruction by its destination
  value ID. Look up that ID among `sites` to recover the source location.
  The ID is local to the function and can be zero.

The Coil wrapper branches to its existing panic path on failure. It
reports the first failing operation even when later operations in the
same function would also fail. The public Coil function keeps its original
scalar return type. Other hosts can choose their own reporting policy.

The leaf emitter rejects relocations.
It relies on the trusted producer for instruction semantics. These raw
bodies carry no external data, source records or unwind tables.

### Compile loops that need no runtime polls

Use `armature_select::compile_unpolled_package_leaves` only when the
host has established that no selected loop needs a runtime poll. It
accepts the same arguments and returns the same status pairs as
`compile_package_leaves`. Both older APIs still require forward branches.
The loop variant checks dominance, rejects jumps into the entry block
and requires unambiguous values on incoming edges. It does not guarantee
termination.

The mixed compiler asks Coil which loop headers need a cancellation
check, a GC safepoint or a pause for another thread's collector. A body
with any of those obligations stays on Coil's usual path. The wrapper
retains its entry stack check and any required entry safepoint.

For example, `target/mixed-demo loop 5 7 0 0 0` prints 35. The following
input overflows on the fourth addition. It reports the operation in
`checked_loop` and its caller, then exits with status 1.

```sh
target/mixed-demo loop 4 2305843009213693952 0 0 0
```

On Linux x86-64, run `scripts/check-mixed-poll.sh` with Python 3 to test
[signal delivery](../adapters/fixtures/mixed_poll.coil). The test checks
that Armature compiles a counted loop in the same package as a loop with
a runtime step. Coil keeps the latter loop because a step of zero may
spin forever. Armature compiles its [return expression](#compile-arithmetic-at-the-end-of-a-managed-function)
when the loop terminates. The test checks the finite result, then sends
SIGTERM to a spinning process and expects the handler's
exit code of 7. A third loop calls `wrapping_add`. Coil marks this host
operation as potentially allocating, so the compiler preserves the loop
header's GC safepoint even though the iteration count is known.

### Return multiple scalar fields

For complete leaf bodies use `armature_select::compile_package_results`.
This API accepts the same arguments and requires the same loop poll checks
as `compile_unpolled_package_leaves`. It accepts any combination of I64,
F64 and Bool up to the compiler's MIR limit (currently 16 fields). Hosts
that only handle one or two fields can keep using `compile_package_functions`.
It declines wider results before generating code.

Use the original MIR signature and the returned `PackageLeaf.sites` to
select the private calling convention. The ordinary parameter rules above
apply in all cases.

| MIR results | Sites | Extra argument | Private return on success |
| --- | --- | --- | --- |
| One | Empty | None | Original scalar (I32 for Bool) |
| One | Present | None | First word, zero |
| Two | Empty | None | First word, second word |
| Two | Present | Output address for field 2 | First word, zero |
| Three or more | Empty | Output address for fields 3 onward | First word, second word |
| Three or more | Present | Output address for fields 2 onward | First word, zero |

A result word contains the integer, a Boolean zero or one, or the exact
bits of a double. With two results and no sites, the second word is
always data, even when its value matches a failure reason.

Call `armature_select::package_output_words(&body.mir, !leaf.sites.is_empty())`
for the required number of eight-byte slots. When the count is nonzero,
append a final I64 parameter pointing to that many writable, eight-byte
aligned words. Keep the buffer valid until the call returns. The address
follows the normal integer argument rules and may travel on the stack.
This leaves room for 255 explicit parameters and at most 255 other
arguments on each internal block edge.

Read stored fields in declaration order. For example, a checked four-field
function stores fields 2, 3 and 4 at byte offsets 0, 8 and 16. Check the
status before reading any field. Failure leaves the whole buffer untouched
and returns the same site and reason as checked scalar arithmetic.
The wrapper restores Coil's declared result types and field order.

Coil can generate a separate scalar implementation when callers
destructure a tuple. For named selection use the generated MIR name,
for example `COIL_ARMATURE_LEAVES='wide_triple$words,checked_wide$words'`.
The original heap-allocating functions still use Coil's normal path.

Run these examples with the executable built above. The first exercises
all nine two-field combinations. The second prints `3,true`. The third
reports an overflow in `checked_pair`.

```sh
target/mixed-demo pairs 4294967297 -7 0 0 0
target/mixed-demo checked-pair -4 7 0 0 0
target/mixed-demo checked-pair 9223372036854775807 1 0 0 0
target/mixed-demo triple -3 7 0 0 0  # true,-3.25,-6
target/mixed-demo wide -3 7 0 0 0    # -4.5,4,true,-21
```

## Keep leading calls in Coil

A function can start with one or more direct calls and then do scalar
work. The mixed compiler can keep those calls in the original Coil
wrapper and compile the rest of the function with Armature. This
remaining code is the **continuation**. For example, in
[the call fixture](../adapters/fixtures/mixed_calls.coil) the function
`chain_calls` first calls `prefix_add(x, y)`, passes the sum and `factor`
to `prefix_multiply`, then divides the product by `divisor`. Coil performs
both calls in order. Armature compiles the final checked division.

After [building the mixed compiler](#run-the-example), try the fixture.

```sh
LD_LIBRARY_PATH="$PWD/target/adapter" COIL_ARMATURE_LEAVES=chain_calls \
  target/mixed-build/debug/coil package --no-build-cache \
    --fold-calls off --auto-par off --root "$COIL_STDLIB" \
    adapters/fixtures/mixed_calls.coil -o target/mixed-calls-demo
target/mixed-calls-demo chain -9 2 6 4
target/mixed-calls-demo chain 9223372036854775807 1 2 0
```

Look for both `armature: continuation chain_calls` and
`armature: defined chain_calls` in the build log. The first invocation
prints `-10`. The second reports the overflow in `prefix_add`, even
though the later division would also fail. Each call retains Coil's
callee entry checks and its original caller location. A failed call
takes the caller's normal error path before any later call or entry
into the continuation. Each callee can independently use a full Coil
body or an Armature implementation behind its own wrapper.

The entry block may include scalar literals, arithmetic, comparisons,
negation, selection and scalar conversions before or between direct calls. Coil executes
these instructions through the last call, preserving the original
checks. Armature compiles the remaining work. For example, try
`COIL_ARMATURE_LEAVES=arithmetic_calls` with the same package command,
then run `target/mixed-calls-demo arithmetic 4 3 2 5`. The wrapper
multiplies 4 by 3, calls the addition helper, subtracts 5 and calls the
multiplication helper. It passes the initial 12 and final 18 to Armature
for a checked addition that returns 30. With inputs
`9223372036854775807 1 0 -1`, subtraction fails between the calls.
The second helper and the final addition never execute.

For example, `converted_calls` converts an integer to F64 before a
subtraction helper and converts the difference back to I64 before a
multiplication helper. The converted integer survives the second call.
The wrapper uses the same conversion rules as Coil, including saturation.

An unsupported conversion, a call in another block, an entry tail call or
a simple return after the calls keeps the body on Coil's usual path.
Inlining and constant folding can change which instructions qualify.
The wrapper requires exact scalar signatures and excludes calls needing
collection, finalizers, special pair operations, generators or runtime
services. The continuation must meet the same ownership, loop polling
and stack budget requirements as an ordinary package leaf.

Run `scripts/check-mixed-calls.sh` or
`scripts/check-mixed-calls.sh --aarch64` to compare the default compiler
with named and automatic selection. The test checks the output, exit
status and full panic diagnostics for integer, Boolean, floating-point
and multi-field calls.

Run `scripts/check-mixed-stack.sh` on x86-64 or add `--aarch64` for QEMU.
The [recursion fixture](../adapters/fixtures/mixed_stack.coil) alternates
between a Coil body and a wrapper with a checked Armature continuation.
At depth 42 the program prints 127. At excessive depth the runtime must
report stack overflow, identify the original calls and exit with status
1 without printing a result. Frame sizes can change which call reaches
the limit first, so the test checks both source locations and their
alternation independently of recursion depth.

### Compile continuations from Rust

For scalar inputs use
`armature_select::compile_selected_bodies(bodies, indices, arch, optimize)`.
It compiles ordinary scalar bodies and continuations on one worker in
bounded batches. Each requested index yields a refusal or a `SelectedBody`.
Use its `leaf` for the code, stack bound and failure sites. Inspect
`inputs` before declaring the private signature.

| `inputs` | Wrapper action | Private arguments before the optional output pointer |
| --- | --- | --- |
| `None` | Perform normal entry checks | Original arguments |
| `Some(ids)` | Also execute the entire leading sequence | Values named by `ids`, in order |
| `Some([])` | Also execute the entire leading sequence | None |

For example, `chain_calls` passes just `divisor, product`. The compiler
keeps the original parameter order followed by computed values and call
results in instruction and field order, skipping literals and values
with no use in the remaining MIR.
The 256-argument limit applies after this filtering and includes any
output pointer. A call can fail even if none of its results are needed.

If the host prefers a fixed argument layout, use
`armature_select::compile_package_continuations(bodies, indices, arch, optimize)`.
This accepts only continuations starting with direct calls and optional
literals and returns a `PackageLeaf` per success.
Both APIs use the same error handling as `compile_package_results`.
To inspect the fixed-layout transformed MIR
alone, use `armature_select::package_continuation(&bodies[i])`. The new
body has no entry label because its private signature differs from the
original. The input body is unchanged.

1. Verify call targets, signatures, calling conventions, runtime checks
   and polling requirements in the host. Keep the original implementation
   available until compilation and installation succeed.
2. For compact continuations use `armature_select::selected_prefix(&body.mir)`.
   For the fixed layout use `armature_select::continuation_prefix(&body.mir)`.
   Execute that slice once in order in the wrapper. Preserve each
   instruction's location and take its error path immediately on failure.
   The slice ends at the last leading call. Literal definitions stay in
   the private body, so never pass them as arguments.
3. Pass the values in `inputs` for a compact continuation. For the fixed
   layout pass the original arguments followed by **all** results of each
   call, including unused fields. For `chain_calls` the fixed layout is
   `x, y, factor, divisor, sum, product`.
   Convert Boolean words to I32 zero or one at this boundary. Append
   the [output pointer](#return-multiple-scalar-fields) if required.
4. Use the usual package result and [failure convention](#preserve-checked-arithmetic-diagnostics).
   Checked sites still refer to the original MIR destinations. Budget
   `code.stack_bytes` for the continuation independently of the leading
   calls and the wrapper's outgoing arguments.

## Read fields of a borrowed object

Use `compile_projected_bodies` to compile the scalar work after a series
of field reads, array lengths or scalar array reads. When `SelectedBody::inputs` is present, execute
`armature_select::projected_prefix(&body.mir)` once, in order, in the
wrapper. This replaces the `selected_prefix` lookup for this API. A prefix
can contain direct calls or borrowed reads. The provider rejects a mixture.

For field reads the host keeps the original object parameters. Use the
ordinary checked loads with the original locations, including the host's
Boolean decoding and floating-point conversion. Preserve any intervening
arithmetic and its failure paths. On success pass only the listed scalar
values to the private implementation in order. A reference-valued field,
a later object use or an ownership operation requires fallback.

Run `scripts/check-mixed-fields.sh` or `scripts/check-mixed-fields.sh --aarch64`.
The [fixture](../adapters/fixtures/mixed_fields.coil) compares integer,
Boolean and floating-point reads, an array field that must fall back,
and overflow traces on both sides of the last load against stock Coil.

### Read array elements and lengths

For a borrowed array parameter keep each `Index` and `ArrayLen` in the
wrapper, including unused reads. Use the runtime's checked indexing
helper and decode the word as an integer, Boolean or floating-point
value. The wrapper checks even an index marked unchecked. A length
becomes one integer. No backing pointer crosses the private call.
Reads from a nested array and stores still require the ordinary backend.

Run `scripts/check-mixed-reads.sh` or `scripts/check-mixed-reads.sh --aarch64`.
Set `ARMATURE_MIXED_COMPILER=target/mixed-build/ci-debug/coil` to test the
[optimized compiler](mixed-build.md). The [array fixture](../adapters/fixtures/mixed_reads.coil)
packs eight shuffle indices and checks the first and last out-of-bounds
access. It also compares overflow before and after a read with stock Coil.

## Compile arithmetic at the end of a managed function

Set `COIL_ARMATURE_TAILS=1` for an experimental Linux package build on
x86-64 or AArch64. This option works independently of
`COIL_ARMATURE_LEAVES`. If both are enabled, whole-function selection
runs first. The log reports each additional block as
`armature: return tail NAME block N (M bytes)`. Count these separately
from installed whole functions. Each block adds a private call, so
measure the cost on your workload before enabling this option routinely.

Coil executes the original function through the last operation that
requires the host, including loops, allocations, polls, array reads and
branches. At an eligible return, Armature computes the remaining integer
or Boolean expression. Coil handles the result, failure and normal
function exit. No managed reference enters the private function.
The mixed driver tries runs with at least four nonconstant scalar
operations and a single result. It skips instrumented code, generators,
cleanup frames, runtime dependencies and blocks with tail transfers.

Run `scripts/check-mixed-tails.sh` or `scripts/check-mixed-tails.sh --aarch64`
to compare [a loop and two separate return paths](../adapters/fixtures/mixed_tails.coil)
with ordinary Coil. The checks include out-of-bounds reads before the
private call and arithmetic failures inside it.

### Integrate return blocks in a compiler host

1. Call `armature_select::return_tails(&body, min_ops)` on verified MIR.
   Keep the original function available. For each eligible block the
   result gives the first instruction index to replace in `start` and
   the original operand IDs in private parameter order in `inputs`.
2. Compile the extracted `body` values together with
   `compile_package_results`. Keep the original block on refusal or
   insufficient stack budget. The host still owns all entry, loop,
   release and return checks. Never replace a tail transfer.
3. At `start`, pass the listed live values with the ordinary scalar
   private ABI. Replace the remaining instructions with this one call.
   On success assign the result to the original return operand and execute
   the original terminator.
4. The private implementation uses dense value IDs. Match a checked
   failure against the returned `sites` in that numbering, then use
   `original[site.index()]` to locate the source operation in the caller.

## Compile branch conditions and loop updates

Set `COIL_ARMATURE_BLOCKS=1` to include work immediately before
conditional branches and jumps as well as returns. This option includes
the return mode and can be combined with `COIL_ARMATURE_LEAVES`.
For example, after building the mixed compiler, try

```sh
LD_LIBRARY_PATH="$PWD/target/adapter" COIL_ARMATURE_BLOCKS=1 \
  target/mixed-build/debug/coil package --no-build-cache --fold-calls off \
    --auto-par off --root "$COIL_STDLIB" adapters/fixtures/mixed_branches.coil \
    -o target/branch-demo
target/branch-demo pick 2 -8
target/branch-demo reduce 5 2
```

The results are 71 and 0. Look for `armature: branch block` and
`armature: jump block` in the build log. A private implementation
computes one Boolean condition or one scalar value used by a successor.
The caller still selects the branch, performs edge moves, and runs stack,
cancellation and collection checks on the original paths. A loop may
execute the private call on every iteration. This mode is experimental
and has no guaranteed speedup.

The host can keep calls into the runtime elsewhere in the function.
A release poll that is still pending when the scalar work begins prevents
substitution on that path. Otherwise an overflow could bypass the
finalizer. The host keeps generator bodies, drop methods, cleanup frames
and instrumented functions on the ordinary path.

For Rust hosts, call `armature_select::block_tails(&body, min_ops, true)`.
Compile each `BlockTail::tail` with the same ABI and source mapping as
[return blocks](#integrate-return-blocks-in-a-compiler-host). Use the type
of `BlockTail::output` for the private result, even if the surrounding
function returns a different type. Assign that one value before the
original terminator. Earlier definitions that other blocks still need
remain in the host. Pass `false` for return blocks only.

Run `scripts/check-mixed-branches.sh` and `scripts/check-mixed-release.sh`
with an optional `--aarch64` to compare control flow, checked arithmetic,
array bounds and finalizer ordering with stock Coil.

## Match an enum through its tag

The mixed compiler calls
`armature_select::compile_projected_bodies(bodies, indices, arch, optimize)`.
It accepts the same scalar bodies and continuations as
`compile_selected_bodies` and also recognizes functions that inspect a
single borrowed boxed enum exclusively through payload-free tag tests.
The first test must end the entry block. Only scalar work that cannot
fail or cause side effects may precede it. For example, the simplifier
compares the signs of two integers before matching the operation. A
checked addition before the match would require preserving its failure
order, so the provider declines it.
A payload binding, an escaping reference or a niche representation
requires the original implementation.

On a successful result inspect `SelectedBody::enum_tag` first. For
`Some(id)`, run the ordinary entry checks, read that parameter's tag
using Coil's checked runtime operation at the original entry terminator,
and preserve the normal failure path. Pass the zero-extended 32-bit tag
as I64 in place of that argument. Keep the remaining parameters, result
convention and arithmetic failure sites unchanged. No object address
crosses the private ABI and `inputs` is `None`. When `enum_tag` is
`None`, use the [projected prefix](#read-fields-of-a-borrowed-object)
for continuations and the [scalar wrapper rules](#compile-continuations-from-rust)
for the private call.

Run `scripts/check-mixed-tags.sh` or `scripts/check-mixed-tags.sh --aarch64`
to compare [the enum fixture](../adapters/fixtures/mixed_tags.coil) with
ordinary Coil. The checks cover unit variants, a variant with fields,
fallback for a payload read and a checked overflow with its caller trace.

## Measure driver coverage

After building the shared library, run `scripts/check-self-projections.sh --cross`
to compile the native Armature driver to an archive and try its functions
through the package provider. The script runs eight recompiled classifiers
for IR widths, shifts, comparisons, vector lanes, x86 immediates and DWARF
types, including 675 signed and unsigned comparison cases per target.
Omit `--cross` for native x86-64 only. To reuse a trusted driver
archive set `ARMATURE_DRIVER_ARCHIVE` to its path.

For an arbitrary trusted archive, inspect the provider without linking
or running the generated code.

```sh
scripts/prepare-archive.sh
LIBRARY_PATH="$PWD/target/adapter" LD_LIBRARY_PATH="$PWD/target/adapter" \
  cargo run --manifest-path target/archive-driver/Cargo.toml \
    --target-dir target/archive-build --features leaves --example coverage \
    -- target/driver.ccoil x86_64
```

The report on standard error separates scalar implementations, continuations
and enum projections, then lists refusals by frequency. These are candidate
counts. The package host still checks runtime dependencies, call conventions,
polling obligations and stack bounds. Use the package audit to measure
actual installation. The optional trailing function names used by the
test script emit unchecked tag implementations to standard output as ELF
assembly with labels `tag_0`, `tag_1` and so on in argument order.

## Bootstrap the command-line driver in a mixed package

After [building the mixed compiler](#run-the-example), build the ordinary
archive tools from the same Armature sources. Package the complete driver
with automatic selection. Keep the build log to check which implementations
were installed. Allow an hour or more with the default debug compiler.
The [optimized compiler](mixed-build.md) retains the debug checks and
is recommended for this build.

```sh
scripts/build-archive.sh
scripts/build-mixed.sh --optimized
scripts/bootstrap-mixed.sh --cross
```

This enables automatic selection, the refusal audit and scalar blocks
before returns, branches and jumps. It writes `target/mixed-driver` and `target/mixed-driver.log`.
Set `ARMATURE_MIXED_COMPILER` to use another build of the mixed compiler.
To repeat just the comparison, run
`scripts/check-mixed-bootstrap.sh target/mixed-driver target/mixed-driver.log --cross`.
To run the full build in GitHub Actions, manually start the
[Coil adapter workflow](../.github/workflows/adapter.yml) and enable
the **bootstrap** input.

Keep one package build per log. The check requires an installed Armature
function and verifies that the installed count matches the selection.
It compares region allocator and atomic helper objects, including
diagnostics when RISC-V atomics are unavailable. Both drivers then recompile
the instruction emitters. The check compares the entire objects, including
relocations, unwind records and line tables. It runs the resulting integer
and floating-point kernels and compares their machine code byte for byte. Omit `--cross`
to run the recompiled emitters on x86-64 only. Use `ARMATURE_DRIVER_ARCHIVE`
to reuse the input archive from the same sources. For individual object
comparisons, `scripts/archive-object.sh` accepts `ARMATURE_EMITTER` as the
path of the driver under test.

This is a partial bootstrap. The package still uses Coil's ordinary backend
for entry wrappers, runtime code and any rejected implementation. With
the pinned compiler and both selection modes, the driver at `164a26f`
installed 17 of 1,890 package bodies, including eight enum classifiers
and the scalar work after the array reads in `vector_packed::word_order`.
It also compiled 52 block endings across 30 distinct function names.
These include 25 branch conditions, 17 jump updates and 10 returns.
The block counts include separate instantiations with the same name.
Examples include AArch64 memory encoding, x86-64 indexed addressing
and RISC-V immediate selection. The two drivers produced identical
bytes for six emitter objects and 36 kernels across three hosts, three
output architectures, two optimization settings and two computations. The macOS and Windows checks
compare object bytes only.

For capacity planning, one Linux x86-64 run of the full
`scripts/bootstrap-mixed.sh --cross` command took 13 minutes 18 seconds
with the optimized host compiler already built. The largest child process
reached 5.44 GiB of resident memory (Linux `ru_maxrss`). This includes
Coil compilation and cross-target testing. It does not isolate Armature's
own memory use. Run full driver builds sequentially on memory-limited
machines.

## Compile functions that call each other

Use `armature_select::compile_package_group` when every direct callee can
be installed together with its callers. It takes the same inputs as
`compile_leaves`. For example, if body 7 calls body 3, include both in
the request. The order controls the returned offsets.

```rust
use armature_select::{compile_package_group, PackageGroup};
use compiler::native_mir::NativeBody;

fn build(bodies: &[NativeBody]) -> Result<PackageGroup, String> {
    let group = compile_package_group(bodies, &[7, 3], "aarch64", true)?;
    // offsets[0] is body 7. offsets[1] is body 3.
    Ok(group)
}
```

The input must contain at least one definition. Supply each body once.
Each call must resolve to exactly one selected MIR label with matching
parameter and result types. Calls may go forward or backward in the
selection. Recursion, managed values and external
dependencies are unsupported. A refusal returns one error for the entire
group. Keep the original implementation of every member in that case.

`compile_package_group` requires a single scalar result at every call and
entry. Use `compile_package_result_group` for a mix of single results, pairs
and wider returns. Both APIs take the same arguments. The second checks
every result field against its callee, including fields the caller ignores.

```rust
use armature_select::{compile_package_result_group, package_output_words, PackageGroup};
use compiler::native_mir::NativeBody;

fn build(bodies: &[NativeBody], indices: &[usize]) -> Result<(PackageGroup, Vec<usize>), String> {
    let group = compile_package_result_group(bodies, indices, "x86_64", true)?;
    // slots[i] gives the buffer size in words for group.offsets[i].
    let slots = indices.iter().map(|&id| package_output_words(&bodies[id].mir, false)).collect();
    Ok((group, slots))
}
```

Use the [unchecked result convention](#return-multiple-scalar-fields) for
each external call. For instance, a five-field entry returns the first
two words in registers. Append a pointer to three aligned words for the
remaining fields. Internal calls handle their own buffers. Calls in the
same basic block share a stack slot sized for the largest result tail.
The caller reads each field before reusing that slot, so a previous
result can remain live across a later call.

Both APIs above reject arithmetic that requires runtime checks. Use
`compile_checked_package_group(bodies, indices, arch, optimize)` to allow
the same checked integer operations as individual checked leaves. **Every
entry returns two I64 words**, including functions with no local checks.
For each entry append a pointer to
`package_output_words(&bodies[indices[i]].mir, true)` writable I64 words
if that count is nonzero. A two-field function needs one output word.

* A zero second word means success. Decode the first word as the bits
  of field 0 and read fields 1 onward from the output buffer.
* A nonzero second word is the [failure reason](handoff.md#returning-check-failures-128).
  The first word identifies the original check, even through nested calls.
  The external output buffer remains untouched. No later checks run.

Use the same selection order when decoding failures. For example,
`package_failure_site(&[7, 3], site)` returns `Some((3, ValueId(4)))`
for site `0x00000001_00000004`. The upper 32 bits select position 1
in the request and the lower 32 bits identify the MIR destination in
body 3. An invalid position returns `None`. Site zero is valid.

These group APIs require forward branches. To allow loops within group
members, use `compile_unpolled_checked_package_group` with the same arguments
and checked return convention. First establish that every loop in every
selected function can [run without runtime polls](#compile-loops-that-need-no-runtime-polls).
Calls can occur inside loops. The call graph must remain acyclic. The
adapter checks dominance on backedges and rejects edges into entry and
parallel branch edges with ambiguous phi inputs.

The output is one position-independent region of Linux x86-64, AArch64
or RV64 LP64D code (both `riscv64` and `riscv64+v`). Copy all of `group.bytes` together to a
base aligned to `group.align`. Each entry address is the base plus
`group.offsets[i]`. The code already contains relative calls. Splitting
or reordering it invalidates those calls. Use the scalar argument and
return conventions described above.

Check `group.stack_bytes[i]` against the available stack before invoking
entry `i`. This [conservative bound](handoff.md#budget-the-stack-for-a-group-of-direct-calls)
covers the entire call chain, including temporary storage for wide results
inside the group. Allow separate space for the host's arguments and any
host-owned result buffer. To allow entry at any function, use the largest
bound in the vector. The group has no unwind metadata, stack checks or
runtime polls. The mixed compiler uses [continuations](#keep-leading-calls-in-coil)
for eligible callers so that Coil still performs its per-call checks.

See [the Rust example](../adapters/archive/examples/leaf-abi.rs) for
assembly embedding, or the [C interface](handoff.md#budget-the-stack-for-a-group-of-direct-calls)
to compile typed words and copy a group into a JIT mapping.

## Test the raw calling convention on Linux

From an x86-64 Linux host with the toolkit and matching Coil sources,
run the following commands. The cross check requires Clang, LLD and
QEMU user mode. Omit `--cross` for just the native test.

```sh
scripts/build-adapter-library.sh
scripts/check-leaf-abi.sh --cross
```

For a separate stack check, install `unicorn==2.1.4` in the Python
environment and run `ARMATURE_CHECK_STACK=1 scripts/check-leaf-abi.sh --cross`.
The [instruction-level test](../testing/group_stack.py) tracks the stack
pointer and memory accesses through nested calls, failure returns and
loop iterations and verifies that they stay within the reported bounds.

The [Rust example](../adapters/archive/examples/leaf-abi.rs) loads
[these functions](../adapters/fixtures/leaf_abi.coil) from a Coil archive,
calls `compile_package_functions` and `compile_package_results` and embeds each byte slice
at its required alignment. The [C caller](../tests/leaf_abi.c) tests
stack arguments, two- and five-field results, exact NaN payloads, negative
zero and unchanged output buffers after overflow. It runs without a Coil runtime
on the destination. All four profiles also test a direct call group
with a Boolean stack argument and integers and doubles live across calls.
A second group returns 15 fields assembled from two five-field calls,
a pair and a triple. The test checks the exact bits of every field and
the words immediately outside the output buffer. A checked group tests
nested failures and verifies the output buffer stays intact on failure.
A loop calls a three-field function up to 1,024 times and checks that
an overflow on the fourth call preserves the original failure site.
Both RISC-V profiles exercise the scalar calling
convention here. For vector instructions see [RISC-V](riscv64.md).

## Measure batch memory on Linux

After building the shared library, use the same Coil source checkout as
above. The archive preparation script reads the checkout's working tree.

```sh
scripts/prepare-archive.sh
LIBRARY_PATH="$PWD/target/adapter" LD_LIBRARY_PATH="$PWD/target/adapter" \
  cargo run --manifest-path target/archive-driver/Cargo.toml \
    --target-dir target/archive-build --no-default-features \
    --features leaves --example leaf-batch
```

The [probe](../adapters/archive/examples/leaf-batch.rs) requests one
1,024-value function 128 times so the caller's input storage stays fixed.
It times the provider call and reads the process peak resident memory
(`VmHWM`) from Linux. This includes the shared library and excludes Cargo
and the Coil frontend. On one x86-64 Linux host, median peak memory across
three runs fell from 39.0 MiB with cloned MIR and fixed 128-body batches
to 23.1 MiB with borrowed MIR and the value budget. Both versions emitted
791,808 bytes of code. Results depend on the host, compiler and workload.

A separate comparison on Linux x86-64 used the same probe with the
ELF extraction path at `07070e4` and the packed leaf API. After one
warm-up per version, nine runs per version alternating the order gave
median peak memory of 26.3 MiB and 21.3 MiB respectively. Median process
CPU time was 1.00 s and 0.94 s. Both produced 791,808 code bytes. These
measurements include starting the probe and loading its shared library.
