# Backend decisions and implementation order

This record connects the [open research issues](https://github.com/ardax-corp/armature/issues)
to specific decisions. Measurements in the issues describe an earlier
revision. Repeat them on the same host and compiler before comparing changes.

## Extending scalar types

The IR uses `Width` for scalar types. [Scalar conventions](targets.md#floating-point-encoders)
combine the integer `Abi` with a separate floating-point register sequence. Keep the
[planned scalar work](../ROADMAP.md#scalar-coverage) independent of any
particular frontend. The following rules guide new APIs.

- Preserve a value's logical type through verification, transforms,
  block parameters and calls. Storage size alone cannot distinguish
  I32 from F32. Keep boolean values canonical across optimizations and
  make conversion from an arbitrary integer condition explicit.
- Let a target classify a typed signature into argument and result
  locations. Track register class alongside register number so integer
  and floating-point register zero can be live together. Include mixed
  signatures, stack overflow arguments and caller saves in ABI tests.
- Keep symbol references independent of the call signature. Direct and
  indirect calls with the same signature use the same ABI classification.
  Relocations only describe how to patch the encoded instruction.
- Require explicit target features and reject unsupported operations
  before emission. Test optimizations against the language-independent
  operation semantics, including NaNs and signed zeros. Reassociation and
  contraction require a defined rounding contract.

## Compilation cost per function

The [cost baseline](costs.md) measures every graph pass on and off across
eight workloads. This section follows one function across revisions.

The [stage benchmark](../README.md#instruction-counts-for-small-functions)
tracks [#43](https://github.com/ardax-corp/armature/issues/43) separately
from parallel throughput and cache hits. These are host instructions per
function on the branch-heavy loop in #35, measured with Callgrind 3.24,
Coil build `0.1.0-a798e38240454edc10440a55feb22b78`, and 100 extra
iterations per stage. All three builds produced the same 274 x86-64 bytes.

| Stage | c2bc1f6 | b113fbb | 0f26c47 |
| --- | ---: | ---: | ---: |
| Constant folding | 12,709 | 12,708 | 12,704 |
| Branch propagation | 89,004 | 4,941 | 4,941 |
| Jump bypass | 2,239 | 2,239 | 2,239 |
| Block merging | 11,998 | 11,998 | 11,998 |
| Division reduction | 34,007 | 26,627 | 4,958 |
| Value reuse | 37,265 | 37,265 | 10,990 |
| Dead-value elimination | 152,311 | 73,244 | 16,657 |
| Block scheduling | 46,045 | 46,043 | 46,041 |
| Verified emission | 932,182 | 534,448 | 512,365 |
| **Total** | **1,317,760** | **749,513** | **622,892** |

The total fell 52.7% on this fixture, exceeding the 50% target.
A second comparison with 5,000 extra iterations measured 1,318,488
instructions before and 623,273 after, again with identical output.
The timings on a shared host varied too much to infer a wall-time gain.

A later comparison against `64777d5` used the same compiler and 100 extra
iterations per stage. Both builds emitted identical 90-byte x86-64 code.
The smaller body reflects intervening changes to code generation.

| Stage | 64777d5 | With loop shortcuts |
| --- | ---: | ---: |
| Block scheduling | 15,302 | 4,308 |
| Verified emission | 448,413 | 421,621 |
| **All nine stages** | **529,796** | **492,008** |

This reduces the total host instruction count by 7.1% on the example.
Run `scripts/bench-graphs.sh --instructions --rounds 100 --output body.bin`
on each revision and compare both output files to check code identity.

Dead value removal needs one reverse sweep over the blocks and builds
predecessor lists only if a later iteration uses a value that the sweep
did not see. Run the [liveness comparison](../testing/dead_values.coil) with
`coil --root src --root testing --root ../coil-stdlib/src testing/dead_values.coil`.
It checks 634,044 verified graphs against a direct fixed-point calculation,
including repeated and permuted arguments on loop backedges. 30,545 of them
are fully live and must keep their block objects.

- For graphs of up to 16 blocks, a bounded depth-first walk can prove
  that the blocks are already in the required order without allocating
  traversal tables. A different finish order or an unreachable block
  sends the graph through the usual scheduler.
- When an integer leaf has one contiguous natural loop in reverse
  postorder, the allocator can find its spill requirements directly
  from that interval. A single scan records the last forward predecessor
  of each block to pick the same register hints as the full analysis.
  Nested loops and multiple entries still use the dominator tree.
- Branch propagation checks whether any exit could change before allocating
  flow tables. A function argument passed through an unconditional entry
  jump remains unknown even when a backedge supplies a constant.
- Division reduction finds a local constant divisor before allocating
  a replacement block. Value reuse checks short blocks for repeated
  expressions and identities before allocating a candidate table.
  A mask collision always falls back to an exact check.
- For up to 32 blocks with fewer than 64 values each, dead-value
  elimination first tries to prove every value is live. A bit marks
  a proven use. An edge propagates only the arguments whose destination
  parameters are marked. The first reverse sweep marks both trap operands,
  calls, stores and vector writes. Later sweeps skip complete blocks
  and follow operands only for newly live values. Three sweeps cover
  a common loop where an accumulator exposes another carried input.
  Any uncertainty falls back to the full analysis, including for larger
  graphs.
- The full analysis reuses a flat stack of block and value IDs.
  Its capacity follows peak pending work. Once every value is marked,
  tracing can stop without rebuilding any blocks.
- Matching width tags avoids structural equality calls in the verifier.
  Native graph dispatch checks for wide and floating values in one scan.
  After wide expansion it checks the new types again because legalization
  can introduce register pairs.

### Follow-up on the 104-byte loop

After register placement changes reduced the loop to 104 bytes, we
measured a fresh baseline at `ecffe93` and repeated the measurement with
5,000 extra iterations per stage. Both builds emitted the same 104 bytes.

| Host instructions per function | ecffe93 | With fast paths |
| --- | ---: | ---: |
| Block scheduling | 46,118 | 15,338 |
| Verified emission | 512,267 | 447,997 |
| **All nine stages** | **624,544** | **529,559** |

This reduced instruction count by 15.2% on this fixture. Counting Linux
allocator calls with [the wrapper](../benchmarks/allocations.c) over
1,000 additional iterations gave 20 → 5 calls for scheduling and
242 → 199 for verified emission. These counts do not measure peak memory.
The benchmark's `--compare-code` check found identical output for all
120 bodies across the three native targets, including both block orders.

Scheduling can directly use reverse postorder for acyclic graphs and
when it proves a single natural loop is already contiguous. Other graphs
still use dominance and full loop placement. Scalar blocks skip vector
requirements. Register placement builds its literal lookup table only
when needed and avoids repeated operand decoding. Verification still
checks widths and operand bounds before emission.

### Keeping inferred widths in the caller

Returning a scratch vector across a function boundary can trigger a
copy of its contents in Coil. The verifier now fills a caller-owned row
and returns only the check result. Pass batches keep that row across
successive blocks and passes. Full verification still allocates a distinct
row per block because the target needs all the types at once. Checking
for a high-half multiply also uses a tag match in the emitter's hot path.

Compared with `6f1e783` on Linux x86-64 using Coil build
`0.1.0-a798e38240454edc10440a55feb22b78` and Callgrind 3.24,
the [stage benchmark](../README.md#instruction-counts-for-small-functions)
with 100 extra iterations produced the same 90-byte loop.

| Measurement | Before | After |
| --- | ---: | ---: |
| Host instructions per verified emission | 417,721 | 392,203 |
| Host instructions across all nine stages | 489,517 | 464,933 |
| Allocator calls per verified emission | 187 | 173 |
| Allocator calls for the validation benchmark | 5,628 | 428 |

The emission allocation count uses the Linux allocator wrapper on
`benchmarks/stages.coil`, subtracting one run of stage 8 from 1,001
iterations and dividing by 1,000. Run `scripts/bench-validation.sh`
for the last row. It includes startup, fixture construction and 200
runs of eight identity passes. These counts measure allocator
traffic. Peak memory and elapsed time depend on the workload and host.
The graph benchmark's `--compare-code` check matched all 120 bodies
across x86-64, AArch64 and RV64 in both block orders.

### Integer block allocation

The integer allocator marks exit operands in its last-use table before
walking the block backwards. This avoids copying both edge argument
lists and keeps repeated reads at the same end position. The scalar path
and the integer path share the choice of physical comparison operands.
When a block contains no instructions and every parameter already has
an incoming register, its last-use table becomes the result row. Dead
parameters keep their `-1` entries. Partial register mappings still use
the full allocation and spill policy.

For a leaf graph of up to sixteen blocks, the allocator can prove that
all blocks are reachable in reverse postorder and belong to a layout
with one contiguous natural loop. The traversal uses a bit per block.
A successful proof lets the loop planner share one identity vector for
the order and its inverse. Other graphs use the general traversal.
The bound only limits the shortcut.

Compared with `d87ceb5` using the same compiler and Callgrind setup as
above, the branching loop still emitted 90 bytes.

| Measurement | Before | After |
| --- | ---: | ---: |
| Allocator calls per verified emission | 173 | 155 |
| Host instructions per verified emission | 392,203 | 372,564 |
| Host instructions for block scheduling | 4,542 | 4,658 |
| Host instructions across all nine stages | 464,933 | 445,411 |

The bounded traversal now checks missing exits and negative targets
before using a block number as a rank. This adds a small cost to
scheduling. Verified emission uses 5.0% fewer host instructions overall.

For a wider comparison, run `scripts/bench-graphs.sh --allocations`.
The table sums the allocator calls for one direct compilation of each
of the twenty cases on Linux, using 100 extra iterations per case to
subtract startup. Every case used fewer allocator calls. The diamond
chain accounted for most of the savings. All 120 generated bodies
matched byte for byte, including the scheduled layouts.

| Target | Before | After |
| --- | ---: | ---: |
| x86-64 | 5,348 | 4,939 |
| AArch64 | 5,246 | 4,840 |
| RV64 | 5,271 | 4,862 |

### Sparse block transfers

An edge can forward many values while only one or two need to move.
For single-word block arguments, the emitter records the indices of
the first two changes, skipping unused destinations and values already
in place. A third change sends the full edge to the general scheduler.
This adds a scan of the prefix on dense edges while avoiding a temporary
source vector on sparse ones. Paired values still expand both words
before scheduling so aliases across the two halves stay visible.

Two dependent moves run in the order that preserves both inputs.
A swap uses the target's pointer scratch register to save one input,
leaving the temporary register available for stack reloads. When two
registers need the same spilled value, the second copies the first.
The [move tests](../tests/sparse_moves.coil) compare the operation order
and scratch registers with the general scheduler on all three CPUs.

Compared with `3777e05`, verified x86-64 emission of the branching loop
fell from 373,313 to 370,935 host instructions per function (0.64%).
The emitted body remained 90 bytes. This is the emission stage of
[the instruction benchmark](../README.md#instruction-counts-for-small-functions)
with Coil 0.1.0, `--release --fold-calls off` and Callgrind 3.24.
Counts subtract one iteration from 501 and divide by 500.

The allocation probe above measured the following totals for direct
compilation of the twenty graphs. The diamond chain saved 64 calls
per target. No case increased its count. All 120 bodies matched byte
for byte across the original and scheduled block orders.

| Target | Allocator calls before | Allocator calls after |
| --- | ---: | ---: |
| x86-64 | 4,940 | 4,872 |
| AArch64 | 4,841 | 4,775 |
| RV64 | 4,863 | 4,794 |

### Selecting the scalar calling convention

An integer-only graph can still need ABI-specific argument placement
for a variadic call, even with an empty tail. The same dispatch scan
recognizes private stack objects and calls that use hidden result
buffers. `node_requirements` matches the node kind once and inspects
the result width only for calls that can return a buffer.
`needs_scalar_nodes` exposes the ABI decision alone.
Recording a callback position does not change this decision.

A focused Callgrind 3.24 test on x86-64 Linux measured 7,322 host
instructions per scan with the implementation at `ee4370c` and 3,339
with the combined match. This measures the scan alone. The input was
32 consecutive `Node::Apply(Binary::Add, i, 0)` nodes for `i` from 0
through 31, forcing a full traversal. Both versions used the same
function-pointer loop and Coil build as above, with `--release` and
`--fold-calls off`. Counts subtract the 10-iteration total from the
1,010-iteration total and divide by 1,000.

On the [branching loop](../benchmarks/stages.coil), verified emission
went from 368,493 to 367,515 host instructions per function including
the new callback support. This comparison used 100 extra iterations
of stage 8. Both builds emitted the same 90 bytes of x86-64 code.

### Sharing the kernel and calling convention scan

After wide values are expanded, an integer graph can still contain a
SIMD kernel that reads and writes memory through integer addresses.
`graph_requirements` combines the decisions needed by native emission.

| Result | Next step |
| --- | --- |
| `Plain` | Proceed directly to integer register allocation. |
| `Kernel` | Check the kernels against the target's packing rules. |
| `ScalarAbi` | Use scalar argument placement and check kernels with the appropriate register bank. |

A kernel alone cannot end the scan. A later stack slot, variadic call
or indirect result can change register availability, even in another
block. A scalar ABI requirement can end it because that path already
checks for kernels. If expansion changes the graph, verify the new
widths and classify the result again. Target plugins still receive
the same graph and width table.

On the [branching loop](../benchmarks/stages.coil), verified emission
(stage 9) used 368,862 host instructions per function, down from 370,935
at `a902a73` (0.56%). Both builds produced the same 90 bytes.
The twenty graph benchmarks also produced byte-identical bodies
in both block orders on x86-64, AArch64 and RV64.

This instruction count measures the integer path on x86-64 Linux with Coil 0.1.0,
`--release --fold-calls off` and Callgrind 3.24. Subtract the count
for one iteration from the count for 501 and divide by 500.

### Cost of load forwarding

The [standard scalar pipeline](pipeline.md) now includes load forwarding
before value reuse. The stage benchmark numbers it as stage 5 and
verified emission as stage 9. The nine-stage measurements above predate
this change.

The branching loop contains no loads. On x86-64 Linux with Coil 0.1.0
and Callgrind 3.24, the pass used 4,418 of 456,947 host instructions
across ten stages (0.97%, 100 extra iterations per stage). All runs
emitted the same 90-byte body. This measures the scan when there is no
work to do. It excludes the per-pass validation performed by
`transform_graph_many` and does not predict the cost on memory-heavy
graphs. Use the [raw memory example](coil.md#compile-raw-memory-operations)
to check a case where the pass changes generated code.

## Parallel compilation and reuse

[Parallel compilation #33](https://github.com/ardax-corp/armature/issues/33)
and [incremental builds #34](https://github.com/ardax-corp/armature/issues/34)
share a [relocatable function](modules.md#compile-functions-independently).
Workers build graphs locally or thaw a `portable::Snapshot` and return a
value-only `compiled::Body`.
The module owns symbol resolution, layout and publication. The batch
compiler schedules up to 32 functions per thread per round. This bounds
the number of speculative results while amortizing thread startup. A
slow range can delay the next round. The caller retains the original
graph list and participates in lowering. [Persistent caching](cache.md)
uses the same function representation with caller-owned storage.

- Move mutable call and trap logging out of work sent to a worker. Collect
  function-relative offsets during emission and associate them with the
  caller's keys at commit. Discard offsets from failed short-branch attempts.
- Keep the target and enabled features, signature and call contracts,
  relocations by name, site offsets and unwind rules together. A module
  must check compatibility before changing its symbol table. Never persist
  process addresses or mutable log handles.
- Commit in input order, reporting the earliest failing definition in that
  order. Bound the number of outstanding results so a slow first function
  cannot cause the entire module to accumulate in memory.
- Version the encoding and the code generator separately. Include the
  graph, target ABI and features, optimization pipeline, instrumentation
  and any external lowering facts in the lookup key. A changed callee
  that was inlined must invalidate its callers. A change behind a stable
  out-of-line call with an unchanged signature need only rebuild the callee.
- Let the caller own storage and eviction. A file store should publish
  complete entries atomically, reject malformed lengths and incompatible
  records as misses, and provide a size bound or explicit pruning.

Compare object and JIT bytes against a clean sequential build, including
relocations, unwind data and sites. Use `scripts/check-cache.sh` to measure warm builds
and single-function edits, counting hits and recompilations.

### Batch compilation costs

Run `scripts/bench-parallel.sh --repeat 3` on Linux. The script verifies
each complete object against direct emission. These example medians use
512 functions with unwind tables on a shared AMD EPYC 9V74 host with a
four-CPU quota, Coil 0.1.0 release mode and an x86-64 Linux target. Wall
and CPU times cover the whole process including graph construction and
object output. Peak memory is Linux VmHWM. Direct uses the ordinary graph
writer. One thread includes independent body construction and installation.

| Graphs | Threads | Wall ms | CPU ms | Peak KiB |
| --- | ---: | ---: | ---: | ---: |
| small | direct | 46.86 | 45.01 | 9696 |
| small | 1 | 59.75 | 59.28 | 10140 |
| small | 2 | 45.24 | 68.66 | 10820 |
| small | 4 | 50.52 | 85.73 | 11436 |
| mixed | direct | 153.47 | 152.63 | 13320 |
| mixed | 1 | 191.88 | 185.97 | 13660 |
| mixed | 2 | 138.72 | 231.26 | 14872 |
| mixed | 4 | 211.46 | 454.65 | 16000 |
| large | direct | 513.37 | 512.74 | 24504 |
| large | 1 | 456.62 | 455.09 | 24768 |
| large | 2 | 275.38 | 471.64 | 25276 |
| large | 4 | 193.46 | 551.92 | 24936 |

These are synthetic workloads and timings vary with contention. The
large graphs benefited most in this run. Four threads made the mixed
workload slower and increased peak memory. Measure the intended workload
before enabling parallelism. Use `--workload large`, `--target aarch64`,
`--functions 1024` or `--no-unwind` to vary the experiment.

## Direct Coil handoff

[Issue #30](https://github.com/ardax-corp/armature/issues/30) tracks the
in-process interface. The [typed profile](handoff.md) implements
the standalone 1.0 input, scalar operations (1.1, bit 0), fixed C
calls (1.2, bit 1), two-field results (1.3, bit 2), by-value
pair arguments (1.4, bit 3), compact F32 pairs (1.5, bit 4),
[scalar memory](handoff.md#scalar-memory-16) (1.6, bit 5),
[local stack storage](handoff.md#local-stack-storage-17) (1.7, bit 6),
[opaque handles](handoff.md#opaque-handles-18) (1.8, bit 7),
[fallible handle calls](handoff.md#fallible-handle-calls-19) (1.9, bit 8),
[failure returns](handoff.md#failure-returns-110) (1.10, bit 9),
[checked arithmetic](handoff.md#checked-arithmetic-111) (1.11, bit 10),
[integer powers](handoff.md#integer-powers-112) (1.12, bit 11),
[bounds checks](handoff.md#bounds-checks-113) (1.13, bit 12),
[borrowed projections](handoff.md#borrowed-projections-114) (1.14, bit 13),
[vector kernels](handoff.md#vector-kernels-115) (1.15, bit 14) and
[128-bit integers](handoff.md#128-bit-integers-116) (1.16, bit 15)
in the Linux shared library. The pair extension encodes each field
type in order. For two 64-bit fields the adapter lowers construction
and extraction to `Node::Words` and `Node::Word`. The target owns
result placement and temporary storage.
I128 remains one typed value until target lowering. A producer can
express full-width arithmetic before choosing which words to extract.
This keeps carry propagation, division expansion and ABI padding in
the existing Coil backend. Win64 rejects wide signatures before code
generation and still accepts wide values within scalar wrappers.
For the [wide fixture](../tests/typed_host.c), `host ARCH 1 wide` produced
the following ELF function sizes in bytes, excluding padding. The division
case stores both quotient and remainder and exercises the shared division
loop. It needs no external arithmetic helper.

| Kernel | x86-64 | AArch64 | RV64 |
| --- | ---: | ---: | ---: |
| `wide_madd`, high word after multiplication and addition | 56 | 60 | 56 |
| `wide_extend`, mixed sign and zero extension | 57 | 52 | 52 |
| `wide_rotate`, in-place variable rotation | 116 | 96 | 92 |
| `wide_divmod`, unsigned division with remainder | 505 | 244 | 260 |
| `wide_high`, low product plus unsigned and signed high halves | 820 | 300 | 412 |

The vector extension carries the whole expression as one `Node::Vector`.
Only buffer operands need remapping when earlier instructions expand.
Keeping lane operations together lets a target schedule them or choose
scalar expansion after optimization. All buffer operands pass through
the same handle checks as scalar loads and stores.

For the [typed vector fixture](../tests/typed_host.c), ELF symbol sizes in
bytes with optimization and memory enabled, unwind tables disabled
(`host ARCH 1 vectors` using the host built by
`scripts/check-typed.sh`, then `readelf -Ws` on its output) were

| Kernel | x86-64 | AArch64 | RV64 | RV64+V |
| --- | ---: | ---: | ---: | ---: |
| `reverse4`, reverse a four-lane sum | 25 | 28 | 68 | 40 |
| `shift8`, shift eight halfwords by individual counts | 190 | 28 | 212 | 24 |
| `bytes16`, byte addition followed by XOR | 28 | 24 | 700 | 28 |

Multi-step shifts on SSE2 and scalar byte arithmetic on baseline RV64
can cost hundreds of bytes. Keep this distinction visible
to future automatic vectorization cost models. These sizes describe
explicit kernels and do not establish a speedup.

Memory operations require separate host permission. Scalar accesses lower to
ordinary scalar IR with signed byte offsets, so existing optimizations
can reason about their widths, dependencies and aliasing. Record
fields have explicit addresses independent of the call ABI.
Readers reject unknown required bits before processing individual
instructions. Imports and definitions share one signature table. The
target writer records relocations only when a named call survives.
The adapter reads a borrowed word array, verifies signatures before lowering
bodies, and emits one function at a time. An optional source map keys
entries, calls and traps by function and input word. The managed records,
materialized layouts and richer source origins below remain a proposal. The
[archive and source bridge](coil.md#compile-in-process-on-linux) uses
format 35 by default.
Coil's default compiler driver remains unchanged. Keep format 35
and its existing rounding, ownership and calling conventions intact.

### Direct scalar producer

The optional [Rust producer](../adapters/archive/src/typed.rs) connects
Coil compiler bodies to the public typed protocol. It requests 1.11
for ordinary scalar groups, 1.12 when integer powers are needed, 1.13
for bounds checks and 1.14 for imported borrowed results. It converts MIR
phi operands into incoming edge arguments and propagates other uses
backward to their defining blocks. Sorted live-ins follow the phis in
each block signature. A local ID table is reused across blocks.

Scalar MIR selections lower to [one typed instruction](handoff.md#scalar-selection-126).
The condition and both arms keep their existing IDs. This avoids a
live-value scan and a continuation block per scalar choice. The text
and binary readers use the same backend node. A comparison used only
as the condition can stay in predicate form. A comparison used as a
Boolean arm needs a materialized value.

Callback choices still split the source block. Only these selections
require a reverse scan to find values needed after the choice. Both
edges pass the selected callback first, followed by the live values.
This keeps handle validation separate from scalar bit selection.

The typed and format 35 paths share the [power loop](../interface/typed/power_loop.coil).
Format 35 inserts the loop before assigning block-local IDs, so the usual
guard pass checks its products. The typed path already has local IDs.
It carries later uses alongside the factor, remaining exponent and
accumulator. The negative exponent and both overflow edges share one
failure block for the expression, including when source lines are enabled.

With [`--typed --libm`](coil.md#send-coil-scalars-directly-to-the-typed-interface),
the producer scans the selected bodies for floating power and remainder
before writing block records. It appends the required F64 signatures
after any trap reporter, then emits ordinary calls with source positions.
The math symbols require no new protocol feature or target hook.

The [direct C adapter](../adapters/archive/src/externs.rs) checks each
binding against the original declaration, including signedness. Only
functions with cleanup need a bitmap of suppressed MIR definitions.
Each linked call must have three rooted loader words with matching
clears and releases, and the cleanup pad must release precisely those
homes before resuming the unwind. Suppressed definitions receive no
local IDs. Escaping uses therefore fail translation. The adapter converts
scalar carriers around an ordinary typed call and records the call's
own word offset for debugging. ABI placement stays in the backend.

Signed arithmetic carries a literal site
and optional reporter. The Coil library splits blocks at checks and
passes only live values to each continuation. Call and trap
origins are recorded only when the caller requests source lines, using
absolute word offsets after any extra precision or boolean conversions.
Instruction selection, optimizations, ABI placement and object emission
remain in the Coil library. No target code depends on Coil MIR.

The [fixture](../adapters/fixtures/direct.coil) exercises an invariant
call, a join, loop-carried values and explicit single-precision rounding.
The Linux ELF symbol sizes below are bytes for the floating-point
loop (`typed_accumulate`) and checked integer loop (`typed_series`),
using the same Coil capture with `--optimize --unwind-tables --debug-lines`.

| Target | Float format 35 | Float typed | Integer format 35 | Integer typed |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 294 | 284 | 249 | 290 |
| AArch64 | 224 | 216 | 240 | 292 |
| RV64 | 260 | 252 | 228 | 280 |

With source lines enabled the typed path emits a separate failure block
per check so each trap can carry its own source location. Format 35
shares one failure block per function. Without source lines, the typed
path remembers the most recent failure block and reuses it when the
reporter matches. This costs one block index and reporter reference
per function during lowering. Each incoming edge carries its own site
and, when reasons differ, its own reason.

The following sizes cover the same integer loop with `--typed --optimize
--unwind-tables`. The two right columns include a `report` import.
The separate columns reproduce the previous layout by adding
`--debug-lines`.

| Target | Separate | Shared | Separate with reporter | Shared with reporter |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 290 | 249 | 401 | 286 |
| AArch64 | 292 | 240 | 412 | 280 |
| RV64 | 280 | 228 | 388 | 264 |

Sharing saves 41 to 52 bytes without a reporter and 115 to 132 bytes
with one. The [branch simplifier](blocks.md#simplifying-branches)
lets a branch consume the comparison directly, eliminating a redundant
Bool conversion in the loop. That change alone saved 22 bytes on x86-64,
12 on AArch64 and 8 on RV64 between `74c9f51` and `ed1467a`.
Pairing the low and high products then saved 10 more bytes on x86-64
for typed input and four for format 35. With source lines disabled,
both paths now produce the same code size on all three Linux targets,
with or without the reporter.
These sizes measure code only, excluding debug and unwind sections.
They do not measure execution time or compiler memory.

Run the [source example](coil.md#send-coil-scalars-directly-to-the-typed-interface)
with and without `--typed` and inspect `readelf -Ws target/direct.o`
after each build. The test compares behavior between the two handoffs.
Within the typed path it also checks byte equality between captured and
archived inputs for this target-independent source.

The same fixture includes `typed_checked_choices`, a loop with two
selections and a checked accumulator. To measure the effect of replacing
continuation blocks, compile [direct.coil](../adapters/fixtures/direct.coil)
with call folding and automatic parallelization disabled. Select
`typed_pick_int,typed_pick_bool,typed_pick_float,typed_checked_choices`
in that order and use `--optimize --unwind-tables`. Read function sizes
from `readelf -Ws`. Both readers emit identical objects for this group.
The table compares continuation blocks with the current scalar selects.

| Linux target | Integer choice (bytes) | Boolean choice | F64 choice | Checked loop |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 36 → 23 | 39 → 32 | 24 → 24 | 176 → 159 |
| AArch64 | 40 → 32 | 48 → 40 | 40 → 40 | 168 → 136 |
| RV64 | 64 → 52 | 52 → 48 | 72 → 72 | 192 → 192 |

The first scalar implementation used 202 bytes for the x86-64 loop and
152 for AArch64. Reusing a dying condition register lets both encoders
consume the flags directly when both choices stay live. The typed reader
also converts an I32 comparison to Bool. The optimizer bypasses that
conversion at the select and preserves it for any other uses. On x86-64
the loop now saves one nonvolatile register and issues two `cmovl`
instructions without materializing the comparisons. The RV64 loop size
is unchanged. These measurements describe code size only.

### Opaque handle verification

The optional [verifier](../interface/typed/handles.coil) runs on logical
IDs before pair expansion and optimization. It tracks one role per local
value in the current block, and retains only parameter and edge roles
for join checks. The cost is linear in values, operand uses and edge
arguments. Each block starts with an explicit ownership contract, so a
loop needs no iterative dataflow pass. Ordinary scalar groups skip these
checks. Opaque handles become I64 operands in core IR. They carry no
implicit uniqueness, alias or purity guarantees.

[Managed pair results](handoff.md#managed-pair-results-123) encode the
two ownership bits in the adapter's result role. The verifier keeps
one pending pair ID until both projections have been read. At entry,
a forward cursor visits managed parameters in declaration order.
Packing consumes scalar owners and increments a count of pending
transfers. Only a matching call or return can clear this count. No
exceptional site needs a second cleanup list for packed owners. No call
or branch can observe a partially unpacked record. Each projected owner
then follows the same rules as any other handle. The core IR still sees
the ordinary pair width and can optimize the projections after verification.

The [1.22 extension](handoff.md#handle-cleanup-on-unwind-122) snapshots
caller obligations after checking each call. A conditional transfer
remains with the original caller on throw. At block entry the verifier
counts surviving conditional inputs. Edges cannot duplicate them or
create new ones, so comparing this count to the signature is sufficient.
An unconditional transfer reduces the count before checking the call.
A pending conditional transfer still counts until the success edge.
This keeps the check constant time at each call, even with no local
cleanup to emit. Newly produced owners exist only on
normal return. A per-block cursor scans new values and compacts the
outstanding owner list. The adapter tags protected calls with private
operands so graph passes can move or remove them together with their
owner uses. After optimization it restores the original call signature,
including callback debug information, and gives the resulting local IDs
to [ELF cleanup](modules.md#release-a-local-owner-outside-the-argument-list).
The ordinary typed path keeps its existing emitter.

The [direct producer](coil.md#pass-managed-handles-directly) maps
`HeapRef` parameters to borrows or to owners for consuming twins.
A retained return uses the retain hook's result ID. The original
borrow stays borrowed and the MIR unit token has no usable handle ID.
An owned call result can pass directly to the return terminator. An
inserted count operation without its own source span uses the block
terminator's location when known, then the entry anchor.

For [the retained selector fixture](../adapters/fixtures/retained.coil)
with `--optimize --unwind-tables`, the direct and format 35 paths produced
byte-identical Linux objects. The measured `choose_text` and `sign_text`
sizes were 48 and 84 bytes on x86-64, 52 and 84 on AArch64 and 88 and
140 on RV64. The [mixed runtime test](../scripts/check-direct-handles.sh)
redirects six compiled entries and checks six retains, three releases
and fifteen lengths against actual Coil objects, with output compared to
the native and Wasm engines.

[Scalar vector constructors](coil.md#allocate-scalar-vectors-directly)
use existing typed slot, store and fallible-call records. Each allocation
adds two blocks. The success edge forwards exactly one owner. Failure
forwards no handle and reports the original allocation site before trapping.
Only the runtime hook interprets the storage kind or packs the words.
The temporary buffer costs eight bytes per element before frame alignment
and spills. The [mixed fixture](../adapters/fixtures/direct_arrays.coil)
checks 21 allocations and 21 initial retains against the Coil runtime.

For [samples.coil](../adapters/fixtures/samples.coil), with
`--typed --array-new test_array --allow-memory --optimize --unwind-tables`
and no reporter, the measured ELF function sizes in bytes include the
zero-result check and hard trap. They exclude the host allocator.

| Target | numbers | doubles | flags | octets |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 82 | 82 | 98 | 78 |
| AArch64 | 92 | 72 | 112 | 88 |
| RV64 | 132 | 128 | 144 | 128 |

[Indexed reads](coil.md#read-scalar-vectors-directly) use a borrowed
length call, a checked index and a borrowed read call. The Coil guard
pass emits one unsigned comparison and forwards the original index on
success. No runtime layout enters the check. The read stays on the
success edge even when a caller discards the result. The producer
keeps separate debug keys for all three operations. A checked failure
maps both the reporter call and the machine trap to its own key.

[Managed reads](coil.md#read-managed-elements-directly) carry the
borrow role through block parameters, including loop backedges. A
projection in the 1.14 profile requires a caller-backed borrow. The host
must preserve projected handles across calls.

[Local projections](handoff.md#local-projections-130) (1.30, bit 29)
encode the original owner ID in the existing per-value role. A nested
projection copies this ID. Each use checks the owner in constant time
and temporarily marks it borrowed for the whole call. This catches
conflicting transfers in either argument order. The verifier rejects
owner-backed views at block edges, so it requires no additional dataflow
pass. A definition returning a borrow has one possible caller-backed
source, its first parameter. These checks run before optimization and
apply equally to cached and freshly compiled functions.

In the [mixed link test](../scripts/check-direct-handles.sh), the
[12 nested access functions](../adapters/fixtures/elements.coil) make
30 length queries, 15 child borrows and 12 scalar reads. Only the three
managed returns acquire owners. The loop in `probe_row` borrows the row
once before iterating. These are function sizes in bytes from the ELF
symbol table with `--optimize --unwind-tables`, without a reporter or
source lines. They exclude the runtime hooks and unwind metadata.

| Target | `read_row` | `cell` | `deep` | `probe_row` |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 98 | 184 | 330 | 425 |
| AArch64 | 96 | 188 | 336 | 424 |
| RV64 | 148 | 224 | 368 | 448 |

[Temporary vector owners](coil.md#use-a-temporary-vector-owner) use
the existing ownership and branch records. The producer validates each
incoming retain, the merged value saved for cleanup, its zero clear,
the matching release and the cleanup handler's drop and resume sequence.
The retain result travels as an owner on the incoming edge. The original
handle and the retain instruction's unit result never acquire that role.

A length query can release the owner directly. For a scalar read, the
producer emits an unsigned comparison and two edges, each transferring
the same obligation to a different block. The ordinary checked opcode
requires no live owners. Explicit edges let the verifier prove the
release on both paths before optimization. The failure block releases
before reporting. Both releases use the same source location. The
x86-64 Linux test walks from each release through the generated function
to its caller with `_Unwind_Backtrace`.

The [fixture](../adapters/fixtures/direct_owned.coil) performed eight
retains, eight releases, seven child borrows, four reads and fifteen
length queries in a mixed link against Coil. With the same ELF settings
as above, `choose_row` and `measure` occupied 257 and 430 bytes on
x86-64, 236 and 392 on AArch64, and 320 and 492 on RV64.

[Reading a returned row](coil.md#read-a-row-returned-by-a-function)
uses the same final read and cleanup blocks as a branch merge. The
caller acquires a share and releases the callee's result in the current
block. The validator ties the saved owner to the share and the read to
its safepoint alias. A freshly introduced index literal stays after the
release. No new target operation, protocol feature or intermediate jump
is needed.

The [fixture](../adapters/fixtures/direct_returned.coil) ran four calls
with four child borrows, eight retains, eight releases, eight length
queries and three scalar reads against Coil's runtime. On x86-64 Linux
the test also unwinds from hooks inside `fetch_row` through the generated
caller to `main`. ELF sizes in bytes with optimization and unwind tables,
excluding hooks, unwind data, source lines and the optional reporter,
are shown below.

| Target | `fetch_row` | `returned_size` | `returned_at` | `returned_first` |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 98 | 110 | 239 | 214 |
| AArch64 | 96 | 112 | 220 | 200 |
| RV64 | 148 | 156 | 292 | 268 |

[Scalar stores](coil.md#write-scalar-vectors-directly) share this check.
The write hook takes a borrowed handle, the checked index and a raw
element word. The producer maps the store result to the original typed
input. No runtime round trip is needed to recover an assignment value.
The check stays in source order even for an unchecked MIR store because
the interface carries no proof about intervening calls or changes to
the backing storage.

[Managed element replacement](coil.md#replace-managed-vector-elements-directly)
uses ordinary imports, an unsigned comparison and two ownership edges.
The [producer](../adapters/archive/src/cleanup.rs) validates that the
saved row and the stored safepoint alias name the same allocation. For
text it checks the exact string keep operation and the owner it receives.
The success edge consumes the prepared child in the store. The failure
edge follows the validated cleanup order, then reports and traps. The
consuming row entry carries both the outer owner and the prepared child
through the branch. This needs no new target operation or type tag.
The x86-64 Linux fixture walks the stack from the preparation, length,
store and release hooks, including both drops on the consuming failure
path. It checks that unwinding resumes in the caller.

ELF function sizes in bytes with optimization and unwind tables enabled,
without a reporter or source lines, exclude runtime helpers.

| Target | `replace` | `replace$own` | `write_text` |
| --- | ---: | ---: | ---: |
| x86-64 | 140 | 253 | 179 |
| AArch64 | 136 | 232 | 172 |
| RV64 | 200 | 320 | 244 |

The [synthetic runtime](../tests/typed_handle_run.c) uses a fixed arena.
The table counts dynamic operations during one `typed_attempt` call,
excluding setup and teardown. A move to fresh storage on every append
makes use of an old handle detectable. Arena reservations include the
initial input. They do not measure heap allocations.

| Appends | Retains | Releases | Uniqueness checks | Copy-on-write clones | Arena reservations |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 1 | 1 | 0 | 0 | 1 |
| n from 1 to 31 | 1 | 2 | n | 1 | n + 2 |

Both outcomes leave the caller's original vector unchanged with one
owner. Success reads the final sum once. Injected failure skips the
read and releases the same live owner. The next update transfers the
caller's sole owner and requires no clone. Run
`scripts/check-typed.sh --cross` after building the library to exercise
both outcomes with optimization disabled and enabled. The script also
recompiles the same fixture with every handle replaced by a raw I64
and checks byte-for-byte object equality on all seven target profiles,
with flags 0 and 3. This isolates the generated-code cost of verification.
It does not measure compiler time or remove explicit runtime operations.

The fallible extension saves the IDs and roles of conditional inputs during
a call. It checks the success edge with those inputs consumed and the
result owned, then disables the result and restores the conditional
inputs for the failure edge. This avoids copying the block's live set.
The reader lowers the check to a full-width comparison against zero and
an ordinary branch. Both edges are verified before remapping logical
IDs to target-specific argument locations.

The [append test](../tests/typed_fallible_run.c) covers lengths 0 to 32
with all 528 possible single failures and 33 successful builds. A
two-word by-value argument exercises target ABI expansion. Every success
moves the allocation and every build releases exactly one surviving
handle. The callback case checks that a failure restores only conditional
owners. The ELF checks compare source rows to final call instructions
and verify the function ranges in unwind tables.

Generated fallible definitions keep conditional owners distinct from
ordinary ones. Only entry parameters introduce conditional owners.
Edges preserve roles and reject duplicates, so the set of conditional
owners can only shrink along a path. At a failure return the verifier
checks that the surviving count equals the original count and that no
ordinary owner remains. This proves that every original obligation is
still live without tracking an identity set at every join. It assumes
the host follows the declared contract.

The [nested fixture](../tests/typed_cleanup_run.c) checks cleanup order
on explicit failure, successful replacement and successful reuse of a
handle. The ELF checks match four separate source rows to calls to the
same cleanup symbol. They also verify that enabling source lines does
not change machine code or truncate the unwind ranges. On x86-64 Linux,
`scripts/check-typed.sh` uses libgcc to walk from each release back
through the stage, its optional generated caller and the C host. The
same fixture can be linked against guest libgcc. With a matching
target GCC sysroot, run the following after building the library.

```sh
cc -std=c11 -O2 -Itarget -Iinterface tests/typed_host.c -Ltarget -larmature \
    -Wl,-rpath,'$ORIGIN' -o target/typed-host
for arch in aarch64 riscv64; do
    target/typed-host "$arch" 3 cleanup >"target/$arch-cleanup.o"
    "$arch-linux-gnu-gcc" -static -O2 -fomit-frame-pointer -fasynchronous-unwind-tables \
        -DWALK_CLEANUP tests/typed_cleanup_run.c "target/$arch-cleanup.o" -o "target/$arch-walk"
    "qemu-$arch" "target/$arch-walk"
done
```

### Private local storage

With the slots feature and optimization enabled, the typed reader runs
[field promotion](typed.md#promoting-stack-fields-to-ssa) after merging
blocks. The producer can describe an addressable local before deciding
whether its address will escape. The pass keeps the slot if replacing
its pointer with fields could exceed the block argument limit.

The [typed fixtures](../tests/typed_host.c) carry an I32 counter and
an F32 sum through a loop. The optimized loop matches the machine code
for explicit scalar parameters byte for byte. The control case passes two
local addresses to a C helper that reads and updates them. Here are the
ELF function sizes in bytes without unwind tables, before and after
optimization.

| Linux target | Private loop | Explicit scalar loop | C helper caller |
| --- | ---: | ---: | ---: |
| x86-64 | 77 → 27 | 27 → 27 | 114 → 114 |
| AArch64 | 72 → 20 | 20 → 20 | 124 → 124 |
| RV64 with or without V | 68 → 36 | 36 → 36 | 152 → 152 |

The private loop goes from three instructions naming the stack pointer
to zero on each target. This static count includes frame adjustments.
Reproduce with Python Capstone and
`ARMATURE_INSPECT_RECORDS=1 scripts/check-typed.sh --cross`.

### Scalar memory and F32 calls

The [memory fixture](../tests/typed_memory_run.c) updates an array in
place. Each iteration calls an imported F32 addition function. The
sequence 2²⁴, 1, −2²⁴ distinguishes single-precision accumulation from
a widened running sum. `typed_fields` exchanges a compact I32/F32 pair
with two fields in caller-owned storage, preserving raw float bits.

These Linux measurements compare host flags 4 and 5 (memory enabled,
optimization off then on, no unwind prologues). Sizes exclude padding.
The prefix loop has the same size in both modes. Its stack references
include call frame adjustments and register saves. The field exchange
has no explicit stack references in either mode.

| Target | Prefix bytes | Prefix instructions | Explicit SP references in prefix | Field exchange bytes | Field exchange instructions |
| --- | ---: | ---: | ---: | ---: | ---: |
| x86-64 | 78 | 19 | 8 | 106 → 59 | 26 → 15 |
| AArch64 | 80 | 20 | 10 | 104 → 60 | 26 → 15 |
| RV64 | 108 | 27 | 10 | 136 → 76 | 34 → 19 |

The optimized loop loads and stores four bytes per element. All three
targets keep the pointer and count in callee-saved registers. AArch64
and RV64 save the return address around each call. RV64 uses some full-register copies to
preserve NaN boxing. No target inserts a numeric precision conversion.
These are static counts. To reproduce them after building the library,
install Python Capstone 5.0.6 and run
`ARMATURE_INSPECT_RECORDS=1 scripts/check-typed.sh --cross`.

### Stack traffic in the F32 prefix loop

The mixed scalar allocator uses the [callee-saved register ranking](#callee-saved-registers)
for integer values live across calls inside loops. It checks for a
backward edge before analyzing loops. This analysis runs when a call
needs an integer save or a leaf graph has integer spills or potential
register copies between loop blocks. Only reachable loops contribute scores. Targets with custom frame setup must opt in through the
[save callback](targets.md#floating-point-encoders). The choice happens
during allocation in both optimization modes.

The table compares `typed_prefix` from `a7b104f` with the new allocator
using flags 5. The [linked test](../tests/typed_loop.py) overwrites
volatile integer registers at every C call and checks the output array,
return value, restored SP and every preserved integer register. Each
count includes executed stack reads and writes, including x86-64
return addresses. It excludes array accesses.

| Linux target | Code bytes | Zero calls | One call | Eight calls | 64 calls |
| --- | ---: | ---: | ---: | ---: | ---: |
| x86-64 | 70 → 78 | 1 → 5 | 7 → 7 | 49 → 21 | 385 → 133 |
| AArch64 | 64 → 80 | 0 → 4 | 6 → 6 | 48 → 20 | 384 → 132 |
| RV64 | 96 → 108 | 0 → 4 | 6 → 6 | 48 → 20 | 384 → 132 |

Saving both registers once costs four accesses even on a zero-trip
loop. Each call then avoids four accesses. For nonempty inputs the
deepest stack access stays 40 bytes below caller SP on x86-64 and 32
bytes on AArch64 and RV64. To repeat the measurements, install Unicorn
2.1.4 and Capstone 5.0.6 alongside the cross-test tools and run
`ARMATURE_INSPECT_LOOPS=1 scripts/check-typed.sh --cross`.

The same command also exercises [ELF unwind tables](modules.md#linux-stack-walking).
The following comparison uses host flags 7 and the same inputs on
`e7a8e5a` and with save tracking. Code sizes cover `typed_prefix` alone.
The `.eh_frame` sizes cover the full seven-function memory fixture,
including both loops and record padding.

| Linux target | Code bytes | `.eh_frame` bytes | Zero calls | One call | Eight calls | 64 calls |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| x86-64 | 75 → 75 | 304 → 328 | 3 → 7 | 9 → 9 | 51 → 23 | 387 → 135 |
| AArch64 | 68 → 76 | 304 → 336 | 4 → 8 | 8 → 8 | 36 → 8 | 260 → 8 |
| RV64 | 116 → 120 | 360 → 392 | 4 → 8 | 8 → 8 | 36 → 8 | 260 → 8 |

AArch64 and RV64 already save their link register at entry in this
mode. With the pointer and count preserved too, the entire loop runs
without touching the stack. On x86-64 each call still pushes a return
address and each return reads it back. For nonempty inputs the deepest
stack access stays unchanged on all three targets.

### Compact floating-point records

The [typed v1.5 fixture](../tests/typed_compact_run.c) uses three
eight-byte record layouts. The input has one ID per record. The adapter
expands field reads and constructions into integer shifts, masks and
bit transfers. Physical argument slots are planned separately. The
Windows result pass converts compact return values and call results
through RAX, even if a prior call used a hidden result pointer.

The Linux function sizes below compare the same inputs with optimization
disabled and enabled (flags 0 and 1). Neither includes unwind prologues
or alignment padding. Both use the same ABI result forwarding.
The [local reuse pass](typed.md#reusing-common-subexpressions)
now removes redundant bit transfers and field packing before dead-value
elimination.

`typed_swap32` reverses field order across a block edge. The two
pressure tests exchange the first and eighth scalars, then forward
three records to a C function. Each pressure test has one external
call. None of these functions uses a numeric precision conversion or
an additional helper call.

| Target | `typed_swap32` bytes | `typed_gp32` bytes | `typed_fp32` bytes |
| --- | ---: | ---: | ---: |
| x86-64 | 88 → 31 | 882 → 53 | 288 → 42 |
| AArch64 | 88 → 32 | 248 → 52 | 292 → 44 |
| RV64 | 120 → 60 | 316 → 56 | 344 → 40 |

For the x86-64 integer pressure case the instruction count falls from
188 to 12. Explicit RSP references fall from 132 to 10. This static
count includes frame adjustments. The optimized wrapper copies
stack arguments directly into outgoing slots and leaves the result in RAX.

After [building the library](handoff.md#build-a-host), run
`scripts/check-typed.sh --cross` to execute both forms and check their
symbol sizes. Set `ARMATURE_INSPECT_RECORDS=1` with Python Capstone 5.0.6
installed to include instruction counts and explicit stack-pointer
references. The measurements use the [typed host](../tests/typed_host.c)
with group `compact`.

### Two-field argument lowering

The adapter plans each signature before reading bodies. For calls with
pair arguments, the reader checks logical IDs against that signature
before expanding arguments into physical slots. It remaps subsequent
IDs within the block, keeping temporary fields inaccessible to the
producer. Source keys still refer to word indices in the original input.
The graph verifier checks physical calls before optimization.

For a definition, the adapter reconstructs one pair per logical parameter
at entry. A backedge to block zero requires a separate external entry
block so a loop can carry updated fields without repeating incoming
loads or decoding register carriers twice.

The [by-value fixture](../tests/typed_arg_run.c) combines an I64/F64
pair and an F64/I64 pair in `typed_mix`. With optimization enabled, local field
reads reuse the original scalar values. When the first operand lives
in the other register bank, the allocator can reuse a dying second
operand for the result. This leaves only an add, a subtract and a
return on RV64. AArch64 still transfers floating fields between
integer and floating-point registers to meet the calling convention.

The table compares Linux objects from `77e2bde` and `cd6bdb5`.
Both use flags 1 (optimization without unwind tables). The function
sizes exclude alignment padding. The section sizes include padding
between the six functions in the original `args` group.

| Target | `typed_mix` bytes | `args` text section bytes |
| --- | ---: | ---: |
| x86-64 | 25 → 12 | 536 → 435 |
| AArch64 | 44 → 24 | 584 → 516 |
| RV64 | 32 → 12 | 516 → 432 |

Run `scripts/check-typed.sh --cross` after rebuilding the shared library
to check the function size limits and execute the by-value fixture.

### Forwarding arguments from the incoming stack

The seventh function in `args`, `typed_shuffle`, fills both register
banks and calls a callback passed on the stack. The [forwarding path](calls.md#forwarding-incoming-stack-arguments)
lets the scheduler read incoming slots directly. Each comparison uses
the same new fixture with flags 1, first on `ec059e3`, then with this
change. Sizes exclude alignment padding.

| Linux target | Bytes | Instructions | Explicit SP references |
| --- | ---: | ---: | ---: |
| x86-64 | 123 → 96 | 28 → 22 | 17 → 11 |
| AArch64 | 84 → 80 | 21 → 20 | 9 → 9 |
| RV64 | 88 → 76 | 22 → 19 | 9 → 9 |

The same change reduces optimized x86-64 `typed_gp32` from 90 to 53
bytes. On Win64 the entire optimized `args` text section falls from
1,528 to 1,407 bytes including padding. On Apple AArch64 the stacked
F32 has a four-byte slot, so the wrapper keeps ordinary lowering.

### Two-field result cost

The [typed producer](../tests/typed_host.c) emits `typed_item` from an
I64 and an F64 parameter, a single pair construction and a return.
On Linux the optimized body uses no temporary storage for the pair
and calls no helper. The table shows function bytes excluding padding,
relocations and metadata. Enabling unwind tables also adds a frame.

| Target | Flags 1 | Flags 3 | Field movement |
| --- | ---: | ---: | --- |
| x86-64 System V | 4 | 9 | Move RDI to RAX, keep XMM0 |
| AArch64 AAPCS64 | 8 | 20 | Keep X0, move the bits of D0 to X1 |
| RV64 LP64D | 4 | 32 | Keep A0 and FA0 |

To reproduce after building the library, compile `tests/typed_host.c`
as in [check-typed.sh](../scripts/check-typed.sh). Run the host with
`x86_64 1 pairs`, redirect stdout to an object and inspect the
`typed_item` symbol size with `readelf -Ws`. Repeat with flags 3 and
the other target names. These measurements describe this leaf only.
The [linked tests](../tests/typed_pair_run.c) also cover keeping a
result live across a callback, where ABI register reuse requires
preserving the earlier fields.

### Returning a call result unchanged

The scalar register planner recognizes a block whose last instruction
is a call and whose return uses exactly that call ID and record width.
Both register banks treat the call as an effect with no temporary
destination. The emitters still perform argument setup, the call, stack
cleanup and the epilogue. No other value can be live through this call.
A later instruction or an edge to another block disables this shortcut.
Windows x64 lowers compact results directly to the returned integer
word and keeps hidden buffers for 16-byte results.

The table compares the same [typed fixtures](../tests/typed_host.c)
compiled with `c17db93` and with result forwarding. Sizes are Linux
symbol bytes with flags 1. `typed_route` returns a double pair from
either a named call or a callback. `typed_forward_words` returns two
integers. `typed_relay32` returns two floats from a callback.

| Target | `typed_route` | `typed_forward_words` | `typed_relay32` |
| --- | ---: | ---: | ---: |
| x86-64 | 85 → 45 | 24 → 14 | 18 → 18 |
| AArch64 | 96 → 64 | 32 → 24 | 40 → 32 |
| RV64 | 132 → 100 | 36 → 28 | 80 → 36 |

Use the `pairs` group for the first two functions and `compact` for
the third. As a control, `typed_keep` returns the first of two calls.
Its size stays at 98 bytes on x86-64 and 116 on AArch64 and RV64.

### Required input

Before lowering a function, verify the following information against the
selected target and the module's declarations. The adapter owns these
checks and translates accepted operations to typed Armature IR.

| Record | Required semantics |
| --- | --- |
| Module | Interface major and minor, required feature IDs, target and ABI, runtime layout identity for managed operations |
| Value | Unique function-local ID, logical type and representation, definition, typed incoming arguments at joins |
| Aggregate | Ordered fields with types and reference kinds, tag encoding and valid payloads, size, alignment and offsets when materialized |
| Call | Callee or indirect signature, convention, argument and result representations, ownership changes on success and failure, effects and failure continuation |
| Cleanup | Live owners on each failure edge in release order, including transfers already committed, and the action to resume unwinding |
| Location | Function origin and an origin per call, guard and trapping operation, with file, span and inline parent or an explicit unknown origin |

Start at version 1.0. Reject a different major, an unknown required
feature or an incompatible runtime layout before generating code. A newer
minor may add optional facts. Require the producer to mark any semantic
extension as required. Report the expected and received contract, function
and offending value or edge where available. Never infer a new encoding
from a value's size.

A borrow needs a live owner through the last use. A transfer consumes its
source on the declared edge. An operation that may invalidate storage ends
all dependent interior borrows, including pointers into vector buffers.
Reload through the surviving handle after that operation. Missing effect
precision permits mutation, allocation, escape and failure. Missing
ownership or failure semantics is an error. When uniqueness, last-use or
non-escape proofs are absent, keep the copy-on-write check, reference
operations and materialized storage required by the original program.

For example, the [pair builder](coil.md#build-a-pair-vector-in-a-loop)
holds one owner. Reservation borrows the handle. A successful append
transfers the owner to its result and a failed append leaves the input
for cleanup. A loop join renames that owner once. The normal return
transfers it to the caller. Test both outcomes with changing handle
addresses so a stale reference cannot pass by coincidence.

### Representation and measurement

[Issue #31](https://github.com/ardax-corp/armature/issues/31) requires a
distinction between native F32 arithmetic and F64 arithmetic with explicit
rounding points. Carry native F32 through SSA, spills and typed calls.
Preserve every explicit conversion in the latter contract unless proven
redundant. Keep scalar aggregate fields separate until a consumer requires
an address or object identity. Require agreement at both ends before
using a private convention. Preserve public C, foreign and indirect ABIs.

The optional [scalar replacement pass](typed.md#promoting-stack-fields-to-ssa)
handles private fields within blocks and across joins and loops.
Run `scripts/check-precision.sh --cross`
on x86-64 Linux with Clang, LLD and QEMU user emulators for AArch64 and
RV64. Omit `--cross` for native execution only. The script prints ELF
function sizes and also emits objects for native macOS and Windows CI.
The [fixture](../testing/precision.coil) keeps 24 I32/F32 pairs live
across a destructive C callback, forwards them in two orders through
a branch, and compares materialized and promoted code. The
[C reference](../tests/precision.c) distinguishes single-precision
products and sums from double-precision accumulation rounded at return.
A second comparison carries a mutable I32/F32 pair around a loop for
zero through 127 iterations, checking each result against explicit
single-precision rounding. These synthetic inputs exercise the typed IR
independently of format 35.
Function size alone cannot establish compile time or peak stack use.

The [field call experiment](blocks.md#passing-private-fields-to-a-fixed-callee)
in the same fixture compares one pair and eight pairs. The eight-pair
caller starts with two scalar floats and an input address. The pointer
version copies 64 bytes into a stack slot. The specialized version
passes the two floats followed by 16 scalar fields. These local ELF
measurements used `scripts/check-precision.sh --cross` with the Coil edge
toolkit and only the field call and slot promotion passes.

| Linux target | Caller bytes, pointer / fields | Callee bytes, pointer / fields | Caller stack bytes, pointer / fields | Argument register moves, pointer / fields | Caller spill stores, pointer / fields |
| --- | ---: | ---: | ---: | ---: | ---: |
| x86-64 | 184 / 160 | 236 / 171 | 64 / 48 | 1 / 4 | 0 / 2 |
| AArch64 | 164 / 132 | 180 / 124 | 64 / 16 | 1 / 8 | 0 / 0 |
| RV64 | 184 / 152 | 196 / 144 | 64 / 16 | 1 / 8 | 0 / 0 |

Use `llvm-objdump -d target/x86_64-precision.o` or substitute the target.
Compare `stack_call8` with `ssa_call8`, and `read_pairs8` with `read_fields8`.
Caller stack bytes include locals and outgoing arguments at the call,
excluding the saved frame record. Register moves include cycle breaking
and transfers between register banks, excluding address formation.
Spill stores exclude outgoing arguments and explicit record stores.
The x86-64 caller needs two extra spill slots. Retaining both callee
versions costs more code for a single call site on every target here.
These static observations do not predict execution time.

For [issue #32](https://github.com/ardax-corp/armature/issues/32), compare
identical inputs with each analysis on and off. Verify outputs and cleanup
first. Record target, revisions, flags, warmups, samples and variability.
Report compiler time and peak RSS separately from program time and peak
memory. Distinguish static code and stack bytes from dynamic allocation
counts, allocated bytes, retains, releases and copies. Mark missing data
as unavailable. The [runtime fixture](coil.md) counts selected dynamic
calls through link-time wrappers. It cannot establish total allocated
bytes or the cost of an analysis. Keep timing studies opt-in and treat
the proposed 5% development and 15% release budgets as hypotheses.

## Runtime traps

[Issue #28](https://github.com/ardax-corp/armature/issues/28) tracks checks
whose failure must remain observable even when the result is unused.
Keep checked operations distinct from wrapping arithmetic and masked
shifts. A transform may remove a guard when it proves the condition safe.
It must preserve failure order relative to calls and stores and avoid
introducing a failure on an untaken path. Leave runtime symbol names
and source-language diagnostics to the frontend.

The [Coil adapter](coil.md#integer-traps) builds guards after validating
the original graph. Each guard splits its block and passes live values
to the continuation. A single failure block receives the reason and MIR
value ID. The original block indices stay valid, including back edges.
Armature defines a result for every operand pair of the integer operations
used here. If an operation can fault on its own, branch before executing it.

Signed multiplication uses [both halves of the product](typed.md#high-half-multiplication).
The high half must match the sign extension of the low half. This avoids
division on the success path and covers MIN times −1 without a special case.
On x86-64, adjacent `Mul` and `MulHighS` or `MulHighU` on the same
operands can use one full multiply in either order. The emitter reloads
spilled inputs before saving registers and writes spilled results directly
from RAX and RDX, adjusting slot offsets for those saves. This also handles
an input slot reused for a result. Run `scripts/check-product-pairs.sh` on
Linux x86-64 to check the instruction counts and execute the generated code.
Across the 17 functions in `testing/product_pairs.coil`, this reduced
the multiply count from 34 at `de048a6` to 17 and the ELF text size
from 4,364 to 4,125 bytes.

The emitter reads the right operand directly from RDX when available,
or exchanges the input roles if the right operand is already in RAX.
It copies both halves out before restoring live registers. Reversed
destinations use a register exchange. When the low result stays in RAX,
a free R11 can preserve RDX without stack traffic. A standalone high
product follows the same input rules. Division still needs its own
sequence because preparing the dividend overwrites RDX.

When all guards share one reason the adapter materializes that constant in
the failure block. Only the site travels along each failure edge.

On the `checked` loop in the [graph benchmarks](../README.md), these changes
and the x86-64 product pairing reduced code size from 443 to 259 bytes on
x86-64, 320 to 264 on AArch64 and 308 to 248 on RV64. The loop has no
stack accesses on any target. The benchmark now counts x86-64 PUSH and
POP as well as explicit stack operands. Earlier measurements counted only
explicit stack operands.

### Local integer ranges

The adapter asks `armature::local_range::signed_bounds(block, id, width)`
for inclusive signed endpoints of verified I32 and I64 values. Each query
inspects the producer, its literal operands and at most one widening
conversion. It needs no table of per-value facts. Unknown values, including
block parameters, span the entire signed width. Evidence comes from literal
masks, right shifts, bit counts, comparisons, narrow loads and conversions.
The query leaves arithmetic placeholders opaque until lowering assigns
their final meaning.

A checked operation that reads another arithmetic result, selection or
conversion needs more than its producer. For such blocks
`typed::guard_ranges` makes one forward pass and keeps an interval per
value. A result whose overflow check must pass is clipped to its width.
An unchecked result counts only when it cannot wrap. An index that passed
its bounds check lies below the largest length. Values that enter the
block are unknown, so nothing is carried around a loop.

For `((x & 255) * 77 + (y & 255) * 150 + (z & 255) * 29) >> 8` with a
check on every operation, both additions now need no check either. Raw
code went from 96 to 64 bytes on x86-64 and AArch64 and from 112 to 64 on
RV64. Compiling it took about half as long, because fewer blocks follow.

Before creating a failure edge, the adapter tests the worst possible
operands. For a product it checks the corners of the input rectangle
with division, so the compiler never needs to evaluate an overflowing
product. Signed division excludes both zero divisors and the combination
of MIN and −1. Bounds checks require a nonnegative index whose maximum
is below the minimum length. On success the original index is forwarded.
The proof does not move instructions across effects or change the site
of a remaining failure. General I128 intervals stay outside this analysis.

For [typed powers](handoff.md#integer-powers-112), prove the exponent sign
and the product bounds independently. The proof uses the base endpoint
with greatest absolute value, preferring the positive endpoint on a tie.
It tests the largest exponent with checked multiplication by squaring.
For magnitudes of at least two, all smaller powers have strictly smaller
magnitudes, including the intermediate products in the loop. This permits
`(-2) ** 63` without accepting `2 ** 63`. The proof handles bases in
[−1, 1] directly and rejects exponents at least as large as the bit width
for other ranges. It takes at most six iterations on I64.

Run `scripts/check-range-guards.sh --cross` after building the shared
library. The [test producer](../tests/range_guards.cpp) pairs safe cases
with nearby failures, checks reporter relocations and executes the objects.
Across 38 functions, 20 of 40 checks disappeared. These are ELF `.text`
bytes from the same producer against the shared library at `cb83be0`
and with local proofs. Flags 0 and 1 gave identical sizes in each build.

| Linux target | Before | With proofs |
| --- | ---: | ---: |
| x86-64 | 4696 | 2915 |
| AArch64 | 4352 | 2680 |
| RV64 | 4960 | 2896 |

The fixture concentrates on checked expressions. These sizes do not
predict whole-program savings or compilation time.

The [power fixture](../tests/power_guards.cpp) has 26 checked operations
across 24 functions. The proof removed 14 reporter calls and retained
all 12 potentially failing sites. Run `scripts/check-power-guards.sh --cross`
to check the calls and measure ELF `.text` bytes. The columns below give
flags 0 and 1 respectively, using the same input on each revision.

| Linux target | At `922e2e9` | With power proofs |
| --- | ---: | ---: |
| x86-64 | 13019 / 12139 | 6443 / 6443 |
| AArch64 | 8108 / 7452 | 4028 / 4060 |
| RV64 | 9096 / 8376 | 4488 / 4488 |

## Value numbering and control flow

The [function-wide API](blocks.md#function-wide-value-ids) implements
[#5](https://github.com/ardax-corp/armature/issues/5) alongside the
block-local builder. IDs follow definition order in the original layout.
Parameters remain explicit for merges and loops. A use in another block
requires dominance. Edge operands are read at the source terminator.

The analysis computes reverse postorder with an iterative DFS. Packed
predecessor lists omit unreachable blocks. The immediate dominator
algorithm follows Cooper, Harvey and Kennedy, *A Simple, Fast Dominance
Algorithm*. It intersects known predecessor chains until stable, including
on multiple-entry loops. A bottom-up pass computes dominator subtree
sizes and a forward pass assigns intervals for constant-time dominance
queries. No traversal uses the host call stack for recursion.

The MIR reader maps sparse definitions to dense IDs once. The shared
verifier handles dominance, operand types, call arguments and exits.
Only cross-block reads need reader lists. To adapt a procedure to an
existing target, walk backwards from those reads until the definition,
visiting each live block at most once per value. This replaces the
adapter's whole-function propagation loop. The current native backends
still take explicit arguments for live inputs. Function-wide allocation
is tracked in [#7](https://github.com/ardax-corp/armature/issues/7).

### Loop-aware layout

The [optional scheduler](blocks.md#loop-aware-layout) implements
[#6](https://github.com/ardax-corp/armature/issues/6). It visits headers
from the end of reverse postorder, combining all back edges to each
header. Contracting each inner loop into its header lets the outer walk
skip the inner body. Siblings retain their reverse postorder. Acyclic
graphs can go straight to emission without allocating loop tables.

If a retreating edge's destination does not dominate its source, a
second traversal over predecessors identifies strongly connected
components. Each affected component stays together as one flat region.
Its first block is a layout anchor and may not dominate the other blocks.
Liveness follows actual predecessor edges even within these regions.

The checked loop uses signed multiplication and addition. Recognizing
the overflow tests before allocation keeps their intermediate values
out of registers. Only the two inputs and the wrapped result need homes
for the operation. The branch consumes the overflow indication directly.
Constants can follow the check to carry trap metadata. The portable
sequence remains available when the result or an input spills, when a
helper value escapes or when a debugger needs to watch the predicate.

| Target | Before fusion (bytes) | Fused (bytes) | Fused and scheduled (bytes) |
| --- | ---: | ---: | ---: |
| x86-64 | 229 | 183 | 151 |
| AArch64 | 200 | 164 | 120 |
| RV64 | 216 | 196 | 152 |

These measurements isolate overflow fusion before register alignment.
With loop registers aligned, the same unscheduled check uses 119 bytes on
x86-64, 120 on AArch64 and 132 on RV64. All three still use zero stack
accesses. The [size limits](../benchmarks/code-size.txt) track both layouts separately.

On x86-64, a jump to an already emitted block can use a two-byte
instruction when the displacement from its end fits in a signed byte.
In the `nested` benchmark the inner conditional saves four bytes and
the outer jump saves three, reducing both layouts from 48 to 41 bytes.
Short forward graph jumps reduce that further to 37 bytes. The same
change takes `mixed` from 104 to 90 bytes, `checked` from 119 to 100,
and 64 diamonds from 2,180 to 1,540 in both layouts. The
[branch retry protocol](targets.md#instruction-callbacks) keeps offsets in the final layout
without shifting existing relocations. The extra emission work applies
when a displacement misses its range. A cascade can require three
layouts and leave some eligible forward jumps long.

### Function-wide analysis cost

The graph benchmark compares the same graph with and without a round trip
through function-wide IDs. It checks byte equality for all benchmark cases on
all three targets. Values below are medians in ns/function on a shared
Linux x86-64 host with Coil 6e55327, release, call folding off, three
samples and 6,000 nodes per sample. Numbering is outside the timed loops.

| x86-64 case | Local verification | SSA analysis | Direct compilation | Conversion and compilation |
| --- | ---: | ---: | ---: | ---: |
| 64 diamonds | 111053 | 201794 | 835106 | 1673993 |
| Nested loops | 2574 | 7556 | 18279 | 42296 |
| Checked series | 7378 | 16623 | 40540 | 82563 |

The compatibility path pays for a second graph and local verification,
roughly doubling total time on these samples. Use the local API for
graphs that already have local IDs. Keep this conversion out of direct
compilation. The imported checked loop now passes its live inputs in ID
order. It shrank from 259 to 247 bytes on x86-64, 264 to 248 on AArch64
and 248 to 232 on RV64 with no stack accesses. The other size limits
are unchanged.

## Measurement and correctness before allocator changes

1. [#1](https://github.com/ardax-corp/armature/issues/1) has a
   [repeatable graph benchmark](../README.md#compare-graph-compilation).
   Collect the same workload before and after each change. Use
   `--allocations` on Linux to estimate host allocation calls per direct
   compile separately from the timed phases. Coil’s live heap bytes and
   the number of logical objects allocated are distinct measurements.
2. [#2](https://github.com/ardax-corp/armature/issues/2) has a
   [seeded differential suite](differential.md). Keep a reduced failure and
   its seed together. Rerun the same batch when changing either emitter.
3. [#3](https://github.com/ardax-corp/armature/issues/3) has a
   [test-only allocation checker](differential.md#symbolic-allocation-checks).
   Extend its register, spill and clobber model alongside any change to
   the allocator or the call convention.
4. [#4](https://github.com/ardax-corp/armature/issues/4) has
   [independent disassembly checks](differential.md#instruction-encodings)
   in CI. Extend the operand matrix whenever a new instruction form or
   allocatable register is added.

### Initial code generation baseline

These are static counts from the first graph benchmark, built with Coil
`0.1.0-6e5532785205b7c66b36b10ad0bfba01`. A stack access is an instruction
with an explicit stack memory operand. These numbers measure generated
code, not the number of times a loop executes.

| Case | x86-64 bytes | x86-64 stack accesses | AArch64 bytes | AArch64 stack accesses |
| --- | ---: | ---: | ---: | ---: |
| 64 diamonds | 3204 | 0 | 3076 | 0 |
| Nested loops | 96 | 0 | 84 | 0 |
| 32 carried values | 2852 | 326 | 1536 | 253 |
| 20 calls | 1560 | 224 | 2048 | 390 |
| Imported series | 115 | 0 | 124 | 0 |

Use the carried case to evaluate block transfers and the calls case to
evaluate argument moves and preservation. Check the three zero-access
cases for accidental spills. Rerun timings and peak RSS locally because
both depend on the host.

### Immediate operands

Rerunning the same benchmark after immediate selection produced these
raw code sizes. The columns compare each target with the initial baseline.
The 20-call case also increased from 224 to 230 stack accesses on x86-64
and 390 to 414 on AArch64. Removing temporary constants changed which
values stayed in volatile registers across calls. Track that tradeoff
when changing call lowering.

| Case | x86-64 before | x86-64 after | AArch64 before | AArch64 after |
| --- | ---: | ---: | ---: | ---: |
| 64 diamonds | 3204 | 3204 | 3076 | 3076 |
| Nested loops | 96 | 85 | 84 | 68 |
| 32 carried values | 2852 | 2689 | 1536 | 1356 |
| 20 calls | 1560 | 1501 | 2048 | 2064 |
| Imported series | 115 | 115 | 124 | 124 |

## Frames, calls and object formats

### Internal edge transfers

For [#7](https://github.com/ardax-corp/armature/issues/7), allocate all
blocks before emission. This retains one location per local value and
one save mask per call through emission. In exchange, the emitter can
reserve exactly the largest aligned spill frame once, reuse the plan if
a branch needs a longer encoding and target successor homes directly.

The initial allocation prefers registers from an incoming edge of the immediately
preceding block. A dedicated result register stays available for local
definitions where possible. Without this preference, extending a value
in RAX across a checked multiply introduced four stack accesses. Blocks
without a preceding edge use the ABI order as a default. Other predecessors
adapt to the chosen locations. There is no global assignment search.

When the incoming locations already match the target’s argument register
order and every register is available, reuse that list. Check the physical
locations because the value IDs can be permuted. Otherwise build hints
with space for at most one entry per physical integer register. A jump
uses its edge arguments directly as liveness roots. A conditional reserves
room for both outgoing lists and up to two comparison operands, or the
two inputs and wrapped result of a fused overflow test.

### Register assignments across blocks

The allocator assigns registers one block at a time. `align_homes` then
renames the integer registers of each block, so that a value which several
blocks pass on unchanged stays in one register. It started with loops in
leaf functions ([#35](https://github.com/ardax-corp/armature/issues/35))
and now covers every graph
([#108](https://github.com/ardax-corp/armature/issues/108)).

It visits the blocks in reverse postorder, which the passes already
number them in, and gives each block the registers of the last block in
front of it. Behind an inner loop that is a block of the loop, whose edge
runs most often.

An incoming register can supply at most one parameter. The renaming keeps
unclaimed registers where possible and assigns the remaining
values distinct free registers. It applies the same rename to all uses
of each physical register in that block. Reusing the original live ranges
avoids another allocation pass. Only registers already available to the
function can be selected, including registers that it saves for values
that live across calls or that had been spilled. Neither the external
entry nor the floating-point bank changes. Parallel copies still handle
conflicting join inputs and changing recurrences.

One kind of parameter does not follow the block in front. In a search for
the largest element, a branch picks the new element or the largest so far,
and the block behind it passes the choice back to the header. This block
takes the register of the header, if one of the two values is in it already.
Otherwise the result would move in every round instead of only when a larger
element turns up. That halves the instructions of `argmax_f32` in the
[kernels](kernels.md) and saves 14% in `utf8_sequences`.

Calls limit the choice:

- A block with a call keeps its volatile registers, because the arguments,
  the result and the saves around the call depend on them. It only exchanges
  preserved registers with each other.
- Blocks that run before the preserved registers are saved don't use those.
- In a loop with a call, the values that live across the call are in
  preserved registers in its block. The blocks between the header and the
  call take the registers of the block behind them instead. Otherwise these
  values would move to the preserved registers and back in every round.

Instructions executed per call before and after, with the standard passes
(`scripts/bench-costs.sh`):

| Workload | x86-64 | AArch64 | RV64 |
| --- | ---: | ---: | ---: |
| `sort`, two nested loops | 4,298 → 3,359 | 4,505 → 3,566 | 4,567 → 3,599 |
| `probe`, a hash table | 1,572 → 1,165 | 1,758 → 1,345 | 1,843 → 1,459 |
| `tagged`, a loop with a call | 615 → 565 | 461 → 459 | 503 → 429 |
| `calls`, calls in a loop | 530 → 520 | 495 → 485 | 635 → 625 |

No other workload of the scorecard executes more instructions than before.

The `mixed` benchmark forwards five invariant arguments through a loop
with a branch and a join. None of these arguments changes register on
any of the six internal edges, including the back edge. The static
counts below cover the entire function and include copies needed for
two-address arithmetic.

| Target | Bytes before → after | Register moves before → after |
| --- | ---: | ---: |
| x86-64 | 259 → 104 | 55 → 6 |
| AArch64 | 208 → 72 | 36 → 2 |
| RV64 | 200 → 68 | 36 → 4 |

On a Linux x86-64 host with Coil a798e38, these changes reduced host
allocator calls per compilation of 64 diamonds from 5,870 to 5,678 on
all three targets compared with `0c9336d`. The checked loop used eight
fewer calls per target. Across the 19 cases on each of three targets,
18 counts fell and 39 stayed equal. Directly emitted bytes matched in
all 57 comparisons. A trial sharing mutable liveness and hint buffers
across a whole graph increased counts for small graphs, so keep that
scratch local to the block for now.

Single-word edges emit directly. For mixed records, expand both halves
into source and destination locations and schedule those words together
with the scalar arguments. Scheduling each field or register file separately
could overwrite a source needed by another move. The scheduler modifies
only the source list, so every predecessor can reuse the destination plan.

Integer register destinations use a bit mask. For edges that write stack
slots or floating-point registers, one or two pending moves need no reader
or writer tables. Emit the reader before overwriting its source, or save
one word in the pointer scratch for a swap. Larger transfers count pending
readers by location and drain moves with unread destinations. Each remaining
cycle saves one old source in the pointer scratch. A separate temporary
handles slot copies without destroying the saved word. The tables are
bounded by the largest written location and exist only during that edge.

Floating-point call arguments and homogeneous results use their own
register mask. Skip positional holes and unchanged registers before
allocating a move list. A single remaining move emits directly, including
a spill reload at the argument precision to restore RV64 NaN boxing.

Compared with `1e13081` on a Linux x86-64 host with Coil 6e55327,
the [allocation probe](../README.md#compare-graph-compilation) measured
the following host allocator calls per direct compile. Counts agreed at
10 and 50 extra rounds. All three targets produced identical bytes before
and after for all nine sampled graphs.

| Case | x86-64 | AArch64 | RV64 |
| --- | ---: | ---: | ---: |
| Checked series | 275 → 271 | 261 → 258 | 275 → 271 |
| Callback loop | 99 → 98 | 93 → 93 | 99 → 98 |
| 20 indirect calls | 96 → 96 | 95 → 95 | 95 → 95 |

The remaining six cases (`add5`, `arguments`, `apply`, `carried`,
`diamonds` and `nested`) had unchanged counts. Reducing the number
of temporary elements can leave allocator call counts unchanged.

The 32-value loop exchanges adjacent pairs each iteration. Static results
for the same fixture before and after direct transfers are below.

| Target | Bytes before | Bytes after | Stack accesses before | Stack accesses after |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 2556 | 953 | 319 | 106 |
| AArch64 | 1336 | 652 | 246 | 70 |
| RV64 | 1484 | 700 | 276 | 88 |

### Calls and objects

- [#18](https://github.com/ardax-corp/armature/issues/18) establishes the
  [live-word contract](calls.md#finding-live-values-during-a-call).
  Coil owns object lifetimes. Its MIR distinguishes root handles and
  pointer words, and its native runtime captures preserved registers
  (see [frame_words.rs](https://github.com/ardax-corp/coil-lang/blob/211da185/compiler/src/mir/frame_words.rs)
  and [coil-native](https://github.com/ardax-corp/coil-lang/blob/211da185/coil-native/src/lib.rs)).
  Recheck these assumptions at adapter integration.
- [#14](https://github.com/ardax-corp/armature/issues/14) shares a
  [parallel move scheduler](calls.md#argument-placement) between calls and
  edges. The 20-call case dropped from 1501 bytes and 230 stack accesses
  to 1235 and 136 on x86-64. AArch64 dropped from 2064 bytes and 414
  accesses to 1920 and 293.
  RBP/R12/R13 memory addressing is covered.
  [Callee-saved registers](#callee-saved-registers) further reduce these
  counts.
- [#16](https://github.com/ardax-corp/armature/issues/16) has
  [multi-function objects](modules.md) and cross-linked C callers.
  Both target interfaces return code with function-relative fixups.
  The ELF writer translates them to section offsets and relocation numbers.
  Byte-only generation rejects unresolved fixups. All three native targets
  run mutually recursive generated functions with an external C callee.

### Callee-saved registers

For [#15](https://github.com/ardax-corp/armature/issues/15), reuse the
volatile register masks already computed at calls. In integer-only
functions each live bit scores
one point, or two inside a loop. For graphs with calls, ranking needs
loop analysis only when a value crosses a call. A single
block can identify a self-loop directly. A score of two justifies trying
a preserved register. This is a static estimate. Mutually exclusive calls
can overestimate the benefit and a loop may run only once.

Rank by score, breaking ties by register number. Rename each selected
register throughout the function and remove it from call masks. A
one-to-one mapping keeps existing edge identities and operand aliasing.
This can also rename unrelated short-lived values that reuse the same
register. The emitter saves a prefix of the target's preserved list after
the spill slots, then copies incoming arguments. Returns and traps move
their payloads out before restoring that prefix.

The 20-call graph compared with `6670056` has the following static counts.

| Target | Bytes before → after | Stack accesses before → after |
| --- | ---: | ---: |
| x86-64 | 1174 → 838 | 136 → 58 |
| AArch64 | 1920 → 1168 | 293 → 101 |
| RV64 | 1600 → 1104 | 221 → 93 |

The one-argument `call_loop` benchmark grows from 77 to 94 bytes on
x86-64, 80 to 100 on AArch64 and 88 to 112 on RV64. It moves the saves
outside the loop. A separate [ten-argument callback test](differential.md)
counts executed stack reads and writes, including the x86 return address.
Over eight iterations the total falls from 113 to 57 on x86-64 and
96 to 40 on AArch64 and RV64. One iteration stays at 15, 12 and 12
respectively.

After the global rename, a block without calls can often use the
vacated volatile registers for integer spills. This works in acyclic
code and reducible loops. For example, a sequence of hash table probes
can keep temporary keys in registers even when the slow path calls a
helper. The entry block, blocks containing calls and irreducible loops
keep their existing assignments. Reserved registers stay unavailable.

All values sharing a spill slot move together. Adjacent blocks in the
same loop or both outside loops can also match register assignments to
remove copies on the connecting edge. This reuses the register ranking
table and leaves the save list and floating-point slots unchanged.
If a block would increase the largest spill area seen so far, the
allocator also moves its remaining integer slots down by the number
of slots promoted. The last integer slot can disappear, but compaction
stops at the end of the floating-point bank. The function needs only
the largest aligned spill area across its blocks. Local addresses,
result buffers and unwind records use the final layout. See [issue 46](https://github.com/ardax-corp/armature/issues/46)
for the motivating workload.

The [acyclic fixture](../testing/acyclic_homes.coil) takes a direct
path or calls a helper twice before reaching a common block. That
block processes two batches of 32 values. Compared with `52ecead`,
the same graph produced the following static counts. Stack operands
count explicit references through the stack pointer in the disassembly.

| Linux target | Code bytes before → after | Stack operands before → after |
| --- | ---: | ---: |
| x86-64 | 2537 → 2361 | 226 → 206 |
| AArch64 | 1732 → 1652 | 158 → 138 |
| RV64 | 1868 → 1788 | 190 → 170 |

Run `scripts/check-acyclic-homes.sh --cross` to verify register reuse
and compare both paths against C with a callback that overwrites
volatile integer registers.

Mixed integer and floating-point graphs use the same register ranking
with a path check. Each reachable block passes its successors the union
of the integer save masks seen so far. A register becomes eligible when
a later call saves it again on a reachable path, or a loop call saves it
once. This excludes pairs of calls on mutually exclusive arms. A graph
with only forward edges skips loop analysis and needs no path table if
no register occurs twice. Otherwise the path table costs one word per
block. Floating-point saves and floating-point spill offsets are unchanged.

The same fixture's `checksum_mixed` keeps a double live across both calls
and folds its raw bits into the result. The callback clears the incoming
floating-point register as well as the volatile integer registers. Static
counts against `2abf4ee` use the same fixture on both revisions.

| Linux target | Code bytes before → after | Stack operands before → after |
| --- | ---: | ---: |
| x86-64 | 2600 → 2415 | 236 → 210 |
| AArch64 | 1768 → 1676 | 168 → 142 |
| RV64 | 1932 → 1844 | 200 → 174 |

The following fixed frame sizes include the preserved registers and
exclude outgoing call areas. Both `checksum` and `checksum_mixed` have
the same frame sizes. Compaction keeps the stack operand counts above.

| Linux target | Before compaction (`d4f95ea`) | After compaction |
| --- | ---: | ---: |
| x86-64 | 256 bytes | 240 bytes |
| AArch64 | 192 bytes | 160 bytes |
| RV64 | 224 bytes | 192 bytes |

Compared with `2abf4ee`, the mixed graph now needs 16 extra bytes on
the path without calls on x86-64 and no extra space on the other two
targets. The outgoing area at either call shrinks by 32 bytes on all
three. These static counts do not measure execution time.

The [C harness](../tests/acyclic_homes.c) also checks `checksum_local`.
It keeps a 16-byte aligned local live across both calls, fills the
integer and floating-point banks, then checks the address alignment
and both stored words after consuming the spills.

In a leaf graph with a spill and a backward edge, Armature checks whether
a reachable loop uses spill slots. A slot can hold several values over
time. Moving the whole slot to a register preserves their disjoint
lifetimes. Each loop is assumed to repeat, so one store and one reload
per iteration justify a single save on entry and restore on exit.
No profile information is required. A loop that runs once or never
enters its body can pay for a save it did not need.

Integer graphs use the same slot-to-register mapping across all blocks,
including loop entry and exit. Mixed graphs apply it within loop blocks,
after the FP spill region. Any remaining integer spills move down to
reuse the freed space. Locals, spill offsets, save records and frame size
are finalized before emission. A graph without spills pays no extra saves.

For [#36](https://github.com/ardax-corp/armature/issues/36) the nine-value
loop on System V x86-64 has no stack traffic inside the loop. The
`carried` benchmark deliberately exceeds even the expanded register set.
These static counts include both save and restore instructions.

| Target | Bytes before → after | Stack accesses before → after |
| --- | ---: | ---: |
| x86-64 | 953 → 894 | 106 → 96 |
| AArch64 | 652 → 632 | 70 → 50 |
| RV64 | 700 → 680 | 88 → 66 |

## Code quality experiments

- [Split live ranges](#split-live-ranges) choose what leaves a register
  by its next use, in every function that keeps values on the stack.
  [Constant rematerialization](#constant-rematerialization)
  can avoid a slot altogether.
- [Short constants](https://github.com/ardax-corp/armature/issues/10)
  use flag-preserving moves. Loading I64 `-1` takes seven bytes on x86-64
  and one instruction on AArch64. The disassembly suite executes constant
  cases on both targets. [Immediate operands](https://github.com/ardax-corp/armature/issues/11)
  use a target-specific input policy during physical liveness. The
  [typed API](typed.md#immediate-operands) keeps logical uses intact.
- [Comparison fusion](https://github.com/ardax-corp/armature/issues/12)
  requires a single use, live inputs and intact flags. Test
  [fallthrough selection](https://github.com/ardax-corp/armature/issues/13)
  with edge moves, frame changes and out-of-range AArch64 branches.
- [Memory displacements](https://github.com/ardax-corp/armature/issues/17)
  are [signed byte offsets](memory.md#constant-byte-offsets) in the IR.
  Forwarding compares base, offset and width. A full store replaces the
  remembered access and any partial store invalidates it. AArch64 forms
  large addresses before reloading a spilled store value. RV64 forms
  them after both reloads, since stack accesses can themselves use t6.

### Constant rematerialization

For [#9](https://github.com/ardax-corp/armature/issues/9), the spill retry
marks constants whose only physical consumer is an arithmetic operation
or conversion. A prior use can disqualify a candidate, even if it folds
to an immediate. Only a constant that would otherwise occupy a slot gets
the [deferred location](targets.md#instruction-callbacks). This keeps
the register-only path free of the extra analysis. The temporary table
has one Boolean per instruction and is discarded after placement.

The graph benchmark defines all the I64 constants before reducing them
with XOR starting from a runtime input. Values start at `0x123456789`
to exceed the immediate ranges. Each cell gives bytes and static stack
accesses before → after, with the same fixtures on `571ccf8` and the
updated allocator. All three targets emit stack-free reductions.

| Constants | x86-64 | AArch64 | RV64 |
| ---: | ---: | ---: | ---: |
| 8 | 134 / 4 → 108 / 0 | 132 / 0 → 132 / 0 | 164 / 0 → 164 / 0 |
| 12 | 226 / 12 → 160 / 0 | 196 / 0 → 196 / 0 | 244 / 0 → 244 / 0 |
| 20 | 410 / 28 → 264 / 0 | 372 / 10 → 324 / 0 | 484 / 18 → 404 / 0 |
| 24 | 520 / 36 → 316 / 0 | 468 / 18 → 388 / 0 | 596 / 26 → 484 / 0 |

Repeated materialization of a wide constant could cost several instructions
per read. Shared constants keep their existing homes pending a target cost
model. Memory operands, calls and terminators also retain ordinary locations.

### Matching spill slots across blocks

If a jump rotates eight values that both blocks keep on the stack, an
ordinary parallel copy can take eight loads and eight stores. Instead,
a destination can keep the incoming values in place by changing which
slot each parameter uses. The [rotation test](../tests/spill_edges.coil)
checks the actual transfer schedule on x86-64, AArch64 and RV64.

After register promotion, the [allocator](../src/armature/spill_homes.coil)
visits blocks in layout order. It takes hints from the last earlier
predecessor of each block. A destination with a self-edge or a later
predecessor keeps its original assignments. Matching the entry to a
loop can otherwise move copies into the loop. For example, an early
version added three slot copies before the store and three more on
the backedge of the four-input word loop on x86-64.

An existing match wins over a repeated request
for the same incoming slot. Each remaining request can claim one available
slot. The allocator keeps unclaimed slots in place where possible, then
fills the remaining holes. Every reuse of the same slot in that block
receives the same new location. The normal parallel copy handles any
remaining differences, including on other incoming edges.

Only general-purpose spill slots already used in the destination are
eligible. This preserves the frame extent, floating-point spills, local
storage and saved registers. Entry arguments stay in their original
locations. Debug watches and pair encodings use the final assignments.

Graphs without a spill frame skip this step. The predecessor table has
one entry per block. Only a mismatched stack transfer needs permutation
scratch, which is reused across blocks and bounded for sparse layouts.
The [slot tests](../tests/spill_homes.coil) cover all 256 ways to pass
four spilled values to four parameters, including duplicate arguments.

The [four-input loop](coil.md#write-from-one-pair-and-sum-another)
shows the effect on a mixed integer and floating-point graph. Build
the example with `--optimize --unwind-tables` and compare against
`e82abd4` using the same Coil toolkit. Count `.text` bytes with
`size -A` and explicit stack operands in `llvm-objdump -d` using
`(%rsp)`, `[sp` and `(sp)` respectively. These are static counts.

| Linux target | Code bytes before → after | Stack operands before → after |
| --- | ---: | ---: |
| x86-64 | 7,970 → 7,045 | 918 → 758 |
| AArch64 | 5,124 → 5,124 | 456 → 456 |
| RV64 | 5,124 → 5,100 | 464 → 458 |

For a runtime comparison, link the [same benchmark](../benchmarks/four_inputs.c)
with each x86-64 object. On one shared Linux host, four runs per build
alternated execution order on one CPU. The median of the reported
medians at 65,536 elements fell from 1,158 to 354 microseconds for
packed views. Word views took 292 and 287 microseconds respectively.
The 16-element word case increased from 147 to 173 nanoseconds.
These numbers describe this fixture and host. Run both builds locally
for decisions about short loops.

### Removing zero offsets from vector store loops

The [Coil adapter](coil.md#write-elements-during-a-vector-loop)
can use the same logical start and exclusive limit for every view when
all offsets name the same entry constant zero. The nonempty range check
already proves `start < limit`. Checking `start >= 0` and
`limit <= length` for each logical vector then suffices. Each borrowed
view still needs its own length check. A shared nonzero offset can make
a negative start valid, or overflow even for a positive start. The
[shifted copy test](../tests/store_ranges.c) exercises both cases.

The same four-input build and disassembly procedure as above gave
these results against `c2f67ac`.

| Linux target | Code bytes before → after | Stack operands before → after |
| --- | ---: | ---: |
| x86-64 | 7,045 → 5,785 | 758 → 636 |
| AArch64 | 5,124 → 4,584 | 456 → 354 |
| RV64 | 5,100 → 4,476 | 458 → 321 |

With the same alternating benchmark procedure, the 16-element x86-64
word case took 142 ns before and 128 ns after. The one-element case
fell from 80 to 66 ns. Compare within each run because the shared host
gave different baseline timings across runs.

### Split live ranges

A function that keeps any value on the stack, or saves registers around a
call, is planned a second time. The [rewrite](../src/armature/splitting.coil)
walks each block with a budget of registers. When they run out, the value
whose next use is furthest away leaves its register. It is stored at most
once per block and comes back into a register when it is used again soon
enough to pay for the load. Otherwise the instruction reads the slot.
Constants are built again instead of being stored.

The next use can lie in a later block. Distances follow the nearest edge,
and a use after the current loop counts as further away than any use
inside it. A value that a loop only passes on therefore waits in memory
for the whole loop.

The result is an ordinary graph. Two conversions mark each move, and both
return their input unchanged.

| Node | Preferred home of the result |
| --- | --- |
| `Node::Convert(Conversion::Spill, x)` | A stack slot |
| `Node::Convert(Conversion::Reload, x)` | A register |

Each move defines a new value ID, so a value still has exactly one home
per ID. Allocation, edge copies, instruction selection and the
[allocation checkers](differential.md#symbolic-allocation-checks) need no
second way to describe locations. A move between two names for the same
slot emits nothing. Both nodes accept any type that fits in one register.

The second plan also treats the callee-saved registers as ordinary
registers that survive calls. Values that cross a call get them first, and
what does not fit goes to a slot once instead of being saved around every
call. Around a loop, values try to return to the register or slot where the
loop header expects them. A loop of one block is its own header: once its
parameters have homes, the values for the next round try to reuse them. A
parameter that is stored before the first call needs no preserved register
either.

Armature then [estimates both plans](../src/armature/split_homes.coil). A
memory access costs four times as much as a register copy, and each loop
level counts eight times. The cheaper plan is emitted, so a function whose
first plan stays in registers produces the same bytes as before. These
numbers come from the [cost workloads](costs.md) with no graph passes,
comparing `69ed885` with this change.

| Target | Workload | Code bytes | Executed stack accesses | Executed instructions |
| --- | --- | ---: | ---: | ---: |
| x86-64 | `pressure` | 1,659 → 1,038 | 831 → 347 | 1,432 → 1,047 |
| x86-64 | `calls` | 1,168 → 490 | 647 → 248 | 1,135 → 676 |
| AArch64 | `pressure` | 1,264 → 800 | 462 → 56 | 1,032 → 594 |
| AArch64 | `calls` | 1,088 → 488 | 504 → 234 | 1,226 → 641 |
| RV64 | `pressure` | 1,384 → 900 | 552 → 162 | 1,096 → 695 |
| RV64 | `calls` | 1,004 → 660 | 490 → 231 | 1,275 → 973 |

The second plan takes compile time. Emission takes 3.2 times as many
host instructions on `pressure` and 2.1 times on `calls`, and under 1%
more on `large`, which stays in registers. The time grows in line with
the number of blocks. A chain of 1,600 blocks that carries 30 values
takes about five times as long to compile as with the first plan alone.

There is no second plan when it cannot save a memory access. That is the
case when the first plan has no slots and saves registers for a single
call outside every loop: each value that the call would destroy needs one
write and one read in any plan. This covers the common function that ends
in a call and reads one more value after it. A module of 64 such functions
with 25 to 37 blocks each compiles with 145 million host instructions
instead of 745 million, to the same bytes (issue 72).

The first plan is kept in these cases.

- Code compiled with value ranges or with hooks that capture values,
  because those name the values of the original graph. Compiling the same
  function with a [value trace](modules.md) can therefore give different
  code. A line table alone does not change the code.
- Single-block functions that return an aggregate in floating registers.
- I128 halves and vectors kept as a pair of registers never move on their
  own, although other values can make room for them.

### Saves after an early return

A function can test its input and return before the code that needs
callee-saved registers ([#57](https://github.com/ardax-corp/armature/issues/57)).
Saving them on entry would make the short path pay for the long one.
Armature [looks for a block](../src/armature/late_saves.coil) that every path
to a call passes exactly once and saves the registers there instead. These
conditions must hold.

- No edge goes from the blocks after the save to a block before it or to
  the saving block itself. The block is therefore never inside a loop.
- Some path returns or traps without reaching it.

Values live in volatile registers up to that block. Its parameters arrive
in registers that need no save, and move to their preserved ones after the
save. The frame is still reserved on entry with room for the saved words,
so slots keep one address in the whole function.

Unwind tables record the save where it happens. Blocks are emitted in
graph order, so a block that runs without the save can follow one that
runs with it. The tables then mark those registers as unchanged again.

The `recursion` [cost workload](costs.md) makes two recursive calls behind
an early return. With no graph passes, saving on entry compares as follows.

| Target | Code bytes | Executed stack accesses | Executed instructions |
| --- | ---: | ---: | ---: |
| x86-64 | 139 → 139 | 983 → 763 | 2,396 → 2,282 |
| AArch64 | 196 → 180 | 984 → 764 | 2,775 → 2,390 |
| RV64 | 232 → 232 | 984 → 764 | 3,107 → 2,885 |

Saves stay on entry when the two paths join again after the calls, in
code compiled with value ranges or hooks that capture values, and for
registers that hold loop inputs in functions without calls.

A loop can run before the block that saves, such as a loop in front of a
check that rarely fails and then calls. It has only the volatile registers
then, and accesses the stack in every round if they are not enough
([#106](https://github.com/ardax-corp/armature/issues/106)). If the plan has
such a loop, Armature plans once more with the saves in front of it, or on
entry if no block there qualifies. The estimate decides between the two: one
save and a restore at each return, or the accesses of the loop.

A plan that may use all preserved registers takes them for every value that
is needed after a call, even where one slot would do. The emitter therefore
also tries a plan with the preserved registers of the first plan and as many
more as its loops have slots. The loop of issue 106 then saves one register
instead of five.

### Saves in the Windows prologue

Windows x64 finds saved registers through unwind codes, and each code names
one instruction of the prologue. Saves therefore can't move to a later block
there. Armature pushes the integer registers, sets RBP and then stores the
XMM registers ([#83](https://github.com/ardax-corp/armature/issues/83)).
Windows requires this order for stores at an offset.

- RBP stays below the saves, so the offset of every slot from RBP is the same
  with and without them. Termination handlers rely on that.
- The frame needs no room for the saves and keeps its alignment rules.
- The estimate for a plan already counts one store and one load for each
  register, so a function with one call outside a loop still saves the
  values around the call.

The callback loop of [the differential checks](differential.md) keeps four
values live across a call with ten arguments. Each iteration made 16 stack
accesses, eight of them for these values. Now it makes eight, all of them
for arguments and the return address.

### Registers around internal calls

The [`tuples` and `tiny` workloads](costs.md) call small internal functions.
Three changes reduce the work around such calls. The tables show code with
every pass enabled, before and after all three.

| Target | Workload | Code bytes | Executed stack accesses | Executed instructions |
| --- | --- | ---: | ---: | ---: |
| x86-64 | `tuples` | 290 → 260 | 119 → 73 | 418 → 282 |
| x86-64 | `tiny` | 1,353 → 1,353 | 389 → 197 | 840 → 552 |
| AArch64 | `tuples` | 296 → 244 | 120 → 14 | 417 → 287 |
| AArch64 | `tiny` | 2,192 → 1,424 | 390 → 6 | 866 → 578 |
| RV64 | `tuples` | 356 → 276 | 120 → 14 | 516 → 298 |
| RV64 | `tiny` | 2,768 → 1,232 | 390 → 6 | 1,128 → 456 |

Compiling `tuples` on AArch64 and RV64 now allocates about 45% more
objects, because the emitter compares a plan with preserved floating
registers. Elsewhere the number grows by less than 8%.

### Floating registers across calls

AArch64 preserves the low 64 bits of eight floating registers and RV64
preserves twelve floating registers. If the best plan so far keeps a
floating value in memory, the emitter tries one more plan that may use
them. It takes that plan only if the estimated cost is lower, including
the saves on entry and the loads before each return. The saved words share
the function's frame, and unwind tables record them. They also follow
[later saves](#saves-after-an-early-return).

A function with a vector in a register does not try this plan. A call may
change the high half of these registers on AArch64.

### Two-word results

A call that returns two words, such as two I64 values or two F64 values,
leaves each in its own ABI register. A `Node::Word` node that reads one of
them names that register's value. The allocator therefore gives the two
words separate homes as soon as the call ends, and the pair itself has no
home. Before, the first word of two floats crossed to an integer register
and back.

This applies when one `Node::Word` at most reads each word and nothing else
uses the pair. The nodes need not be next to the call. Any other pair keeps
the older form with both words in fixed banks. In the other direction, a
return of a final `Node::Words` takes its two inputs from wherever they are.

### Leaf functions without a frame record

With Linux unwind tables, every function used to push a frame record with
the caller's frame pointer and, on AArch64 and RV64, the return address. In
`tiny` that was a third of all executed instructions. A function now has no
record if it

- makes no calls,
- has no spill slots, local storage or saved registers, and
- takes no arguments from the stack.

The rules at the start of the table then hold for the whole function, so
its entry is also shorter. On x86-64, division, high halves of products and
bit counts can push a register for a few instructions. Functions with these
operations keep the record, because the distance from the stack pointer to
the caller's frame would change. macOS functions with unwind tables and
Windows functions always keep their record.

### A private convention for internal calls

[Issue #31](https://github.com/ardax-corp/armature/issues/31) asked whether
calls between functions of one module should use their own argument and
result registers. This table classifies the executed instructions that move
a word to or from the stack, before frame records were left out. The return
address that an x86-64 `call` pushes is not listed.

| Target | Workload | Calls | Frame records | Preserved registers | Spills and saves around calls | All instructions |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| x86-64 | `tuples` | 16 | 34 | 6 | 32 | 330 |
| x86-64 | `tiny` | 96 | 194 | 2 | 0 | 840 |
| x86-64 | `calls` | 48 | 98 | 14 | 39 | 663 |
| x86-64 | `recursion` | 109 | 220 | 216 | 108 | 2,282 |
| x86-64 | `tagged` | 20 | 42 | 4 | 0 | 595 |

Arguments and results already travel in registers, so a private convention
would mostly change which registers a callee may use. That can save at most
part of the two rightmost kinds of traffic. Frame records cost more in every
workload, and leaving them out needs no agreement between caller and callee.
Armature therefore keeps the platform convention for every function. This
also keeps any function callable from C and through pointers.

To pass the fields of a record as separate arguments, use a
[field call](blocks.md#passing-private-fields-to-a-fixed-callee). It gives the
private copy of the callee another signature under the same convention.

### Records in memory and as fields

These static counts compare a record of I32/F32 pairs that stays in memory
with the same fields as separate values. They come from the
[precision fixture](../testing/precision.coil), with the callee included for
the two calls. Each pair is memory / fields.

| Target | Case | Code bytes | Memory accesses | Register copies |
| --- | --- | ---: | ---: | ---: |
| x86-64 | 24 pairs across a callback | 2,968 / 2,072 | 348 / 218 | 31 / 30 |
| AArch64 | 24 pairs across a callback | 1,520 / 1,232 | 206 / 176 | 73 / 52 |
| RV64 | 24 pairs across a callback | 1,600 / 1,220 | 226 / 188 | 68 / 33 |
| x86-64 | Call with one pair | 76 / 46 | 8 / 4 | 2 / 2 |
| AArch64 | Call with one pair | 80 / 52 | 8 / 4 | 3 / 2 |
| RV64 | Call with one pair | 100 / 76 | 10 / 6 | 2 / 2 |
| x86-64 | Call with eight pairs | 442 / 352 | 56 / 34 | 3 / 6 |
| AArch64 | Call with eight pairs | 332 / 256 | 50 / 24 | 3 / 10 |
| RV64 | Call with eight pairs | 352 / 296 | 52 / 28 | 2 / 9 |

Separate fields need less code and fewer memory accesses in each case, also
when there are more of them than registers. The code contains no helper
calls and no conversion between F32 and F64. The remaining copies on
AArch64 and RV64 mostly belong to one edge of the first case, which
reverses the order of all 24 pairs.

### Next-use spill decisions

This section describes the first plan. The first step toward [#8](https://github.com/ardax-corp/armature/issues/8)
uses the next read at block entry. On the spill retry, check whether any
slot holds successive values. Only then allocate tables proportional to
the number of slots and parameters. Exclude slots occupied on entry or
reused in a way that would overwrite a two-address instruction's right
operand. For each remaining slot, find the register input whose only read
is latest and strictly after the slot's final use. The input takes the
slot and its register takes all those short-lived definitions. No extra
frame bytes are required.

The [entry prologue](targets.md) saves the input once. An internal edge
can write the slot directly. Blocks with calls keep their existing masks
and placements. This restricted policy keeps one home per value and
does not yet split a live range between reads or cache repeated reloads.

The table compares `6e31118` with this policy using the same updated
[benchmark fixtures](../benchmarks/graphs.coil). Each pair is before →
after. Times are median microseconds per function in the `total` column,
seven interleaved samples per build, 600 compilations per sample (5,000
for add5). Both builds used Coil 6e55327 in release mode with call folding
off on a shared x86-64 Linux host. The last column repeats the comparison
with both processes pinned to the same CPU.

| Target | Case | Bytes | Stack accesses | µs | µs pinned |
| --- | --- | ---: | ---: | ---: | ---: |
| x86_64 | delay2 | 59 → 59 | 0 → 0 | 16.5 → 20.4 | 21.0 → 20.5 |
| x86_64 | delay4 | 193 → 137 | 18 → 6 | 25.5 → 27.4 | 31.7 → 41.1 |
| x86_64 | delay6 | 295 → 199 | 30 → 10 | 44.4 → 42.4 | 39.5 → 38.4 |
| x86_64 | delay14 | 703 → 607 | 78 → 58 | 57.8 → 69.4 | 78.7 → 83.7 |
| x86_64 | pressure | 632 → 632 | 38 → 38 | 48.2 → 46.3 | 47.1 → 41.1 |
| x86_64 | add5 | 5 → 5 | 0 → 0 | 9.9 → 7.6 | 7.6 → 10.3 |
| x86_64 | checked | 235 → 235 | 0 → 0 | 50.0 → 48.8 | 48.5 → 56.1 |
| aarch64 | delay2 | 72 → 72 | 0 → 0 | 18.9 → 16.2 | 14.0 → 15.7 |
| aarch64 | delay14 | 464 → 400 | 24 → 8 | 51.0 → 61.0 | 55.7 → 61.3 |
| riscv64 | delay2 | 72 → 72 | 0 → 0 | 17.4 → 19.1 | 17.9 → 24.8 |
| riscv64 | delay14 | 560 → 480 | 48 → 28 | 85.4 → 76.0 | 75.1 → 82.9 |

The wider cases trade compilation work for fewer memory instructions.
Pinned delay14 compilation took about 6–10% longer. The register-only
path returns before the analysis and retains the same code sizes and
zero stack accesses. Its timing varies considerably, even changing
direction between runs on add5. These measurements do not establish
a compile-time improvement or rule out a slowdown on that path.

## Code quality checks and register preferences

- [#19](https://github.com/ardax-corp/armature/issues/19) is covered by
  [per-target CI limits](../README.md#check-generated-code-quality).
  Keep counts for both register pressure and constants under pressure.
  The latter uses values outside the arithmetic immediate ranges so that
  changes to spill behavior remain visible.
- [#20](https://github.com/ardax-corp/armature/issues/20) proposes register
  preferences at returns, calls and edges. Returns, [call arguments](#call-argument-measurements) and
  [adjacent edges](#internal-edge-transfers) use preferences today. Hints must never evict a live value or
  force a spill. A two-address instruction can still require an input copy,
  so count total moves and bytes. Use the existing parallel call scheduler
  for the remaining copies.
- [#21](https://github.com/ardax-corp/armature/issues/21) led to a
  [copy and reload audit](#redundant-copies-and-reloads) and reuse of
  repeated spilled arguments inside the parallel copy scheduler.

## Compute shaders

[#22](https://github.com/ardax-corp/armature/issues/22) is a separate
experiment outside the CPU migration path. Keep a SPIR-V implementation
behind a graph backend with its own module writer. It needs structured
control flow, dominance, merge information and device capabilities. It
does not need native register allocation, C calling conventions or ELF.
Keep invocation IDs, workgroup dimensions and push constants in a
shader-specific interface. Reject unsupported graphs and indirect calls
explicitly. Require device support for each optional width and buffer
addressing mode, and carry the alignment of memory accesses.

The [first experiment](spirv.md) does this for integers. It fills a buffer
through a device address, validates the module with `spirv-val`, runs it on
lavapipe from a small C host and compares every word against a CPU
reference. Shader syntax and annotations belong to the language frontend.

## Return register measurements

For [#20](https://github.com/ardax-corp/armature/issues/20), the native
allocators now prefer the target's result register when it is free.
On x86-64, a separate destination lets the encoder use LEA for addition
and for subtraction of a negatable signed 32-bit immediate. The add5 case
drops one move and shrinks from 8 to 5 bytes. The pressure case drops
from 680 to 632 bytes. Stack access counts stay unchanged across all
18 cases measured at the time.

Median total compilation time in ns/function on one shared Linux x86-64
host, alternating the 420e59b and updated binaries for ten samples each
(Coil 6e55327, release, call folding off). Each sample compiled add5
30,000 times or pressure 2,000 times.

| Target | Case | Before | After |
| --- | --- | ---: | ---: |
| x86-64 | add5 | 2828 | 3087 |
| x86-64 | pressure | 21892 | 20076 |
| AArch64 | add5 | 3251 | 3080 |
| AArch64 | pressure | 20897 | 21385 |

Timings varied across runs, including an increase on x86-64 add5. Treat
the byte reductions as reproducible and retest compilation cost on a
dedicated host before drawing speed conclusions.

## RISC-V and shared target support

The [Linux RV64 target](riscv64.md) now supports typed functions, graphs,
spills and indirect calls. The five RISC-V issues below record the design
and tests. The [comparison branch path](blocks.md#comparison-branches)
uses direct conditional branches with a long-range fallback. Keep Windows,
Darwin and Coil integration independent of RV64 availability.

1. [#23](https://github.com/ardax-corp/armature/issues/23) separates ABI
   data from instruction encoding. Pass argument, result, scratch and
   allocatable registers, stack alignment and entry return-address size
   explicitly. Share allocation, move scheduling and graph traversal.
   Compare emitted bytes and compile times before and after refactoring.
   Leave the postfix API unchanged.
2. [#24](https://github.com/ardax-corp/armature/issues/24) adds
   [ELF flags](typed.md#custom-elf-flags). Linux lp64d requires machine
   243 and flags 4 even for integer-only bodies. The header test uses a
   hand-encoded return. A matching ELF header alone cannot validate an ABI.
3. [#25](https://github.com/ardax-corp/armature/issues/25) starts RV64IM
   integer code generation without compressed instructions. Exclude x0
   from allocation. Maintain sign-extended I32 values, including unsigned
   ABI parameters and returns. Test 12-bit immediates, constant construction,
   explicit zero extension, comparisons and memory accesses in register-only
   functions against disassembly, emulation, differential and linked C tests.
4. [#26](https://github.com/ardax-corp/armature/issues/26) adds graphs and
   spills. Keep comparison inputs live through branches. Test the ±4 KiB
   conditional range, inverted branches over JAL and JumpRange errors.
   Reserve separate address and data scratch registers for stack copies
   beyond 2047 bytes. Include wide edges, symbolic checks and size budgets.
5. [#27](https://github.com/ardax-corp/armature/issues/27) adds indirect
   calls. Schedule the pointer with a0–a7, sign-extend I32 stack and register
   arguments, align SP to 16 bytes and preserve ra and [live words](calls.md).
   Test callbacks that clobber all volatile registers. Named calls use CALL_PLT
   under #16. Callee-saved allocation depends on #15.

### Shared target measurements

For [#23](https://github.com/ardax-corp/armature/issues/23), the shared
allocator, graph, stack and call paths use [machine descriptors](targets.md).
ELF selection is centralized in the built-in registry. Third-party targets
can supply their own descriptor to a graph compiler and an ELF module.
The postfix API keeps its original two targets.

The 26 x86-64 and AArch64 objects from the cross suite, including the
adapter fixtures, matched the pre-refactor objects byte for byte. All 18
static size and stack limits also passed. The following numbers are median
total ns/function on a shared x86-64 Linux host with Coil 6e55327, release,
call folding off. We alternated six runs of each binary. The baseline uses
the graph backend at 3185263, unchanged in 4f46563. The new benchmark measures setup
and reuse of one GraphCompiler. Both paths verify each graph every time.

| Target | Graph | Rounds per run | Before | New per function | Reused |
| --- | --- | ---: | ---: | ---: | ---: |
| x86-64 | add5 | 30000 | 3199 | 3806 | 3294 |
| x86-64 | pressure | 2000 | 21307 | 26535 | 25560 |
| x86-64 | diamonds | 100 | 443534 | 536923 | 495023 |
| x86-64 | calls | 1000 | 35007 | 45857 | 39967 |
| AArch64 | add5 | 30000 | 3047 | 3775 | 3120 |
| AArch64 | pressure | 2000 | 21005 | 23091 | 22585 |
| AArch64 | diamonds | 100 | 493877 | 495482 | 488976 |
| AArch64 | calls | 1000 | 35924 | 41897 | 41351 |

Reuse recovered most of the setup cost on add5. Several larger samples
still compiled more slowly. Profile the callback dispatch and per-call
argument lists before extending the interface. Recheck on an idle host
since individual runs varied. The graph benchmark now reports both modes
and compares their output to allocation replay.

## Branch measurements

For #12, #13 and #26 we compared 0c442b5 with fused comparisons, direct
edges and fallthrough selection. Code sizes exclude object headers.
Times are median total compilation ns/function on a shared Linux x86-64
host, alternating two release binaries for six samples each (Coil
6e55327, call folding off). Each sample used 100 compilations of diamonds
or 3,000 of nested or series.

| Target | Graph | Bytes before | Bytes after | ns before | ns after |
| --- | --- | ---: | ---: | ---: | ---: |
| x86-64 | diamonds | 3204 | 2180 | 442278 | 463211 |
| x86-64 | nested | 85 | 48 | 13701 | 12670 |
| x86-64 | series | 115 | 99 | 14761 | 18146 |
| AArch64 | diamonds | 3076 | 2308 | 522268 | 512509 |
| AArch64 | nested | 68 | 40 | 12383 | 12210 |
| AArch64 | series | 124 | 112 | 16512 | 20095 |
| RV64 | diamonds | 2820 | 2052 | 590652 | 649531 |
| RV64 | nested | 64 | 44 | 14081 | 15990 |
| RV64 | series | 124 | 112 | 14276 | 15575 |

Code shrank on all nine comparisons, with no stack accesses in these
cases. The wide carried loop saved two stack accesses on x86-64 and
AArch64. Compilation timings were mixed. In particular, series took
longer to compile on all three targets. Recheck on an idle host and
measure the cost of the suffix scan for extra comparison uses when
introducing the function-wide use tables in #6.

The mixed scalar allocator also uses [integer comparison branches](blocks.md#comparison-branches).
It retries the full graph with materialized conditions if the combined
spill, local and result storage exceeds the frame limit. A block can fit
on its own and still leave insufficient room for another block's locals.

For a size comparison against `dd85d61`, compile the twelve functions
in `adapters/fixtures/extrema.coil` in declaration order as one object
with `--coil-unwind report_panic`, without optional graph passes or
unwind tables. The figures include alignment padding in ELF `.text`.
They measure code size only.

| Target | Bytes before | Bytes after |
| --- | ---: | ---: |
| x86-64 | 29690 | 27129 |
| AArch64 | 22272 | 21812 |
| RV64 | 24412 | 23672 |

## Vector values in integer registers

For the [I128 vector interface](vectors.md#applying-a-kernel-to-existing-i128-values),
the following sizes compare the same functions in `examples/vector.coil`
using the lowering from `fd8f4bd` and the direct word lowering. Each cell
shows ELF function bytes before → after, excluding alignment padding.
`integer_mix` adds, swaps, multiplies and subtracts two I64 lanes.
`integer_logic` combines AND, OR and XOR on 16 bytes.

| Kernel | x86-64 | AArch64 | RV64 | RV64 + V |
| --- | ---: | ---: | ---: | ---: |
| `integer_mix` | 96 → 36 | 100 → 40 | 100 → 40 | 96 → 40 |
| `integer_logic` | 1464 → 35 | 792 → 40 | 904 → 40 | 80 → 40 |

The original byte operations exceeded the two scratch registers available
to inline SIMD in a function with stack objects on x86-64 and AArch64.
The scalar fallback expanded every lane. The new path uses the integer
allocator directly. `tests/linked.py` checks both results and local stack
traffic for these functions on the three baseline targets. These sizes
do not establish execution speed for longer kernels.

## Packed integer shifts

SSE2 immediate shifts use one amount across the register, which is what
[`Step::Shift`](vectors.md#shift-all-lanes-by-one-count) asks for. Bytes
have no shift of their own. For a logical shift, move the words and clear
the bits that come from the other byte, with a mask built from ones by
`PCMPEQD`, `PSRLW` and `PACKUSWB`. For an arithmetic right shift, duplicate
each byte into a word, shift the words by eight more and pack them again.
A left shift of bytes by one is `PADDB`. SSE2 has no arithmetic right shift
of 64-bit lanes, so complement negative lanes before and after the logical
one. NEON and RISC-V V have every shift. RISC-V V takes five bits of count,
so 64-bit lanes need up to three.

[Counted loops](counted-loops.md) use this form for literal counts. Before
it, each count was a vector, and on x86-64 a packed loop ran more
instructions than the scalar one. Executed instructions for 1,024 elements:

| Loop on x86-64 | Scalar | Packed before | Packed now |
| --- | ---: | ---: | ---: |
| Bit counts with masks | 26,636 | 37,454 | 18,489 |
| Byte order reversal | 19,477 | 30,790 | 5,681 |
| Parity by folding | 26,636 | 39,493 | 15,399 |

Shifts by a different count in each lane stay packed as well. They execute
more instructions than the scalar loop, but each scalar shift by a register
takes several cycles. On a shared Xeon at 2.1 GHz, `d[i] = a[i] >> b[i]`
over 1,024 I32 elements took 1.2 µs instead of 1.9 µs.

For
[`I16x8` per-lane shifts](vectors.md#per-lane-integer-shifts), first
copy the count lanes and shift them left by 12. This discards the high
bits and preserves the original counts when data and counts share a
register. For amounts 8, 4, 2 and 1, sign-extend the current top bit to
a lane mask and select the shifted or original lane using
`x ^ ((shifted ^ x) & mask)`. Double the count words between steps.

For `I8x16`, shift the count words left by five. Bits crossing from the
low byte enter only the low five positions of the high byte, below
the three positions used for amounts 4, 2 and 1. Compare signed bytes
against zero to extract each mask. Use byte doubling between steps to
keep neighboring counts independent. Repeated byte doubling also
implements the left shift itself.

For right shifts, duplicate each data byte into both halves of a word
with `PUNPCKLBW` and `PUNPCKHBW`. Shift the words by eight plus the
requested amount to discard the low copy. A logical result fits an
unsigned byte and an arithmetic result fits a signed byte, so
`PACKUSWB` and `PACKSSWB` respectively restore the original lane order
without saturating. The high temporary can become the mask after packing.

For `I32x4`, use the same strategy as for halfwords with an initial shift
of 27 and five amounts from 16 to 1. Each step uses `PSRAD` by 31 to
make the mask and `PADDD` to advance to the next bit.

For `I64x2`, keep the low six bits of each count using `PSLLQ` and
`PSRLQ` by 58. The variable forms of these instructions apply the low
64-bit count to both lanes. Shift the original input by the first count
and a copy with the upper lane moved down by the second count. Join the
low halves with `PUNPCKLQDQ`. For arithmetic right shifts, duplicate
the high dword of each lane and shift it arithmetically by 31 to obtain
a sign mask. XOR with that mask before and after the logical shift.
Complementing negative inputs twice this way fills the vacated bits
with ones, including when a count of 63 leaves only the sign bit.

All four widths reserve three scratch registers.
Reserve XMM13–15 on System V and XMM3–5 on Windows. A shared pair alone
cannot accommodate this sequence, so those inline regions scalarize.

Build the [product benchmark](#packed-integer-multiplication) and run
`target/products --shifts` to measure the same dependency chain for shifts.
On one AMD EPYC 9V74 host, seven samples of three million calls per mode
gave these median CPU times. Sizes are ELF function bytes excluding padding.

| Kernel | Scalar bytes | SSE2 bytes | Scalar ns/call | SSE2 ns/call |
| --- | ---: | ---: | ---: | ---: |
| `shl8` | 1083 | 162 | 25.18 | 7.37 |
| `shru8` | 1529 | 223 | 37.19 | 10.64 |
| `shrs8` | 1529 | 223 | 36.56 | 9.92 |
| `shift_sum8` | 3314 | 446 | 98.23 | 20.79 |
| `shl16` | 429 | 190 | 10.44 | 9.09 |
| `shru16` | 591 | 190 | 15.53 | 9.02 |
| `shrs16` | 591 | 190 | 15.24 | 8.08 |
| `shift_sum16` | 1246 | 380 | 27.85 | 8.75 |

For the wider lanes, a separate run on the same processor model with
the same sample counts compared `Mode::Scalar` and `Mode::RequireSimd`.
The suffix `_packed` selects the latter in the example object.

| Kernel | Scalar bytes | SSE2 bytes | Scalar ns/call | SSE2 ns/call |
| --- | ---: | ---: | ---: | ---: |
| `shl32` | 85 | 232 | 4.68 | 9.91 |
| `shru32` | 85 | 232 | 3.93 | 9.84 |
| `shrs32` | 85 | 232 | 4.11 | 11.67 |
| `shift_sum32` | 284 | 464 | 15.24 | 22.53 |
| `shl64` | 37 | 60 | 2.30 | 5.11 |
| `shru64` | 37 | 60 | 3.62 | 7.23 |
| `shrs64` | 37 | 82 | 4.16 | 8.25 |
| `shift_sum64` | 75 | 142 | 2.95 | 7.67 |

Based on the smaller code and shorter dependency chains, automatic SSE2
pointer kernels keep scalar lowering for live wide shifts. This comparison
does not measure by-value calls where both operands are already in registers.

The [native C check](../tests/vector_value.c) covers every byte value
paired with every byte count, plus all 65,536 halfword values with all
16 effective counts in each lane. The linked tests also check nonuniform high bits,
overlap, chained operations and a by-value arithmetic shift of a vector
by itself. Timings are local observations and do not gate tests.

## Packed integer multiplication

Compare the standalone [vector kernels](vectors.md#selecting-a-lowering)
on x86-64 or AArch64 Linux with the matching host object. The benchmark
runs seven samples of three million calls per mode. It reports median
process CPU time per call, including the call and memory access. Each
call writes the next call's first operand. Independent products in a
longer kernel can have different throughput.

```sh
mkdir -p target
host=$(uname -m)
coil --fold-calls off --root src --root ../coil-stdlib/src examples/vector.coil \
    -- "$host" > "target/$host-vector.o"
cc -std=c11 -O2 benchmarks/products.c "target/$host-vector.o" -o target/products
target/products
readelf -sW "target/$host-vector.o" | grep -E ' mul(8|16|32|64)(_scalar|_packed)?$'
```

ELF function sizes in bytes, excluding padding, for the two explicit modes
in `examples/vector.coil` follow. The automatic mode uses the smaller
sequence except for SSE2 with 32-bit lanes.

| Lane bits | x86-64 scalar | x86-64 packed | AArch64 scalar | AArch64 packed |
| --- | ---: | ---: | ---: | ---: |
| 8 | 729 | 68 | 420 | 20 |
| 16 | 287 | 20 | 148 | 20 |
| 32 | 65 | 53 | 68 | 20 |
| 64 | 33 | 58 | 36 | 48 |

On one AMD EPYC 9V74 host, the median for 32-bit lanes was 3.11 ns
scalar and 4.86 ns packed. The SSE2 sequence saves 12 bytes but adds
shuffles to the dependency chain. Byte lanes took 21.99 ns scalar and
6.26 ns packed. These are local observations. Recheck on the intended
processor before overriding the default. The AArch64 decision uses
code size only. No timing is inferred from emulation.

## Guarded array loops

[Loop vectorization](vectors.md#automatic-loop-vectorization) adds
a one-time dependence check and a scalar tail. Compare I32 addition
and an in-place F64 update with and without this pass on a Linux host.
Both versions use the same block layout pass.

```sh
mkdir -p target
host=$(uname -m)
coil --fold-calls off --root src --root ../coil-stdlib/src examples/vector.coil \
    -- "$host" > "target/$host-vector.o"
cc -std=c11 -O2 benchmarks/vector_loops.c "target/$host-vector.o" -o target/vector-loops
target/vector-loops
readelf -sW "target/$host-vector.o" | grep -E ' array_(add|update)(_scalar)?$'
```

The benchmark alternates modes and reports the median of seven samples
of process CPU time per call. It uses disjoint arrays, includes call
overhead and checks the output after each sample. In two runs on an AMD
EPYC 9V74, a three-element call took 4.0 ns scalar and 4.3–5.6 ns guarded.
For 64 elements, the ranges were 56.7–57.8 ns scalar and 12.6–15.8 ns
guarded. These are local observations on warm data. The break-even
length depends on the processor and workload.

| ELF target | Scalar bytes | Guarded bytes |
| --- | ---: | ---: |
| x86-64 | 46 | 156 |
| AArch64 | 44 | 132 |
| RV64 baseline | 44 | 180 |
| RV64 with V | 44 | 136 |

Sizes exclude padding. Baseline RV64 expands the kernel back to individual
lane operations while retaining the guards. Skip this pass for a target
without suitable SIMD unless measurements justify the larger code.
The cross-target tests check results and memory accesses independently
of these measurements.

### In-place and multi-input loops

The recognizer walks backwards from a single store. It marks every
contributing load and arithmetic step in one table indexed by local
value ID. A separate mark identifies pointer increments, the count
decrement and their constants. Anything left over disqualifies the loop.
A forward walk reuses that table to map scalar IDs to kernel IDs.
This keeps shared subexpressions intact and takes linear time and space
in the size of the candidate. A pointer used for both load and store
advances once and needs no overlap test against itself.

On targets with separate emission callbacks for shared and unshared
registers, each block uses its own floating-point register requirements.
A value live across an edge appears explicitly in the destination
parameters. This lets a packed loop with only pointer and count parameters
use the volatile vector bank even when its scalar tail needs floating
registers. If a floating kernel falls back to scalar operations, all
kernels in that block are reconsidered with the smaller register set.

The update benchmark computes `d = dst[i] - src[i]`, then
`dst[i] = d * d + dst[i]`. It starts each destination a quarter below
the corresponding source so repeated calls converge. Both versions
must finish with identical results. On the same CPU model, two local
runs with 64 doubles measured 217–270 ns per scalar call and 35–58 ns
per guarded call. These timings depend on system load. The sizes below
exclude padding and include the scalar tail in each guarded function.

| ELF target | Scalar update bytes | Guarded update bytes | Guarded three-input mix bytes |
| --- | ---: | ---: | ---: |
| x86-64 | 82 | 176 | 199 |
| AArch64 | 48 | 124 | 172 |
| RV64 baseline | 84 | 180 | 292 |
| RV64 with V | 84 | 160 | 176 |

### Counted loops

[Counted loop vectorization](counted-loops.md) accepts index variables,
bounds checks, several arrays, narrow elements and totals. It proves
a number of iterations once and leaves the original loop to finish.
Time selected loops from its [fixtures](../testing/loop_shapes.coil) on a
Linux host:

```sh
mkdir -p target
coil package --fold-calls off --root testing --root src --root ../coil-stdlib/src \
    testing/vector_counted.coil -o target/emit-counted
target/emit-counted "$(uname -m)" > target/counted.o
cc -std=c11 -O2 benchmarks/counted_loops.c target/counted.o -o target/bench-counted
target/bench-counted
```

One run on a shared Xeon at 2.1 GHz gave these medians, in nanoseconds
per call from scalar to packed. Code placement alone can move such
figures, so treat small differences as noise.

| Loop | 3 elements | 16 | 64 | 1024 |
| --- | ---: | ---: | ---: | ---: |
| `scale32`, I32 by a constant | 4.9 → 7.8 | 24 → 19 | 92 → 32 | 1446 → 343 |
| `saxpy`, F32 `a * x + y` | 5.3 → 6.6 | 18 → 14 | 71 → 20 | 1081 → 194 |
| `checked`, two bounds checks per element | 4.9 → 8.2 | 16 → 15 | 63 → 21 | 1041 → 197 |
| `cipher`, XOR of bytes | 4.9 → 7.2 | 9.0 → 12.7 | 32 → 14 | 497 → 50 |
| `upper`, bytes with a comparison | 5.8 → 6.6 | 22 → 13 | 114 → 19 | 2119 → 165 |
| `dot32`, I32 sum of products | 5.3 → 6.2 | 19 → 14 | 71 → 27 | 1093 → 315 |
| `dot64`, I64 sum of products | 6.2 → 7.2 | 20 → 17 | 74 → 47 | 1113 → 691 |
| `conditional_sum`, ordered I64 | 6.3 → 7.1 | 21 → 39 | 89 → 124 | 1522 → 1814 |
| `sum_u8_64`, I64 sum of bytes | 6.6 → 7.7 | 28 → 23 | 58 → 17 | 651 → 105 |
| `matches`, I64 count of equal bytes | 9.0 → 8.0 | 36 → 21 | 86 → 21 | 1174 → 134 |
| `distance`, I64 sum of byte differences | 8.1 → 9.3 | 39 → 20 | 114 → 32 | 1615 → 354 |
| `dot_s8_32`, I32 sum of byte products | 7.0 → 8.6 | 28 → 16 | 86 → 27 | 1077 → 235 |
| `sum_s32_64`, I64 sum of I32 | 8.2 → 7.6 | 33 → 16 | 75 → 29 | 912 → 329 |
| `dot_s32_64`, I64 sum of I32 products | 8.2 → 8.2 | 36 → 29 | 95 → 79 | 1291 → 1103 |
| `checked_s32_64`, sum with overflow checks | 3.9 → 3.8 | 25 → 14 | 37 → 20 | 399 → 191 |
| `checked_u8_64`, the same over bytes | 3.9 → 4.9 | 14 → 11 | 40 → 12 | 396 → 56 |
| `indexed`, I64 with a checked index | 3.4 → 4.0 | 9.8 → 10 | 40 → 25 | 503 → 218 |

A call too short for the packed loop paid up to 3.4 ns for the guard.
Requiring eight iterations keeps most other calls at or below their scalar
time. The row `conditional_sum` shows why the default policy rejects ordered
comparisons of I64 elements. Totals take up to eight elements per
iteration, because each iteration waits for the previous total to reload.

**Wide totals.** A kernel has one lane size, so a total of small elements
needs another way to widen them than unpacking. An I64 lane holds eight
bytes. Masking every other byte, shifting the rest down and adding both
gives four 16-bit sums, and two more rounds give one 64-bit sum. Since the
order of a sum does not matter, no lane has to move. Signed elements get
their sign bit flipped first, and the sum of the flipped bits is subtracted
at the end, because SSE2 has no right shift of I64 lanes with sign fill.
Terms that need arithmetic take a kernel of their own, which writes to a
slot on the stack. A term that occupies more bits than its elements repeats
the calculation for each element inside a lane.

A stored byte or halfword whose calculation needs more bits works the same
way. The results of the elements inside a lane are shifted back to their
places and joined with OR, so SSE2's saturating packs are not needed.

The ranges come from [one pass over the loop](../src/armature/loop_trace.coil)
that runs only when a kernel asks for one. They also let the pass accept
more right shifts and comparisons of narrow elements than the loads alone
would.

Code grows by a guard, a setup block and the packed loop. These sizes in
bytes exclude padding:

| Loop | x86-64 | AArch64 | RV64 baseline | RV64 with V |
| --- | ---: | ---: | ---: | ---: |
| `scale32` | 72 → 545 | 88 → 300 | 112 → 456 | 112 → 316 |
| `checked` | 93 → 555 | 124 → 384 | 124 → 588 | 124 → 400 |
| `dot32` | 69 → 394 | 80 → 312 | 108 → 564 | 108 → 336 |
| `cipher` | 58 → 489 | 64 → 280 | 88 → 1060 | 88 → 296 |
| `upper` | 69 → 489 | 84 → 324 | 108 → 3928 | 108 → 412 |
| `fill` | 31 → 172 | 56 → 188 | 68 → 288 | 68 → 212 |

Baseline RV64 expands every lane, so a byte loop grows thirtyfold for no
gain. Leave the pass out there.

The pass costs little where it finds nothing. Per function set of the
[cost workloads](costs.md), it took between an eighth and two thirds of the
time of `transform_graph` with an empty pass on those without array loops.
On `arrays` it took 80 µs against 18 µs. Flattening a
candidate is limited to 96 operations, so a large function stays linear.

### Search loops

[Search loop vectorization](search-loops.md) accepts loops that stop on
loaded data. Time those that [search one array](../testing/search_shapes.coil):

```sh
mkdir -p target
coil package --fold-calls off --root testing --root src --root ../coil-stdlib/src \
    testing/vector_find.coil -o target/emit-find
target/emit-find "$(uname -m)" > target/find.o
cc -std=c11 -O2 benchmarks/search_loops.c target/find.o -o target/bench-find
target/bench-find
```

One run on a shared Xeon at 2.1 GHz gave these medians, in nanoseconds per
call from scalar to packed, without a promise about the memory behind the
match. Nothing matches in the first four columns. In the last one the
fourth of 1,024 elements does.

| Loop | 3 elements | 16 | 64 | 1024 | Early match |
| --- | ---: | ---: | ---: | ---: | ---: |
| `find8`, a byte | 4.3 → 4.9 | 12 → 10 | 41 → 18 | 340 → 37 | 4.5 → 4.3 |
| `length`, `strlen` | 3.9 → 3.9 | 12 → 15 | 33 → 17 | 226 → 34 | 3.9 → 3.9 |
| `letters`, outside a range or zero | 3.9 → 4.3 | 13 → 14 | 65 → 25 | 1104 → 146 | 4.5 → 4.9 |
| `find16`, a 16-bit integer | 3.3 → 4.8 | 8.5 → 10 | 38 → 20 | 329 → 77 | 3.5 → 4.5 |
| `find32`, an I32 | 3.3 → 4.5 | 8.5 → 10 | 35 → 20 | 346 → 118 | 3.5 → 5.6 |
| `find64`, an I64 | 3.3 → 5.5 | 8.5 → 13 | 39 → 30 | 346 → 294 | 3.3 → 4.8 |
| `less_f32` | 3.3 → 5.2 | 13 → 14 | 62 → 22 | 816 → 118 | 3.5 → 4.8 |

An aligned group of 64 bytes takes about as long as two scalar iterations.
Without the eight scalar iterations in front, an early match cost 10 to
17 ns more than before. SSE2 compares I64 lanes in two halves, which
leaves little of the gain. The hand-written `find_byte`, which reads only
below its length, takes 22 ns for 1,024 bytes.

**Short searches.** The guard ran before the scalar iterations when these
times were taken. It now runs after them, so a search that ends early pays
for a counter only. In a later run on the same kind of host, `find8` took
3.6 ns for three elements with either form, against 5.7 ns with the guard in
front. The times for 64 and more elements did not change. The
[`search` workload](costs.md) looks for six bytes at every position of a text
and never reaches the packed loop. `standard` executes 1,607 instructions on
x86-64. The pass made that 3,086 with the guard in front and makes it 1,827
now. On AArch64 1,598 became 2,196 and is now 1,741.

Code size in bytes, excluding padding, from scalar to packed:

| Loop | x86-64 | AArch64 | RV64 baseline | RV64 with V |
| --- | ---: | ---: | ---: | ---: |
| `find8` | 31 → 900 | 44 → 652 | 48 → 4736 | 48 → 720 |
| `find8` with the promise | 31 → 517 | 44 → 616 | 48 → 4648 | 48 → 700 |
| `length` | 33 → 379 | 32 → 388 | 40 → 4252 | 40 → 464 |
| `letters` | 67 → 1212 | 68 → 808 | 80 → 10764 | 80 → 920 |
| `less_f32` | 49 → 993 | 52 → 676 | 56 → 1216 | 56 → 744 |

Loops over [two arrays or with stores](../testing/pair_shapes.coil) read
blocks at any alignment and stop in front of each page. In this run the
arrays had different alignments and were equal, or were copied whole. Build
`testing/vector_pairs.coil` and `benchmarks/pair_loops.c` in the same way.

| Loop | 3 elements | 16 | 64 | 1024 | 4096 |
| --- | ---: | ---: | ---: | ---: | ---: |
| `compare`, `memcmp` | 5.0 → 4.7 | 18 → 9.1 | 45 → 19 | 483 → 46 | 1878 → 158 |
| `strings`, `strcmp` | 5.2 → 6.4 | 25 → 18 | 43 → 20 | 404 → 60 | 1569 → 260 |
| `copy_string`, `strcpy` | 3.6 → 4.5 | 12 → 19 | 36 → 21 | 329 → 47 | 1258 → 172 |
| `combine`, two sources | 3.9 → 5.8 | 12 → 13 | 52 → 23 | 625 → 71 | 2381 → 267 |
| `mismatch32`, I32 | 3.3 → 4.2 | 10 → 12 | 40 → 17 | 684 → 190 | 2801 → 727 |
| `copy_until32`, I32 | 3.9 → 4.5 | 12 → 12 | 43 → 21 | 622 → 173 | 2533 → 673 |
| `in_place`, I32 | 3.3 → 4.5 | 11 → 12 | 47 → 22 | 490 → 197 | 1877 → 757 |
| `add32`, signed overflow check | 4.5 → 5.8 | 20 → 19 | 91 → 26 | 1364 → 301 | 5589 → 1171 |
| `borrow32`, unsigned | 2.6 → 3.6 | 8.3 → 9.9 | 36 → 19 | 489 → 210 | 1997 → 809 |
| `times10`, I32 by a literal | 3.1 → 3.8 | 12 → 13 | 47 → 27 | 734 → 256 | 3021 → 1004 |
| `subtract64`, signed I64 | 4.2 → 6.1 | 20 → 19 | 89 → 40 | 1385 → 586 | 5536 → 2322 |
| `carry64`, unsigned I64 | 3.9 → 5.9 | 16 → 18 | 66 → 43 | 938 → 616 | 3023 → 1983 |

| Loop | x86-64 | AArch64 | RV64 baseline | RV64 with V |
| --- | ---: | ---: | ---: | ---: |
| `compare` | 53 → 697 | 68 → 632 | 68 → 5144 | 68 → 744 |
| `strings` | 65 → 775 | 76 → 656 | 92 → 8256 | 92 → 792 |
| `copy_string` | 40 → 578 | 52 → 544 | 36 → 5188 | 36 → 612 |
| `combine` | 82 → 1166 | 76 → 904 | 76 → 8252 | 76 → 1028 |

**Overflow checks.** The flag of a signed sum is the sign of a bitwise
expression, and a mask reads only the sign bit of each lane. So the packed
check needs no comparison, which also makes it fast for I64 lanes on SSE2.
A carry out of an I64 lane is the sign of `d ^ ((x ^ y) & (d ^ y))` with
`d = x - y`, for the wrapped sum `x` and one operand `y`. The same sequence
can order any two I64 lanes, but a plain search with it took 650 ns where
the scalar loop took 620, so those stay scalar. A product with a literal
overflows outside two limits. Both are at most half of the type away from
zero, so the signs of two differences decide, and the pass needs no upper
half of the product.

The pass takes up to 2% of the compile time of the
[cost workloads](costs.md) without a loop, and 10 to 23 µs per function for
those with one that it leaves alone. A packed search takes about 1.5 ms to
compile on x86-64 instead of 0.1 ms. It has ten times the operations, and
70% of its time goes to the second plan that
[splits live ranges](#split-live-ranges) when values do not fit in registers.

## Call argument measurements

The allocator checks the final consumer of a value that needs a fresh
register. If that consumer is a call, it considers only the argument
positions passed in registers. This costs no table per function and
bounds the scan at six or eight positions on the built-in targets.
It keeps dying input registers and leaves call results alone. A spill
retry uses the original allocation order. Applying preferences on that
path grew the x86-64 `calls` benchmark from 838 to 841 bytes.

In `arguments`, a callback receives the same input twice followed by four
sums in reverse order. Disassembly shows two copies remain on each target,
one to protect the callback pointer and one to duplicate the input.

| Target | Register copies | Code bytes | Stack accesses |
| --- | ---: | ---: | ---: |
| x86-64 | 7 → 2 | 49 → 34 | 0 → 0 |
| AArch64 | 8 → 2 | 72 → 48 | 2 → 2 |
| RV64 | 7 → 2 | 68 → 48 | 2 → 2 |

Median total compilation time in ns/function on a shared Linux x86-64
host, alternating 8bbc533 plus the fixture and the updated allocator
for seven samples (Coil 6e55327, release, call folding off). Each sample
compiled `add5` 5,000 times or the other cases 600 times.

| Target | add5 | series | arguments | calls |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 7900 → 6994 | 19975 → 25853 | 16742 → 12327 | 57334 → 58270 |
| AArch64 | 6881 → 6954 | 20920 → 26671 | 8938 → 9521 | 53970 → 51940 |
| RV64 | 8843 → 9414 | 27436 → 29016 | 20982 → 16741 | 81311 → 85349 |

The call-free `series` medians rose on all targets. Shared-host timings
varied widely, so repeat on an isolated host before attributing the
change to the allocator. The existing eighteen cases retained their
code sizes and stack access counts in both block orders.

A follow-up with 3,000 compilations per sample measured `series` at
20,493 → 23,904 ns on x86-64, 25,185 → 24,102 on AArch64 and
30,927 → 35,941 on RV64. The x86-64 and RV64 increases warrant profiling.

## Redundant copies and reloads

For [#21](https://github.com/ardax-corp/armature/issues/21), run
`scripts/check-adapter.sh` (now [suspended](../adapters/README.md)) and `scripts/bench-graphs.sh --check --samples 1 --nodes 5000`
from the same checkout, then `python3 -B benchmarks/copies.py`. The audit
checks its counters against small instruction sequences before scanning
19 benchmarks in both orders and 12 Coil adapter functions per target.

The table shows static counts at 1d35f25. Parentheses give the ordered
count where it differs. A redundant copy writes a value already present
in the destination. A reload with another copy available can potentially
use a register move. No measured reload already had its value in the
destination.

| Target | Corpus | Copies | Redundant | Stack loads | Available in another register |
| --- | --- | ---: | ---: | ---: | ---: |
| x86-64 | graphs | 332 (322) | 1 | 150 | 20 |
| AArch64 | graphs | 350 (340) | 0 | 110 | 8 |
| RV64 | graphs | 352 (341) | 0 | 131 | 15 |
| x86-64 | adapter | 87 | 1 | 0 | 0 |
| AArch64 | adapter | 27 | 0 | 0 | 0 |
| RV64 | adapter | 41 | 0 | 0 | 0 |

These are lower bounds for full-width register copies and aligned
stack-pointer-relative loads. The audit forgets identities at branch
targets, control transfers, stack pointer changes and narrow writes.
It ignores implicit stack traffic and does not infer arithmetic equality.
The two x86-64 round trips in `call_loop` and `choose` do not justify
maintaining register contents throughout emission.

Repeated spilled arguments in `calls` account for 34 of the 43 available
reloads in input order. Once the parallel copy scheduler fills a register,
no pending move can overwrite it. It redirects other reads of the same
slot to that register, including earlier destinations still waiting for
their previous values to be consumed. This uses the existing pending
list and applies only to transfers with register destinations. No extra
pass or branch fixup is needed.

| Target | calls bytes | Stack accesses | Median compilation ns/function |
| --- | ---: | ---: | ---: |
| x86-64 | 838 → 803 | 58 → 42 | 54274 → 60873 |
| AArch64 | 1168 → 1168 | 101 → 94 | 61142 → 64989 |
| RV64 | 1104 → 1104 | 93 → 82 | 72459 → 77280 |

These are seven alternating release samples of 600 compilations on the
same shared host as the call argument measurements. Compilation medians
rose on all targets. The tradeoff is a scan of pending register moves
on each scheduled reload. The other 18 benchmarks kept their byte and
stack counts. Four, one and four reload opportunities respectively
remain in the pressure and delayed-input cases.

## Carry chains

[Issue #29](https://github.com/ardax-corp/armature/issues/29) calls for
arithmetic on arrays of limbs. The [builder API](typed.md#limb-arithmetic)
expresses a step as two arithmetic operations, two unsigned comparisons,
an extension and an OR. That keeps carry IDs available to ordinary
optimizations and makes the sequence portable.

In integer functions the x86-64 and AArch64 emitters recognize this
sequence after allocation. They check the operation, operand IDs,
register availability and last uses before skipping any intermediate
result. A candidate triggers one lazy last-use analysis per function.
Only I64 loads and stores can intervene between steps. Their addressing
sequences and spill moves preserve the flags. AArch64 subtraction
propagates the inverse of borrow through C, so only the final CSET
needs to invert the condition. Graph and mixed-scalar emission retain
the portable expansion because an emission range alone does not identify
all escaping values.

The following counts include loads, stores, the final flag result and
return for in-place operations on two four-word arrays. The starting
point is commit `7d7811c`, which already reused adjacent wrap checks.
Run `scripts/check-encodings.sh` to exercise these functions (operation 40,
four limbs, no input bit in `testing/limbs_check.py`). The disassembly
checks require three carry instructions and a single flag extraction
on the two targets with condition flags.

| Target | Add instructions | Add bytes | Subtract instructions | Subtract bytes |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 48 → 21 | 166 → 73 | 48 → 26 | 166 → 88 |
| AArch64 | 34 → 19 | 136 → 76 | 34 → 19 | 136 → 76 |
| RV64 | 37 → 37 | 148 → 148 | 37 → 37 | 148 → 148 |

The [array example](typed.md#arithmetic-on-limb-arrays) uses a separate
`mul_step(a, b, dst, carry)` for the inner product. Both additions widen
one I64 operand to I128. When the high word of that operand is a literal
zero the final carry can use an immediate zero on x86-64 or XZR on
AArch64. This also applies to subtraction. The following counts include
the return and exclude alignment padding. Both columns use the same
example, first with the emitter at `53224d6`, then with this change.

| Target | Instructions | Bytes |
| --- | ---: | ---: |
| x86-64 | 23 → 15 | 73 → 45 |
| AArch64 | 15 → 9 | 60 → 36 |
| RV64 | 17 → 17 | 68 → 68 |

Run `scripts/check-link.sh` after `scripts/test.sh --cross` with Clang,
LLD, Unicorn and Capstone installed. The linked tests report instruction
counts, check that x86-64 uses one MUL and two ADCs without SETB or CMP,
and compare whole array operations with Python integers.


## Full-width I128 multiplication

The [wide integer expansion](../src/armature/wide.coil) computes
`MulHighU` using four unsigned 64-bit products. Starting with the high
word of the low-by-low product, add it to the first cross product and
pass the low word of that sum to the second cross product. Each sum
fits in 128 bits because (2⁶⁴−1)² + (2⁶⁴−1) is less than 2¹²⁸.
Add the upper words of both sums to the high-by-high product with
carry propagation. Keeping the two carries separate matters for
inputs such as (2⁶⁵−1)².

For `MulHighS`, each negative input contributes a subtraction of the
other input from the unsigned high half. The term for two negative
inputs starts at bit 256 and drops out. A mask from each sign bit
selects the subtrahend. All targets receive ordinary I64 operations.

An adjacent `Mul` followed by a high product of the same two IDs in
either order shares the expansion. The first multiplication also emits
its low word and the final cross sum supplies word one. This includes
the [checked multiply helper](typed.md#checked-arithmetic).
The following function sizes in bytes include two loads, one store of
the wrapped result and the returned overflow flag. Compare separate
and shared expansion using cases 32 and 33 of operation 43 in
[`testing/limbs_check.py`](../testing/limbs_check.py).

| Target | Unsigned separate | Unsigned shared | Signed separate | Signed shared |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 338 | 187 | 582 | 472 |
| AArch64 | 168 | 148 | 216 | 196 |
| RV64 | 184 | 164 | 264 | 244 |

Run `scripts/check-encodings.sh` to compare emitted results with Python
integers, including values around the 64-bit and 128-bit boundaries.

## Rounding I128 to floating point

The [wide integer expansion](../src/armature/wide_bits.coil) lowers
`ToF32` and `ToF64` to an I64 conversion at the requested precision and
a multiplication by an exact power of two. Both operations use existing
scalar IR, so new targets can reuse the expansion.

For unsigned input, let `k` be the bit length of the upper word. For
signed input, use the bit length of bits 63 through 126 XORed with the
replicated sign bit. In either case `k` is the minimum right shift that
makes the input fit the corresponding 64-bit type. A zero shift keeps the
low word intact. Otherwise, take the shifted word and set its low bit if
any discarded bit was one. This is rounding to odd. It preserves whether
the input was exactly halfway between two representable floats or on
either side. Even a signed result retains more than the 53 bits of
precision and two guard positions needed for binary64.

Convert that word at the final precision and multiply by 2ᵏ, constructed
from exponent bits. Scaling only changes the exponent except at the F32
overflow boundary. The original sign is present during rounding, including
for the smallest signed I128. The tests use round-to-nearest, ties-to-even.

The [encoding fixture](../testing/encode.coil) takes two I64 words
and returns one float. Operation 49 generated these sizes in bytes,
including the return. Run `scripts/check-encodings.sh` for bit comparisons
against the independent [integer reference](../testing/floating_check.py).

| Target | Unsigned to F32 | Signed to F32 | Unsigned to F64 | Signed to F64 |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 172 | 165 | 172 | 165 |
| AArch64 | 104 | 124 | 104 | 124 |
| RV64 | 124 | 144 | 120 | 140 |

## Saturating floating point to I128

The [wide expansion](../src/armature/wide_bits.coil) reinterprets F32 or
F64 as integer bits. For signed results it clears the sign for the range
check. For unsigned results it retains the sign so negatives sort above
positive infinity. Subtracting the encoding of one and comparing unsigned
against the span from one to infinity rejects NaNs and magnitudes below
one in the same check. Rejected inputs produce zero.

For finite magnitudes in range, place the implicit leading bit at bit
127 and shift right by 127 minus the unbiased exponent. Discarding the
fractional bits truncates toward zero. Signed negative results use a
two-word negation. A separate exponent check selects the appropriate
endpoint for overflow, including infinity and the exact signed minimum.
Masked shift counts outside the valid range cannot affect the result.

The [encoding fixture](../testing/encode.coil) for operation 50 takes a
destination pointer and raw bits in integer registers, stores 16 bytes
and returns the pointer. These sizes in bytes include the wrapper.

| Target | F32 to unsigned | F32 to signed | F64 to unsigned | F64 to signed |
| --- | ---: | ---: | ---: | ---: |
| x86-64 | 254 | 428 | 266 | 447 |
| AArch64 | 176 | 256 | 172 | 252 |
| RV64 | 188 | 280 | 184 | 280 |

## Vector value lowering

The six [vector widths](vectors.md#vector-values) use plain enum tags.
A pure `Node::Map` keeps a kernel and its input IDs intact through
verification, dead-value elimination, SSA localization and graph rewrites.
Use `variable_inputs` to visit its operands. Only calls and buffer
kernels among those variable-arity nodes have observable effects.

Targets can implement vector allocation directly or use the existing
[wide expansion](../src/armature/wide.coil) before register allocation.
`has_wide` covers both I128 and vector values. After expansion, reverify
the function or graph and run ordinary [kernel selection](vectors.md#optimization-and-new-targets).
The portable route carries low and high I64 words through edges and
across calls. Reinterpretation only remaps IDs. The input snapshot
survives later writes even when a callback changes the source memory.

The [map lowering](../src/armature/vector_values.coil) uses three paths.

- Consecutive input loads followed by a map and a store can become
  one buffer kernel. A last-reference check includes dead instructions
  and terminator arguments. This avoids extending a load past an
  intervening write or discarding a later use. The four-lane I32
  subtraction example emits the same bytes as the buffer form on
  all three baseline Linux targets.
- For whole-word operations the legalizer shares the I128 builder's
  step selection. It reuses the two input IDs, rewires whole-half
  permutations and emits I64 operations without joining the result.
  Narrow arithmetic still needs a packed kernel to isolate lane carries.
- Otherwise each live kernel input gets a private 16-byte slot. The
  first live input doubles as output. The result is read into two
  independent words before the next map reuses the slots. Per block,
  storage scales with peak live input count across maps. Distinct
  blocks can still reserve separate slots in the function frame.
  A kernel that returns an input directly needs no private slots.

This is a portable starting point. Keeping vectors directly in native
registers across separate maps remains open optimization work.

### Vector widths in a physical signature

`Convention.vectors` tells legalization how a vector
[argument or result](vectors.md#vectors-in-ordinary-signatures) crosses a
call. A new convention can start with `VectorRule::Unsupported`, which
returns an error for any such signature.

- `VectorRule::Words` expands a vector into the same two I64 values as
  I128. The normal argument planner pads and splits them. No vector width
  remains after legalization.
- `VectorRule::Registers` keeps the vector width in the entry parameters,
  the call prototype and the result, so `Convention.classify` assigns one
  FP register or one 16-byte stack slot. Inside the body a vector is
  still two I64 values. Two `Node::Word` nodes split each incoming
  vector or call result, and `Node::Reinterpret` of a `Node::Words` pair
  rebuilds one in front of a call, a return or an edge to the entry block.
- `VectorRule::References` turns each vector parameter into an I64 address
  and keeps the width of the result. A call stores the two words into a
  16-byte slot of the caller and passes its address. Calls in one block
  share these slots, because nothing reads them after the call. The two
  edges of a branch to the entry block store before the branch, so they use
  separate slots. The first nodes of the entry block load both words.

These rules are independent of I128. A target that has a vector rule but
passes no I128 by value selects `PairRule::Unsupported`.

A whole vector therefore only lives next to a call boundary. It uses the
home of an `I64Pair`: the low word in an integer register and the high
word in a floating register, each with its own spill slot. The prologue
can leave the high word in the argument register. The low word has no
fixed integer register, so the allocator picks a free one that no live
argument occupies. A register target must also provide the `vector_high`
hook described below.

An outgoing call stores stack arguments first. If a vector goes to a
register, the emitter then moves all FP arguments, inserts the low words
while the integer sources are intact and shuffles the integer arguments
last. Calls without vectors keep the original order.

### Vector calls with a shared SIMD register bank

Use a [call plan](vectors.md#calling-a-c-function-pointer-with-vectors)
to check the logical prototype before lowering. `Node::PackedCall` is
the physical indirect call for targets with a vector result register.
`Node::PackedCallAt` records the instruction offset after any pointer
reload. Debug rows and unwind ranges therefore start at the same byte.
`Node::PackedDirect` carries a symbol and the logical prototype alongside
the same physical operands. The verifier checks the word count and scalar
types. The object writer stages the logical prototype with the other
named calls, preserving lane shapes across definitions. The target's
ordinary direct-call hook emits the relocation and records the site.
A pair of I64 IDs, low word first, denotes one vector. Each F32 or F64
consumes one position. The result uses `I64Pair` internally and arrives
in a single SIMD register.
Returning it as an ordinary two-word record requires unpacking it first.

The mixed allocator reserves the outgoing area below the caller saves.
On System V x86-64 and Arm64, the first eight parameters occupy SIMD
registers. For later parameters it aligns each vector to 16 bytes and uses
`Convention.stack_end` for scalar arguments. It rounds the end up to a
whole word before saving live FP registers. Stack stores run first, so
repeated inputs can feed both register and stack arguments without a
temporary copy. The allocator then schedules scalar FP moves before
filling the remaining positions from integer words, since a scalar
source can occupy a vector destination.

For `ArgumentStack::Positional` (Windows x64), the integer and floating
banks must have the same number of argument registers. Reserve one
eight-byte slot per position, including home slots for all register
positions. Round that space up to 16 bytes and append one private copy
per vector argument. Store the words and capture the call target before
assigning pointers, since an argument register can hold either source.
Struct lowering skips both packed call forms when the enclosing function
returns a struct through a hidden destination.

A target opting in supplies its argument registers in `abi.floats`
and a `FloatTarget.vector_high` hook. With `(code, dst, src, true)`, insert
the low 64 bits of `src` into the high half of `dst`, preserving its low
half. With `false`, copy the high half of `src` to the low half of `dst`.
Leave the hook as `None`
for incompatible conventions. The planner uses ordinary I128 calls on
LP64D. On x86-64 and Arm64 it retains the adapter for signatures
exceeding the allocator's 256 operand slots.
