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
| Linux x86-64 System V | ELF64, SSE2, Linux JIT | Short and long branches, mixed register banks, variadic calls, DWARF and live GDB registrations |
| Linux AArch64 AAPCS64 | ELF64, NEON, Linux JIT | Branch reach, frame offsets, indirect results, instruction cache synchronization |
| Linux [RV64 LP64D](riscv64.md) | ELF64, opt-in Zba, A and V paths | I32 sign extension even for unsigned ABI values, ELF flags, floating argument exhaustion, far branches, baseline execution without extensions |
| macOS Intel and Apple Silicon | Two Mach-O ABIs, native loaders, compact unwind and DWARF | Exercise each ABI separately, especially variadics, unwind fallback, debugger visibility and executable memory policy |
| Windows x64, experimental | COFF, CodeView, dynamic function tables | Shadow space, positional arguments, stack probes, nonvolatile saves, PDB inspection and native stack walks |

## Remaining work in suggested order

The priorities below are recommendations. **Gap** marks a documented limit.
**Audit** means reproduce the behavior first and add coverage where missing.
**Extension** is a design choice that needs a client or a measured benefit.
Each numbered item can be owned independently unless it names a dependency.

### 1. Establish a correctness baseline

**Audit.** Start in [the differential harness](differential.md). Inventory
what the generator, interpreter, symbolic checker and native fixtures each
cover. Pick the first uncovered combination of a checked operation, a
high-pressure join and a call. Build a small deterministic graph with both
outcomes reachable. Check the returned value or trap site, memory effects
and preserved live values with passes off and on. Run on all three Linux
ISAs. If an emulator lacks the instruction, use a native or QEMU fixture
and record that distinction. Keep the failing seed and minimized IR.

Then extend the matrix where evidence is missing.

- Exercise Bool normalization, I32/I64/I128 boundaries, carry and borrow
  chains, variable shifts, signed division overflow, zero divisors,
  checked arithmetic and explicit traps. Keep wrapping, checked and
  trapping operations distinct. Use [typed semantics](typed.md) and
  `limbs.coil` before proposing additional arbitrary-precision primitives.
- Check [F32 and F64](floating.md) rounding, signed zero, NaNs, infinities,
  saturating conversions and precision changes against runtime execution.
  Test nondefault rounding modes, restore the caller's environment and
  document assumptions before allowing reassociation or folding.
- Stress critical edges, cycles in copies, many parameters, nested loops,
  switches, unreachable blocks, aliasing stores and calls that invalidate
  forwarded loads. Check frame and branch limits just inside and outside
  representable ranges. Validate emitted instructions independently.
- For every new operation cover verification, use enumeration, remapping,
  folding, legality of deletion, lowering, cache identity, source locations
  and negative tests. Document the supported input surfaces.

### 2. Finish ABI and cross-target coverage

**Audit.** Build small C callers and callees from the platform toolchain.
Test both directions through direct and indirect calls. Start with a mixed
F32, F64, integer and record signature that exhausts one register bank.
Add stack arguments, hidden result buffers, nested callbacks and variadic
promotions. Compare field values, alignment and preserved registers.
Repeat on native Windows and both macOS ABIs. Record exact unsupported
record layouts and exercise rejection before expanding classification.

**Gap.** [Vector kernels and callbacks](vectors.md) already have by-value
paths. Extend ordinary call signature classification to cover vector values.
First write down the per-ABI mapping, including Windows private copies and
RV64 LP64D conventions. Reuse existing call plans where possible. Require
C round trips, register overflow, a live vector across a call and matching
unwind records before advertising a new signature.

**Audit.** Keep ELF, Mach-O and COFF relocation tests for local, external,
read-only and writable symbols, multiple functions, addends and overflow.
For RV64 include all five research topics below. Check baseline objects
and extension-enabled objects separately. Exercise a large frame with
stack arguments and a far branch in the same graph.

### 3. Make runtime boundaries explicit

**Audit.** Use the [typed C profile](handoff.md) to test opaque handles,
borrowed views, retained owners, transfers, callbacks and failure exits.
Use a counting host to prove exactly one release for each acquired owner
on every applicable path. Cover early return, failed call, nested owners
and cleanup order. Check that rejected input invokes no user callback.
Compare object and JIT results. Keep object layout, allocation and
collector policy in the embedding runtime.

**Gap.** The [live-word guarantee](calls.md#finding-live-values-during-a-call)
covers live nonconstant I64 words at synchronous calls on the documented
targets. Scan both stack slots and saved registers. Dead words can remain.
An interior pointer alone does not keep its owner live. There is no
precise root list, moving-GC update protocol or arbitrary-PC guarantee.

**Extension.** If a client requires precise collection, agree on root
annotations, base/derived pairs, safepoint PCs and register recovery first.
Then carry them through optimization and allocation, serialize maps for
objects and images and test with a mock relocating collector. Do not
infer roots from integer width. Separately audit [atomic helpers](atomic-bits.md)
for alignment, ordering, returned old values and missing target features
with contended native tests.

### 4. Complete debugger, unwind and exception coverage

**Audit.** Track one source value through folding, inlining, a spill,
a call and a join. Use `places.coil`, `inline_debug.coil`, `local_range.coil`,
`dwarf.coil` and `codeview_locals.coil`. Validate final offsets after branch
sizing. Inspect actual breakpoints, parameters, moving locals, unavailable
values, inline frames and line stepping in the platform debugger. Compare
object and live-image PCs. Check prologues, epilogues and multiple exits
against `cfi.coil` and the platform frame writer.

**Gap.** [Linux cleanup landing pads](modules.md#release-a-resource-during-linux-unwinding)
already handle explicit owners. Extend protected calls to other ABIs one
platform at a time. First prove a native stack walk through the frame.
Then throw through direct and indirect calls with stack arguments, local
owners and buffered results. Verify cleanup order, exactly-once release
and propagation to the original catcher. A normal return must skip the
exception path. Test explicit traps, runtime error returns, debugger
walks and system exception cleanup independently.

### 5. Harden image loading and JIT lifetimes

**Gaps.** Add macOS hardened-runtime support and native debugger registration
for macOS and Windows. Start with a platform fixture that loads two copies
of the same symbol at different addresses, invokes each, unloads one and
looks up the other. Verify page permissions, cache synchronization, unwind
visibility and deregistration. Use the existing [observer API](jit.md)
and Linux GDB tests as lifecycle references.

**Audit.** Exercise unresolved imports, incompatible machine or page size,
failed registration, retryable removal, live entry/data borrows and
repeated load/close. Keep mappings alive while callbacks or frames can
refer to them. Test saved [PC maps](jit.md#recover-inlined-calls) after
unload. Document who synchronizes entry, execution and close before
expanding concurrent use.

**Limits.** [Flat images](images.md#relocations-and-limits) require trusted
artifacts, built-in relocation encodings and a padded size below 2 GiB.
Branch reach can impose a smaller bound. Keep range errors tested.
Add branch islands or custom fixups only with a concrete need and tests
for rebinding, overflow, executable permissions and frame coverage.

### 6. Extend SIMD and target feature selection

**Extensions.** Build on [vector values and automatic packing](vectors.md)
and [integer reductions](vector-reductions.md). Select one missed loop
shape from a measured workload. Prove dependencies and memory bounds,
then compare scalar and packed output for zero length, partial vectors,
unaligned data where legal, exact aliasing and both overlap directions.
Test lane masks, NaNs, signed zeros and register pressure. Keep reduction
order when required by scalar semantics. The suspended Coil adapter has
[loop checks that could be rewritten](../adapters/README.md#what-is-worth-reusing-later)
against plain graphs, including a single range test for a whole loop.

For each additional ISA feature specify a destination flag, baseline
fallback, forced-mode error, cache identity and runtime availability check.
Verify baseline code contains no optional instruction. Benchmark small
inputs including dispatch and tail costs before enabling automatic selection.

### 7. Reduce compilation cost and generated program footprint

**Audit before tuning.** Profile verification, passes, allocation, emission,
linking and cache lookup separately. Start with [design measurements](design.md),
[parameter coalescing](coalesce-params.md), [small moves](small-moves.md)
and [precision costs](precision.md). Reproduce the baseline on the same
host. Use tiny functions, large graphs, high register pressure, many
calls and repeated module builds. Measure both cold and warm runs.

- Investigate loop homes, reuse of freed volatile registers, leaf saved
  registers, next-use spilling and rematerialization. Include save/restore
  cost and unwind bytes. Check allocation symbolically after changes.
- Inspect immediates, indexed addresses, comparison branches, fallthrough,
  jump sizing and redundant copies in final bytes. Retain a cleanup pass
  only when its effect pays for the scan. Verify every affected PC table.
- Stress [parallel compilation](parallel-scalar.md) and [cache reuse](cache.md)
  under worker limits, misses, eviction, stale versions and partial failures.
  Compare serial, parallel, cold and warm bytes plus relocations and debug
  rows. Change one input at a time, including target features, symbols and
  unwind mode. Follow the cache revision rules when output changes.
  Only read executable artifacts from trusted writers.
- Track compile time, allocations, peak RSS, text and metadata sizes,
  stack traffic, maximum frame, execution time and runtime allocations.
  Report distributions, tool versions, CPU, options and workload sizes.
  Use deterministic size and stack checks in CI. A single CI timing
  sample is a smoke test.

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
is separate from native readiness. A first experiment would validate a
restricted integer buffer-fill kernel as SPIR-V, execute it on a software
Vulkan implementation and compare against a scalar reference. Reject
unsupported control flow and calls explicitly.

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

```sh
export PATH="$PWD/.tools:$PATH"
scripts/check-docs.sh
scripts/test.sh --cross
scripts/differential.sh --seed 0 --count 48
scripts/check-encodings.sh
```

Select additional checks by component. These commands have different
host and toolchain prerequisites.

| Change | Representative checks under `scripts/` |
| --- | --- |
| ABI, SIMD and RV64 | `check-variadic.sh --cross`, `check-vector-abi.sh --cross`, `check-rvv.sh` |
| Source locations and cleanup | `check-debug-locals.sh`, `check-debug-inline.sh --cross`, `check-cleanup-unwind.sh --cross` |
| Images and JIT | `check-image.sh --cross`, `check-jit-image.sh --cross`, `check-jit-unwind.sh`, `check-jit-debug.sh` |
| Platform loaders | `check-macos-jit.sh`, `check-windows-jit.sh` |
| Reuse and worker jobs | `check-cache.sh`, `check-cache-files.sh`, `check-parallel-image.sh --cross` |
| Cost regression smoke test | `bench-graphs.sh --allocations --check --samples 1 --nodes 5000` |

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
