# Armature backend handoff

For agents continuing the standalone backend. Baseline [8de9400](https://github.com/ardax-corp/armature/tree/8de9400).
This is a work plan and a map of existing evidence. The linked API guides
define current behavior. Compiler integration, bootstrap and migration are
outside this handoff. [Typed input from C](handoff.md) is the separate
embedding protocol.

**Start here.** If you have no assigned component, take the first correctness
task below. If you have access to a native Mac or Windows machine, prioritize
the platform tests. Check the current tree and [open issues](https://github.com/ardax-corp/armature/issues)
before choosing a change. Several open proposals already have working code.

- [Design direction](#design-direction)
- [Follow a function through the backend](#follow-a-function-through-the-backend)
- [Target coverage](#target-coverage)
- [Remaining work in suggested order](#remaining-work-in-suggested-order)
- [Research issue index](#research-issue-index)
- [Verification and handoff](#verification-and-handoff)

## Design direction

Armature should let a language implementation, JIT or standalone code
generator describe a computation once and emit small, fast native code
for an explicit destination. Keep the implementation in Coil. A new
client should be able to start with [one function](../examples/typed.coil)
without adopting a particular frontend, object model or runtime.

- **Correctness first.** Define observable results, effects, failure modes
  and ABI rules before optimizing. Use the IR contract and platform ABI
  as references. Other compilers are useful independent test partners.
- **Fast compilation with bounded memory.** Keep a cheap path for small
  functions. Charge analysis to the passes that use it. Measure peak
  memory on large graphs and parallel builds. Bound temporary storage
  and avoid copying whole graphs for a local change without evidence.
- **Small, fast programs.** Measure executable bytes, stack use, spills,
  heap traffic where relevant and execution time separately. A smaller
  instruction count alone cannot establish a win.
- **Reusable interfaces.** Express operations, layout, calls and effects in
  terms another client can supply. Keep language policy and runtime symbol
  choices with the client. Give unsupported combinations a clear error or
  an explicitly selected fallback.
- **Cross-compilation by construction.** Destination ISA, features, ABI,
  object format and image page size are inputs. Host detection belongs
  at local execution boundaries. Never silently enable a host extension
  in an object for another machine.

## Follow a function through the backend

All source names below are relative to [src/armature](../src/armature).
For new clients start with typed IR. The postfix API covers a smaller surface.

| Stage | Where to work | Contract to preserve |
| --- | --- | --- |
| Build and verify | [Functions](typed.md), [graphs](blocks.md), `ir.coil`, `graph.coil`, `ssa.coil` | Check widths, uses, signatures and edge arguments. Block arguments are assigned simultaneously. Reject malformed input before emission. |
| Transform | [Pipeline](pipeline.md), `passes.coil`, `fold.coil`, `graph_forward.coil`, `dead_stores.coil`, `inlining.coil` | Function and graph passes have separate orderings. Preserve observable memory, traps, call effects and source places. Compare with passes disabled. |
| Lower calls and memory | [Calls](calls.md), [memory](memory.md), `convention.coil`, `records.coil`, `addressing.coil`, `cleanup_plan.coil` | Derive argument and result locations from the destination ABI. Preserve storage lifetime, extension rules and stack alignment. |
| Allocate and encode | `scalar_graph.coil`, `registers.coil`, `loop_homes.coil`, `preserve.coil`, `copy.coil`, `machine.coil`, `x64.coil`, `a64.coil`, `rv64.coil` | Check simultaneous copies, scratch registers, spills, saved registers and branch reach. Record frame changes and final code offsets. |
| Assemble and reuse | [Modules](modules.md), [cache](cache.md), `compiled.coil`, `parallel.coil`, `elf.coil`, `macho.coil`, `coff.coil` | Keep symbol references relocatable. Install worker results deterministically. Keep target, features and unwind settings consistent. |
| Link and execute | [Images](images.md), [JIT](jit.md), `image_fixups.coil`, `jit_frames.coil`, `jit_debug.coil`, `pc_map.coil` | Validate imports and ranges, publish permissions and register frames before exposing entries. Retire registrations before freeing storage. |

For a new target, start with [Adding a native target](targets.md).
`Backend` and `GraphBackend` accept verified inputs. The lower-level
`GraphCompiler` path for sharing integer allocation and traversal is
experimental. Keep target-specific encodings behind the target interface.
Test a new writer independently of the instruction emitter.

## Target coverage

A Linux x86-64 build can emit all six object profiles without a target SDK.
Record emission, linking, execution, debugger and unwinder results separately.
An object that parses successfully proves only the first step.

| Destination | Existing path | High-value checks |
| --- | --- | --- |
| Linux x86-64 System V | ELF64, SSE2, opt-in POPCNT, LZCNT, BMI1 and BMI2, Linux JIT | Mixed register banks, variadic calls, DWARF and live GDB registrations |
| Linux AArch64 AAPCS64 | ELF64, NEON, opt-in LSE helpers, Linux JIT | Indirect results, instruction cache synchronization |
| Linux [RV64 LP64D](riscv64.md) | ELF64, opt-in Zba, Zbb, A and V paths | I32 sign extension even for unsigned ABI values, floating argument exhaustion, baseline execution without extensions |
| macOS Intel and Apple Silicon | Two Mach-O ABIs, native loaders, compact unwind and DWARF | Exercise each ABI separately, especially variadics, unwind fallback, debugger visibility and executable memory policy |
| Windows x64, experimental | COFF, opt-in POPCNT, LZCNT, BMI1 and BMI2, CodeView, termination handlers, native loader | Shadow space, positional arguments, stack probes, nonvolatile saves, PDB inspection and native stack walks. Ordinary signatures reject I128 |

## Remaining work in suggested order

The priorities below are recommendations. **Gap** marks a documented limit.
**Audit** means reproduce the behavior first and add coverage where missing.
**Extension** is a design choice that needs a client or a measured benefit.
Each numbered item can be owned independently unless it names a dependency.

### 1. Establish a correctness baseline

**Covered.** [Two harnesses](differential.md) compare compiled graphs with
Python interpreters on all three Linux ISAs, Windows x64 and both macOS
targets, with passes off and on. Run both after any change to IR, passes, allocation or encoding.

| Harness | Covers |
| --- | --- |
| `scripts/differential.sh` | Integer graphs, ordered stores, call pressure, spills and [symbolic allocation checks](differential.md#symbolic-allocation-checks) |
| `scripts/check-matrix.sh` | [Mixed types](differential.md#mixed-types-traps-and-rounding) including I128 and Bool, checked arithmetic that joins or traps, carry and borrow chains, conversions, four rounding modes, switches, unreachable blocks, slots, two-field structs, vectors by value, structs returned through a buffer, variadic calls, inlining and vectorization. The [allocation checker](differential.md#symbolic-allocation-checks) follows both register files |

A [nightly run](fuzzing.md) of every random generator on new seeds opens an
issue for each kind of failure.

The [limit checks](differential.md#representable-limits) cover branch reach
and frame sizes just inside and outside each encodable range, with the
source, call and unwind positions around branches that grow.

**Audit.** Extend the matrix where evidence is missing.

- Follow the [floating-point rules for passes](floating.md#what-a-pass-may-change).
  Any relaxation needs an explicit request in the IR.
- For every new operation cover verification, use enumeration, remapping,
  folding, legality of deletion, lowering, cache identity, source locations
  and negative tests. Add it to the matrix generator and interpreter. Document
  the supported input surfaces.

### 2. Finish ABI and cross-target coverage

**Audit.** Build small C callers and callees from the platform toolchain.
Test both directions through direct and indirect calls. Start with a mixed
F32, F64, integer and record signature that exhausts one register bank.
Add stack arguments, hidden result buffers, nested callbacks and variadic
promotions. Compare field values, alignment and preserved registers.
Repeat on native Windows and both macOS ABIs. Record exact unsupported
record layouts and exercise rejection before expanding classification.

**Gap.** [Ordinary signatures accept vectors](vectors.md#vectors-in-ordinary-signatures)
on all six ABIs. Structs that contain a vector and vectors in variadic
calls are still rejected.

**Covered.** [Tail calls](blocks.md#tail-calls) replace the frame of their
function on every target. `check-graph-runtime.sh tail_calls --cross` runs
them against C, and the matrix checks the unwind data of their epilogues.
**Gaps.** Arguments that Windows x64 passes as the address of a copy need an
ordinary call. The typed C profile has no record for a tail call yet.

**Covered.** The [object checks](differential.md#representable-limits) link
all three formats with local, external, read-only and writable symbols at the
addend, count and ELF call limits. They also compare RV64 instructions with
declared features. Run them after changing a writer or adding an extension.

**Gaps.** No test reaches the 2 GiB text and 4 GiB file limits of Mach-O and
COFF, because the output would be as large as the limit. RV64 functions stop
at the 1 MiB reach of `JAL`. Add a longer jump only when a client needs one.

### 3. Make runtime boundaries explicit

[Every exit of an owner](modules.md#check-every-exit-of-an-owner) is covered
on the three Linux targets for objects and JIT images, as are the
[atomic helpers](memory.md#atomic-word-operations) under contention.
[Random programs](handoff.md#handle-cleanup-on-unwind-122) cover the typed
C profile with retained owners, borrowed views and transfers. Its API takes
no callback, so rejected input cannot call the host.
Keep object layout, allocation and collector policy in the embedding runtime.

**Gap.** The [live-word guarantee](calls.md#finding-live-values-during-a-call)
covers live nonconstant I64 words at synchronous calls on the documented
targets. Scan both stack slots and saved registers. Dead words can remain.
An interior pointer alone does not keep its owner live. There is no
precise root list, moving-GC update protocol or arbitrary-PC guarantee.

**Extension.** If a client requires precise collection, agree on root
annotations, base/derived pairs, safepoint PCs and register recovery first.
Then carry them through optimization and allocation, serialize maps for
objects and images and test with a mock relocating collector. Do not
infer roots from integer width.

### 4. Complete debugger, unwind and exception coverage

On Linux GDB [follows one source value](modules.md#follow-one-value-to-every-instruction)
through folding, inlining, a spill, a call and a join on all three targets.
LLDB does the same on both macOS architectures and Linux x86-64, in objects
and JIT images. DbgHelp does it on Windows x64.

**Audit.** Inspect actual breakpoints, parameters, moving locals,
unavailable values, inline frames and line stepping. Check prologues,
epilogues and multiple exits.

**Covered.** [Cleanup landing pads](modules.md#release-a-resource-during-linux-unwinding)
on Linux and macOS and [termination handlers](modules.md#release-owners-on-windows)
on Windows release explicit owners, in objects and JIT images.

**Audit.** For every new kind of protected call, throw through
direct and indirect calls with stack arguments, local owners and buffered
results. Verify cleanup order, exactly-once release and propagation to the
original catcher. A normal return must skip the exception path. Test
explicit traps, runtime error returns, debugger walks and system exception
cleanup independently.

### 5. Harden image loading and JIT lifetimes

The Linux and Windows loaders have tests for two copies, failed loads,
retried removal and repeated use. The JIT guide states
[who synchronizes entry, execution and close](jit.md#synchronize-entry-execution-and-close).

The macOS loader runs [under the hardened runtime](jit.md#sign-for-the-hardened-runtime)
and registers images with [LLDB](jit.md#debug-in-lldb). Windows offers
[no registration for a debugger](jit.md#debug-generated-code-on-windows),
only names inside the process.

**Audit.** For a new platform, start with a fixture that loads two copies
of the same symbol at different addresses, invokes each, unloads one and
looks up the other. Verify page permissions, cache synchronization, unwind
visibility and deregistration. Use the existing [observer API](jit.md)
and the Linux tests as lifecycle references.

**Limits.** [Flat images](images.md#relocations-and-limits) require trusted
artifacts, built-in relocation encodings and a padded size below 2 GiB.
Branch reach can impose a smaller bound. Keep range errors tested.
Add branch islands or custom fixups only with a concrete need and tests
for rebinding, overflow, executable permissions and frame coverage.

### 6. Extend SIMD and target feature selection

**Covered.** [Counted loops](counted-loops.md) with indices, bounds
checks, narrow elements, several results, totals, minima and maxima.
[Search loops](search-loops.md) in one or two arrays and copies up to a
value, without a promise about the memory behind the match. Overflow checks
of elements, indices and totals of smaller elements.

**Extensions.** These shapes still run scalar.

- Loops that stop on data and keep a total. This includes a total with an
  overflow check whose elements have its own size. Expect little from that
  one on SSE2: testing and adding two I64 lanes takes about as long as the
  two scalar additions with their checks.
- Floating-point `Select`, and addresses that move backwards or skip
  elements.
- Chains of vector operations in a function that takes or returns vectors.
  Each vector lives in two I64 registers between operations, so each
  operation builds its inputs in a stack slot first. Every further F32x4
  addition in a chain takes 11 instructions on x86-64 and AArch64, where
  one would do. Keep such values in one vector register inside a block.
- Shifts of 32- and 64-bit lanes by a count that is known only at run time,
  on x86-64. SSE2 can shift all lanes by a count from a register, but
  kernels describe only literal counts or a count per lane.

Select one missed loop shape from a measured workload. Prove dependencies
and memory bounds, then compare scalar and packed output for zero length, partial vectors,
unaligned data where legal, exact aliasing and both overlap directions.
Test lane masks, NaNs, signed zeros and register pressure. Keep reduction
order when required by scalar semantics. The suspended Coil adapter has
[loop checks that could be rewritten](../adapters/README.md#what-is-worth-reusing-later)
against plain graphs, such as stopping before a failing element.

[Optional scalar instructions](cpu-features.md) are available on all six
targets. Give any further
feature the same flag, fallback, forced-mode error, cache identity and load
check, and add it to `scripts/check-cpu-features.sh`.

### 7. Reduce compilation cost and generated program footprint

**Audit before tuning.** Run `scripts/bench-costs.sh` on the same host
before and after a change. The [cost baseline](costs.md) covers each stage,
each graph pass on and off, memory, code size, stack traffic and run time
for fifteen workloads, and `scripts/bench-compare.sh`
[compares them](costs.md#compare-with-other-compilers) with Cranelift, GCC
and Clang. The [largest gaps](costs.md#largest-gaps) come from 62
[kernels](kernels.md). Then consult the [design measurements](design.md),
[parameter coalescing](coalesce-params.md), [small moves](small-moves.md)
and [precision costs](precision.md).

- Investigate loop homes, reuse of freed volatile registers, leaf saved
  registers and rematerialization. Include save/restore cost and unwind
  bytes. Check allocation symbolically after changes.
- [Split live ranges](design.md#split-live-ranges) where the emitter still
  keeps the first plan: functions with value markers, straight-line
  functions that return aggregates in floating registers, and vectors kept
  as two words.
- Two-word results used outside the block of their call still move
  [through fixed register banks](design.md#two-word-results).
- Inspect immediates, indexed addresses, comparison branches, fallthrough,
  jump sizing and redundant copies in final bytes. Retain a cleanup pass
  only when its effect pays for the scan. Verify every affected PC table.
- Follow up on the [open observations](costs.md#where-to-look-next) in the
  baseline. Choices inside the emitter, such as immediates and loop
  registers, still need switches before their cost can be isolated.
- When output changes, follow the [cache revision rules](cache.md#what-invalidates-an-entry).
  Extend `tests/cache_stress.coil` when a new input reaches the cache key.

### 8. Keep the public backend usable

**Keep.** The [example clients](clients.md) build outside the checkout in CI
and cover a typed function, a graph, a multi-function object and loaded
code. Extend them with each public interface that changes. When a minor
version of the C input profile is added, add its header to
`tests/typed_versions.c`, which also tests newer, unknown and malformed
input. The [Coil adapter](../adapters/README.md) is suspended and sets no
requirements for new work. Keep the embedding protocol, private cache format and debugging
metadata independently versioned.

**Optional research.** The [compute shader proposal](design.md#compute-shaders)
is separate from native readiness. The [first experiment](spirv.md) compiles
integer, float and vector kernels and compares them with native code on a
software Vulkan driver. Workgroups can share memory. The
tests have also passed on one GPU.

## Research issue index

The baseline had 47 open issues. This index covers the 46 with backend
scope, including the reusable portions of runtime proposals. Treat each
as research context. Check the original acceptance criteria against the
current tests before implementing anything or recommending closure.

| Area | Issues and evidence to revisit |
| --- | --- |
| Correctness and cost | [#1](https://github.com/ardax-corp/armature/issues/1) graph benchmarks, [#2](https://github.com/ardax-corp/armature/issues/2) differential cases, [#3](https://github.com/ardax-corp/armature/issues/3) symbolic allocation, [#4](https://github.com/ardax-corp/armature/issues/4) independent decoding, [#19](https://github.com/ardax-corp/armature/issues/19) stack and size budgets, [#43](https://github.com/ardax-corp/armature/issues/43) per-function cost |
| Graphs and allocation | [#5](https://github.com/ardax-corp/armature/issues/5) value IDs, [#6](https://github.com/ardax-corp/armature/issues/6) loop and range analysis, [#7](https://github.com/ardax-corp/armature/issues/7) wide edges, [#8](https://github.com/ardax-corp/armature/issues/8) spill choice, [#9](https://github.com/ardax-corp/armature/issues/9) rematerialization, [#20](https://github.com/ardax-corp/armature/issues/20) next use, [#35](https://github.com/ardax-corp/armature/issues/35) loop homes, [#36](https://github.com/ardax-corp/armature/issues/36) leaf saves, [#46](https://github.com/ardax-corp/armature/issues/46) volatile reuse |
| Code quality | [#10](https://github.com/ardax-corp/armature/issues/10) constants, [#11](https://github.com/ardax-corp/armature/issues/11) immediates, [#12](https://github.com/ardax-corp/armature/issues/12) comparison branches, [#13](https://github.com/ardax-corp/armature/issues/13) fallthrough, [#17](https://github.com/ardax-corp/armature/issues/17) offsets, [#21](https://github.com/ardax-corp/armature/issues/21) redundant moves, [#39](https://github.com/ardax-corp/armature/issues/39) scaled indices, [#44](https://github.com/ardax-corp/armature/issues/44) short jumps, [#45](https://github.com/ardax-corp/armature/issues/45) floating copies |
| Calls and frames | [#14](https://github.com/ardax-corp/armature/issues/14) argument moves, [#15](https://github.com/ardax-corp/armature/issues/15) saved registers, [#16](https://github.com/ardax-corp/armature/issues/16) linkage, [#18](https://github.com/ardax-corp/armature/issues/18) live words, [#41](https://github.com/ardax-corp/armature/issues/41) large frames, [#42](https://github.com/ardax-corp/armature/issues/42) variadics |
| RV64 | [#23](https://github.com/ardax-corp/armature/issues/23) target boundaries, [#24](https://github.com/ardax-corp/armature/issues/24) ELF flags, [#25](https://github.com/ardax-corp/armature/issues/25) straight-line code, [#26](https://github.com/ardax-corp/armature/issues/26) graphs and spills, [#27](https://github.com/ardax-corp/armature/issues/27) C calls |
| Scalar and runtime | [#28](https://github.com/ardax-corp/armature/issues/28) traps, [#29](https://github.com/ardax-corp/armature/issues/29) wide arithmetic, [#31](https://github.com/ardax-corp/armature/issues/31) F32 and aggregate representation, [#32](https://github.com/ardax-corp/armature/issues/32) ownership costs, [#37](https://github.com/ardax-corp/armature/issues/37) overflow, [#38](https://github.com/ardax-corp/armature/issues/38) select |
| Throughput and tools | [#33](https://github.com/ardax-corp/armature/issues/33) parallel modules, [#34](https://github.com/ardax-corp/armature/issues/34) reuse, [#47](https://github.com/ardax-corp/armature/issues/47) DWARF and source places |
| Data parallelism | [#40](https://github.com/ardax-corp/armature/issues/40) lane masks, [#22](https://github.com/ardax-corp/armature/issues/22) optional SPIR-V research |

## Verification and handoff

Follow [local setup](../README.md#run-locally) for the toolkit and pinned
stdlib. Run from the repository root. Start with the narrowest reproducer.
For Linux use the [CI workflow](../.github/workflows/ci.yml) for exact
dependencies, cross compilers, QEMU, debugger and platform-specific jobs.
The [differential guide](differential.md) lists Python dependencies and
seed replay instructions.

The CI job `linux ok` passes when every Linux job of that workflow has
passed. Check it before a merge. It includes the Windows fixtures under
Wine, but not the native Windows and macOS jobs, which can wait for a
runner. The [SPIR-V workflow](../.github/workflows/spirv.yml) reports
separately.

```sh
export PATH="$PWD/.tools:$PATH"
scripts/check-docs.sh
scripts/test.sh --cross
scripts/differential.sh --seed 0 --count 48
scripts/check-matrix.sh --seed 0 --count 200
scripts/check-encodings.sh
```

Select additional checks by component. These commands have different
host and toolchain prerequisites.

| Change | Representative checks under `scripts/` |
| --- | --- |
| Branches, frames and object writers | `check-branch-limits.sh`, `check-frame-limits.sh --cross`, `check-object-limits.sh`, `check-static-link.sh --cross` |
| ABI, SIMD and RV64 | `check-variadic.sh --cross`, `check-graph-runtime.sh tail_calls --cross`, `check-vector-abi.sh --cross`, `check-graph-runtime.sh vector_counted --cross`, `check-rvv.sh` |
| Source locations and cleanup | `check-debug-locals.sh`, `check-debug-inline.sh --cross`, `check-value-trace.sh --cross`, `check-cleanup-unwind.sh --cross`, `check-vector-cleanup.sh --cross`, `check-owner-paths.sh --cross`, `check-typed-owners.sh --cross` |
| Images and JIT | `check-image.sh --cross`, `check-jit-image.sh --cross`, `check-jit-unwind.sh`, `check-jit-debug.sh`, `check-jit-lifetimes.sh` |
| Platform loaders and Windows exceptions | `check-macos-jit.sh`, `check-windows-jit.sh`, `export-windows-lifetimes.sh`, `check-windows-value-trace.sh`, `export-windows-cleanup.sh`, `check-wine.sh` after the scripts that write its fixtures |
| Reuse and worker jobs | `check-cache.sh`, `check-cache-files.sh`, `check-cache-stress.sh`, `check-parallel-image.sh --cross` |
| Compute shaders | `check-spirv.sh` |
| Cost regression smoke test | `bench-costs.sh --check`, `bench-graphs.sh --allocations --check --samples 1 --nodes 5000` |

**Working in parallel.** Assign separate owners to IR and tests, ABI and
allocation, platform metadata and loaders, or performance measurement.
Agree on shared IR fields, call layouts and frame events before splitting
dependent changes. Use separate worktrees for simultaneous builds since
scripts reuse paths under `target/`. Land a reproducer and contract first,
then lowering, then consumers and documentation.

**Before handing off**, record the commit, issue, target and features,
observed failure, smallest reproducer or seed, commands and results,
performance deltas, untested platforms and next dependency. Update the
relevant guide and move resolved gaps out of this plan. A feature is ready
for a specific profile when valid inputs execute correctly, unsupported
inputs fail predictably, affected metadata and cache paths agree and
the measured costs are understood. Keep the supported profile explicit.
