# Road to Coil integration

Coil still uses Cranelift for native compilation. Keep Armature usable as
a library outside Coil, and keep the existing backend available for
differential tests throughout migration.

## Backend boundary

Armature takes operations with defined behavior and an explicit target.
A caller can generate an object without a Coil compiler checkout or runtime.
Keep source-language ownership, object layout, runtime entry points and MIR
translation in a separate adapter. For example, an adapter can lower a
reference-count increment to a memory operation or a call once those exist.
The core should need no knowledge of the source language's reference counts.

Evaluate API additions with standalone examples and independent reference
implementations. Use Cranelift as one behavioral comparison during migration.
Its internal representations and optimizer passes are outside the contract.

See the [design decisions and research issues](docs/design.md) for the
order of analysis, correctness checks and allocator changes.

## Scalar coverage

- **Integers.** I32, I64 and [I128](docs/typed.md#128-bit-integers) cover wrapping add, subtract and
  multiply, [high-half products](docs/typed.md#high-half-multiplication),
  bitwise operations, [all ten integer comparisons](docs/typed.md#integer-comparisons),
  [shifts and rotations](docs/typed.md#shifts-and-rotations),
  [division and remainder](docs/typed.md#division-and-remainder),
  [byte swaps and bit counts](docs/typed.md#byte-swaps-and-bit-counts),
  explicit extension and truncation, and [checked addition, subtraction
  and multiplication](docs/typed.md#checked-arithmetic).
- **Runtime traps.** [Issue #28](https://github.com/ardax-corp/armature/issues/28)
  tracks Coil checks using [graph trap exits](docs/blocks.md#runtime-traps).
  The three CPU targets support explicit traps and optional calls to a
  runtime handler. The [Coil adapter](docs/coil.md#integer-traps) checks
  division by zero, signed overflow, dynamic shift counts and exponentiation.
  The [typed path](docs/handoff.md#checked-arithmetic-111) supports signed
  [I32, I64 and I128 checks](docs/handoff.md#checked-integer-widths-118) including [exponentiation](docs/handoff.md#integer-powers-112),
  with an optional reporting import.
  The binary adapter can report [source spans](docs/coil.md#report-source-locations-for-traps).
  [Unwind mode](docs/coil.md#propagate-a-panic-to-coil) passes the context,
  reason and local site to a driver hook. The mixed link test verifies
  Coil panic propagation. Integrate native site assignment in the driver
  and support user-defined cleanup pads in imported frames.
- **[Booleans](docs/typed.md#booleans).** Bool supports logical operations,
  byte storage, branches and native C `_Bool` arguments and results across
  all three targets, including stacked arguments and callbacks.
- **[Floating point](docs/floating.md).** F32 and F64 support arithmetic,
  square root, sign operations, bit-pattern constants, bitcasts, precision
  changes, [I32, I64 and I128 to float](docs/floating.md#converting-integers-to-floats)
  and [saturating conversions back to all three widths](docs/floating.md#converting-floats-to-integers),
  memory, spills and mixed scalar calls in functions and graphs. Comparisons
  return Bool and can drive [branches and loops](docs/blocks.md#floating-point-branches).
  The standalone and direct Coil adapters bind [floating power and remainder](docs/coil.md#floating-power-and-remainder)
  to the destination math library. Extend MIR coverage and test nondefault rounding modes.

## Milestones

The postfix API now supports word comparisons, structured branches and
loops. The [typed API](docs/typed.md) supports straight-line Bool, I32, I64, F32 and F64
functions, reusable values, verification, optional optimization passes
and independently implemented targets. [Emitter pipelines](docs/pipeline.md)
share scalar pass lists across targets and allow per-module policies.
[Local common subexpression elimination](docs/typed.md#reusing-common-subexpressions)
reuses repeated calculations with a bounded lookup table. All three native backends use last-use
information to allocate registers for typed functions. [Typed graphs](docs/blocks.md)
add block parameters, jumps, loops, local definition checks and unreachable
block elimination. Optional passes [simplify branches locally or across
blocks, merge blocks and remove dead values](docs/blocks.md#simplifying-branches). [Function-wide IDs](docs/blocks.md#function-wide-value-ids)
support dominance checks, use counts and live inputs.
[Loop-aware scheduling](docs/blocks.md#loop-aware-layout) groups loop
bodies and computes value ranges through back edges. The compatibility
path still materializes live inputs as block parameters. Both typed APIs spill excess values into reusable
stack slots. Graphs share one spill frame and copy directly between
registers and slots across block boundaries. Both support
[8-, 16-, 32- and 64-bit memory operations](docs/memory.md).

The native targets support [comparison branches](docs/blocks.md#comparison-branches)
and fallthrough selection, including short branches on [RV64](docs/riscv64.md).
All three native emitters support [named and indirect C calls](docs/calls.md) with scalar
arguments in registers and on the stack. Functions and graph blocks accept
up to 256 scalar parameters, including stack arguments on loop backedges.
[Independent graph compilation](docs/modules.md#compile-functions-independently)
returns a transferable body for all built-in object and image targets. [Ordered batch compilation](docs/modules.md#compile-a-list-of-graphs)
accepts a thread budget. [Incremental compilation](docs/cache.md)
reuses final graphs across processes and supports caller-managed eviction.

[ELF modules](docs/modules.md) export multiple functions. Cross-link tests
execute C callers against the resulting objects on all three targets.

The [experimental Coil adapter](docs/coil.md) imports I64, Bool and F64 functions
from optimized MIR text or a [binary CNMIR section](docs/coil.md#binary-mir-from-a-compiler-driver).
The fixtures cover scalar selections, branches,
loops and arithmetic across both Coil engines and all three Armature targets.

1. **Compiler interface.** The optional [archive driver](docs/coil.md#compile-selected-functions-from-a-coil-archive)
   selects verified compiler output. A [Linux in-process bridge](docs/coil.md#compile-in-process-on-linux)
   accepts format 35 from a compiler host. An optional [source path](docs/coil.md#compile-from-source-without-creating-an-archive)
   captures optimized bodies in Coil's Rust frontend and encodes only the
   selected group. The [direct producer](docs/coil.md#send-coil-scalars-directly-to-the-typed-interface)
   bypasses format 35 for checked scalar arithmetic, optional math calls,
   [read-only scalar snapshots](docs/coil.md#embed-read-only-scalar-constants-directly),
   [constant arrays](docs/coil.md#embed-constant-arrays-in-a-typed-object),
   [integer switches](docs/direct-switch.md),
   [borrowed callback parameters](docs/coil.md#dispatch-borrowed-function-parameters-directly),
   [borrowed scalar closures](docs/coil.md#borrow-scalar-captures-directly),
   [loop-carried scalar captures](docs/coil.md#carry-scalar-captures-around-a-loop),
   [caller-owned closure results](docs/coil.md#return-scalar-captures-directly),
   [branching and forwarding factories](docs/coil.md#choose-or-forward-a-returned-closure),
   [loop-carried factory results](docs/coil.md#keep-factory-results-across-loop-iterations),
   [callback choices and named function values](docs/coil.md#choose-a-function-in-the-direct-producer),
   [two-scalar returns and calls](docs/coil.md#return-pairs-directly),
   [fixed C imports](docs/coil.md#link-a-scalar-c-extern),
   [raw loads, stores and overlap-safe copies](docs/direct-memory.md),
   [atomic word calls](docs/direct-memory.md#atomic-words) and
   [managed handle calls](docs/coil.md#pass-managed-handles-directly)
   including borrowed and consuming selectors, joins of borrows, vector lengths,
   [scalar vector allocation](docs/coil.md#allocate-scalar-vectors-directly),
   [checked reads](docs/coil.md#read-scalar-vectors-directly),
   [nested borrows](docs/coil.md#read-managed-elements-directly)
   and [scalar writes](docs/coil.md#write-scalar-vectors-directly).
   [A selected row](docs/coil.md#use-a-temporary-vector-owner) can have
   one temporary owner with explicit cleanup on success and bounds failure.
   [Managed element replacement](docs/coil.md#replace-managed-vector-elements-directly)
   handles borrowed strings and rows, including a consuming row entry with
   two live owners. A [returned row](docs/coil.md#read-a-row-returned-by-a-function)
   can be shared and read with explicit cleanup. Selected and returned rows
   can [stay live across scalar calls](docs/coil.md#keep-a-row-alive-across-scalar-calls).
   [Checked arithmetic helpers](docs/coil.md#check-arithmetic-while-a-row-is-live)
   support dependent operations, early returns, nested joins and acyclic
   calls between integer and Boolean helpers. Only failures on the
   selected path release the owner before a trap.
   [Fallible sharing](docs/coil.md#handle-a-failed-row-share),
   [string compaction](docs/coil.md#handle-failed-string-compaction) and
   [fallible reads](docs/coil.md#handle-a-failed-row-length-or-read)
   release live owners before reporting runtime failures. Linux
   x86-64 tests rethrow the original error from the reporter. [Direct hook exceptions](docs/coil.md#release-handles-when-a-hook-throws)
   can release outstanding owners on all three baseline Linux targets.
   Both paths can emit source lines and unwind tables. The [typed C
   interface](docs/handoff.md) accepts I32, I64, I128, Bool, native F32 and F64,
   [vector values](docs/handoff.md#vector-values-119) and [buffer kernels](docs/handoff.md#vector-kernels-115),
   including [scalar operations and conversions](docs/handoff.md#scalar-extension-11)
   with [fixed C signatures](docs/handoff.md#c-imports-and-callbacks-12),
   [integer switches](docs/handoff.md#integer-switches-121),
   [opt-in scalar memory](docs/handoff.md#scalar-memory-16),
   [aligned local storage](docs/handoff.md#local-stack-storage-17),
   [checked opaque handles](docs/handoff.md#opaque-handles-18),
   [conditional ownership transfers](docs/handoff.md#fallible-handle-calls-19),
   [failure returns](docs/handoff.md#failure-returns-110),
   [compact F32 pairs](docs/handoff.md#compact-f32-pairs-15),
   [two-field results](docs/handoff.md#two-field-results-13) and
   [by-value arguments](docs/handoff.md#by-value-pair-arguments-14).
   [Exceptional cleanup](docs/handoff.md#handle-cleanup-on-unwind-122)
   is opt-in for scalar and pair calls, including definitions with conditional
   transfers. [Guard cleanup](docs/handoff.md#cleanup-on-failed-checks-125)
   releases owners before reporting a failed arithmetic or bounds check.
   [Native panic wrappers](docs/handoff.md#catch-a-coil-panic-in-a-native-host)
   propagate contained Coil panics through typed objects and JIT code.
   [Managed pairs](docs/handoff.md#managed-pair-transfers-124)
   can carry one or two owners through by-value parameters and results
   of imports and generated definitions. [Borrowed fields](docs/handoff.md#borrowed-pair-parameters-132)
   can share a parameter or [result](docs/handoff.md#borrowed-pair-results-133)
   with an owner, scalar or another borrow.
   Extend this to larger records.
   Scalar calls can target local definitions or [typed imports](docs/coil.md#link-a-second-object-or-c-helper)
   in another object. [Two-word scalar results](docs/coil.md#return-two-scalar-words)
   and [three to sixteen scalar words](docs/coil.md#return-three-to-sixteen-scalar-words)
   work across standalone objects on all six targets.
   [Wide runtime calls](docs/coil.md#return-three-to-sixteen-scalars-with-a-runtime-context)
   check for panics before reading scalar results from the shared call buffer.
   [Fixed-arity overloads](docs/coil.md#compile-selected-functions-from-a-coil-archive)
   retain distinct signatures and linker names. [Scalar host bindings](docs/coil.md#bind-scalar-runtime-operations)
   let the driver supply runtime functions. [Scalar statics](docs/coil.md#bind-scalar-statics)
   can [run scalar startup code](docs/coil.md#run-scalar-startup-code)
   alongside [linked C externs](docs/coil.md#combine-startup-with-c-externs),
   [embed saved words from an archive](docs/coil.md#embed-scalar-statics-from-a-snapshot),
   share explicitly initialized storage with C or use the checked
   [per-context table](docs/coil.md#use-per-context-coil-statics). [Raw loads and stores](docs/coil.md#compile-raw-memory-operations)
   have opt-in native lowering. [Atomic word operations](docs/coil.md#link-atomic-word-operations)
   use reusable ELF, Mach-O and COFF helpers. [Function parameters](docs/coil.md#dispatch-function-parameters)
   support scalar indirect calls through explicit runtime dispatchers,
   [borrowed closures with scalar captures](docs/coil.md#borrow-a-closure-with-scalar-captures),
   [closure factories and forwarding wrappers with caller storage](docs/coil.md#return-a-closure-to-its-caller),
   [factory imports across objects](docs/coil.md#import-a-closure-factory-from-another-object),
   [loop-local closures](docs/coil.md#create-a-closure-inside-a-loop),
   [closures carried across iterations](docs/coil.md#keep-closures-across-iterations),
   [shared dispatchers for different capture layouts](docs/coil.md#share-one-dispatcher-across-lambdas),
   [capture-free named functions](docs/coil.md#pass-named-functions-from-coil),
   [runtime selection in branches and loops](docs/coil.md#choose-a-callback-at-runtime)
   and [forwarding across objects](docs/coil.md#forward-callbacks-across-objects)
   through typed imports.
   [Retained parameter returns](docs/coil.md#return-a-retained-parameter)
   use a driver hook or [Coil's native runtime](docs/coil.md#retain-through-coils-native-runtime)
   for ownership transfer. The x86-64 integration test links both borrowed
   and [owning variants](docs/coil.md#transfer-owned-parameters) into a Coil program.
   [Scalar vector returns](docs/coil.md#return-a-scalar-vector-literal)
   use the runtime allocator and transfer one owner to the caller.
   [Class constructors](docs/coil.md#return-a-new-class-instance) and
   [boxed enum constructors](docs/coil.md#return-an-enum-variant) support
   scalar and borrowed reference inputs. [Heap-backed tuple selectors](docs/coil.md#use-heap-backed-tuples)
   check consecutive slots together, follow borrowed fields through branches
   and retain only the returned reference, including nested selections.
   [Enum matches](docs/coil.md#match-a-borrowed-enum)
   load payloads only on a hit and can return a retained reference from
   a payload or one of its fields. [Scans over enum vectors](docs/coil.md#match-an-enum-in-a-vector-scan)
   transfer ownership from a retained element to its payload across a
   borrowed call, including Armature’s `wide_div::needs_loop` prepass.
   [Two-scalar returns](docs/coil.md#return-two-scalars-from-a-borrowed-object)
   preserve field types through borrowed calls and runtime panic propagation.
   [Managed equality](docs/coil.md#compare-borrowed-values) supports borrowed
   strings, structural comparisons and unit variant literals.
   [Vector scans](docs/coil.md#scan-a-vector-of-managed-values) preserve
   retained elements across nested loops and borrowed calls, including deferred
   release on panic in Armature’s own `ir::has_float` loop.
   [Field and row reads after calls](docs/coil.md#read-a-retained-field-or-row-after-a-call)
   check the lifetime of the retained source and propagate cleanup through
   field layout and bounds checks.
   [One-word options and results](docs/coil.md#use-one-word-options-and-results)
   support guarded reference reads, retained payloads, tagged returns,
   [forwarding unchanged words](docs/coil.md#return-an-option-or-result-unchanged) and
   [ownership transfers](docs/coil.md#consume-an-option-or-result).
   [Length reads](docs/coil.md#read-a-vector-length) use the runtime helper
   with a liveness check for owned inputs. [Borrowed scalar reads](docs/coil.md#read-a-vector-element)
   and [writes](docs/coil.md#write-a-scalar-vector-element) support standalone
   traps and runtime unwinding. [Retained element reads](docs/coil.md#return-a-string-or-row-from-a-vector)
   transfer one owner of the selected string or nested vector.
   [Two-word vector reads](docs/coil.md#read-a-two-word-vector-element)
   support scalar pairs and numeric options, including the parameter
   facts consumed by Armature’s `simplify::literal` helper. Its caller
   `simplify::value` checks numeric option tags and keeps a retained
   operator live through comparison selection and nested lookups.
   [Two-word vector constructors and updates](docs/coil.md#construct-and-update-two-word-vectors)
   support scalar pair literals, borrowed appends and checked stores.
   [Wide tuple vector literals](docs/coil.md#return-a-vector-of-wide-scalar-tuples)
   check column types and transfer one owner, including for empty vectors.
   [Wide tuple reads](docs/coil.md#read-wide-scalar-tuples-from-a-vector)
   and [borrowed writes](docs/coil.md#append-and-replace-wide-scalar-tuples)
   share one stack buffer for flat elements of three to sixteen scalar words.
   [Managed tuple fields](docs/coil.md#use-managed-fields-in-wide-tuples)
   support borrowed writes and checked reference transfers on return.
   [Managed tuple builders](docs/coil.md#build-vectors-with-managed-tuple-fields)
   preserve the allocation mask and count repeated references per field.
   [Managed row updates](docs/coil.md#update-nested-rows-with-managed-tuple-fields)
   accept borrowed objects and keep returned items alive across replacement.
   [Nested string replacements](docs/coil.md#replace-a-string-in-a-nested-tuple-vector)
   track compacted strings separately from the detached row through cleanup.
   [Multiple string fields](docs/coil.md#replace-several-strings-in-one-tuple)
   support independent temporary owners across all sixteen columns.
   [Nested updates](docs/coil.md#update-a-wide-tuple-in-a-nested-vector)
   detach shared rows and reload class fields before retaining a row.
   [Nested tuple appends](docs/coil.md#append-a-tuple-to-a-nested-vector)
   borrow the detached row for a single push.
   [Wide tuple builders](docs/coil.md#build-a-wide-tuple-vector-in-a-loop)
   preserve row types and track the most recent owner across appends.
   [Empty vector constructors](docs/coil.md#return-an-empty-vector-with-reserved-capacity)
   support word, pointer, byte and packed single storage with checked reservation.
   [Scalar vector loops](docs/coil.md#build-a-scalar-vector-in-a-loop)
   track a single constructor result through appends and checked reads.
   [Range copies](docs/coil.md#copy-an-integer-or-floating-point-slice)
   resume after partial byte, integer or floating-point appends and preserve F32 rounding.
   A completed vector can [move into a new object](docs/coil.md#move-a-completed-vector-into-a-new-object)
   without a second retain.
   [Nested constructors](docs/coil.md#construct-an-object-from-several-owned-results)
   track multiple owned call results through consecutive branches, allocation
   and field stores.
   [Pair vector builders](docs/coil.md#build-a-pair-vector-in-a-loop)
   can allocate in separate branches, reserve capacity from a borrowed
   input length, validate cleanup slots,
   transfer a single owner through loop joins and queue it on failure.
   Builders can [read an object field](docs/coil.md#build-a-row-from-an-object-field)
   and retain the input across loop iterations and calls. Destination
   fields support copy-on-write and checked replacement of a row.
   Individual cell updates reload the field after row detachment and
   retain the selected row until the store succeeds or cleanup takes over.
   After a conditional builder, both paths can reload the row, append a
   scalar to another vector field or update a scalar element by index.
   A [fresh row](docs/coil.md#build-a-row-and-replace-an-existing-element)
   can replace an element of a writable outer vector before the builder
   releases its reference.
   [Numeric option appends](docs/coil.md#append-numeric-options-from-a-call)
   protect retained results until the append succeeds and verify
   forwarded pairs across calls. Proven scalar payloads bypass reference
   counting and never enter cleanup buffers, including arithmetic on
   matched enum fields and joins of scalar values.
   [Mixed option returns](docs/coil.md#mix-raw-and-retained-option-results)
   use an opt-in ownership mask for direct calls. The bootstrap test now
   runs `simplify::Flow::send` with both scalar and retained inputs.
   [Option equality](docs/coil.md#compare-a-numeric-option-returned-by-a-call)
   verifies that each comparison arm releases a retained payload once.
   [Rows of pairs or options](docs/coil.md#store-and-read-rows-of-pairs-or-numeric-options)
   support conversion to boxed storage, sharing, append, replacement and
   checked reads of a borrowed row. Nested cell stores retain the
   detached row through the column check and write.
   [Nested reads](docs/coil.md#read-nested-vectors) borrow intermediate
   rows across scalar computations, repeated reads and
   [read-only branches and loops](docs/coil.md#borrow-a-row-across-branches-and-loops).
   [Integer reductions](docs/coil.md#reduce-an-integer-vector) support ordered
   scalar execution and precise resumption after overflow.
   [F64 and float32 sums and products](docs/coil.md#reduce-a-floating-point-vector)
   round at each step. [Expression reductions](docs/coil.md#reduce-an-expression-over-a-vector)
   combine up to two distinct loads with the logical index and invariant operands,
   including the two matrix loops in Coil's spectral norm benchmark.
   [Mixed dot products](docs/coil.md#mix-integer-and-floating-point-inputs)
   select integer and floating-point storage independently.
   [Conditional stores](docs/coil.md#choose-what-to-store) can preserve
   the prior output or select a fallback for each element.
   [Mixed numeric stores](docs/coil.md#write-mixed-numeric-results)
   allow the output and running sum to use different types and retry
   the first uncommitted iteration when packed storage loses precision.
   [Independent store and reduction expressions](docs/coil.md#write-from-one-pair-and-sum-another)
   share repeated loads and support up to four distinct reads per iteration.
   When all offsets share a literal zero, the adapter emits a single
   start check and keeps the length checks for each vector and view.
   [Minimum and maximum reductions](docs/coil.md#choose-a-minimum-or-maximum)
   preserve comparison order, signed-zero ties and unordered inputs
   for plain loads and [computed candidates](docs/coil.md#compare-computed-candidates).
   Ordered folds read directly from validated word
   or packed single-precision views. Bitwise reductions use packed
   kernels where available. Extend SIMD lowering while preserving
   the first failing lane and floating-point evaluation order.
   [Owning reads](docs/coil.md#defer-releases-after-an-owning-read-fails)
   and [writes](docs/coil.md#write-through-an-owned-vector-parameter)
   as well as [checked arithmetic](docs/coil.md#defer-releases-after-an-arithmetic-failure)
   carry live references across failure edges and queue their releases after panic.
   Exponentiation preserves the same live owners across loop iterations.
   [Single-use temporary vectors](docs/coil.md#read-a-temporary-vector-without-a-heap-allocation)
   use checked stack storage with repeated patterns stored once, or [scalar branches](docs/coil.md#read-a-small-vector-that-coil-split-into-branches).
   [Nested vector replacement](docs/coil.md#replace-a-nested-vector) tracks a
   copy-on-write share through a checked store. [String stores](docs/coil.md#store-a-string-in-a-vector)
   preserve runtime slice compaction for borrowed arguments. Add general
   managed temporaries, closures
   that outlive caller storage and dictionary calls. Keep unsupported
   operations explicit and preserve independent use of the core library.
2. **Register allocation and memory.** An optional [dead-store pass](docs/dead-stores.md)
   removes overwritten writes to private slots within a block.
   [Parameter coalescing](docs/coalesce-params.md) merges identical edge
   inputs. [Graph load forwarding](docs/graph-forward.md) reuses memory
   values within a block and across one edge, including matching narrow
   reads and joins of loads and stores. [Straight-line functions](docs/memory.md#forward-repeated-loads)
   use the same bounded cache. Both run before expression reuse in the
   [standard scalar passes](docs/pipeline.md#choosing-the-order). The allocator
   [matches spill slots](docs/design.md#matching-spill-slots-across-blocks)
   across forward edges using one reusable scratch buffer.
   Track compile time, peak RSS, allocations, code bytes, generated stack
   usage and runtime on small functions, large CFGs and real Coil programs.
3. **Calls and FFI.** The three integer backends now use
   [callee-saved registers](docs/calls.md#preserved-registers) across
   repeated calls. [Module signature checks](docs/modules.md#checking-call-signatures)
   cover named scalar calls. The archive importer accepts explicitly bound
   [scalar C externs](docs/coil.md#link-a-scalar-c-extern) with signed and unsigned
   8-, 16-, 32- and 64-bit integers, both float widths, byte booleans,
   [raw pointers](docs/coil.md#pass-raw-pointers-through-c-calls) and
   [void results](docs/calls.md#calling-and-defining-void-functions). [Typed callbacks](docs/calls.md#calling-through-a-function-pointer)
   check arguments against explicit prototypes. [C layout](docs/memory.md#c-structs-and-arrays)
   supports nested records and arrays passed by pointer. [Small integer structs](docs/calls.md#small-structs-by-value)
   can be passed and returned by value in one integer slot.
   [Typed I128](docs/handoff.md#128-bit-integers-116) supports internal
   arithmetic on all profiles and native C signatures on Linux and macOS.
   [Two-word integer arguments](docs/calls.md#two-word-integer-arguments)
   and [results](docs/calls.md#two-word-integer-results) support 9–16 byte structs. [Floating-point structs](docs/calls.md#floating-point-structs)
   support single-member structs and F32 pairs as arguments and results.
   [Two-double arguments](docs/calls.md#two-double-struct-arguments)
   support register and stack passing. [Two-double results](docs/calls.md#two-double-struct-results)
   support direct calls, callbacks and returns.
   [Mixed struct arguments](docs/calls.md#mixed-struct-arguments) and
   [results](docs/calls.md#mixed-struct-results) support one 32-bit integer
   and one float in either order. [Mixed 64-bit arguments](docs/calls.md#mixed-64-bit-struct-arguments)
   and [results](docs/calls.md#mixed-64-bit-struct-results) support an integer
   and a double in either order. [Indirect struct results](docs/calls.md#indirect-struct-results)
   use caller-owned memory. [Large struct arguments](docs/calls.md#large-struct-arguments)
   use inline stack words or a private copy with optional automatic
   [stack storage](docs/memory.md#local-stack-storage). AAPCS64 also
   passes homogeneous three- and four-double arguments in floating
   registers or on the stack and [returns them in floating registers](docs/calls.md#three-and-four-double-results).
   All three targets support structs with two to four floats as
   [arguments](docs/calls.md#float-struct-arguments) and [results](docs/calls.md#float-struct-results).
4. **Cross-compilation and SIMD.** A [shared emitter](docs/modules.md#select-a-target-at-runtime)
   lets both Coil import drivers and other frontends select any built-in
   object target, with a [per-driver registry](docs/targets.md#registering-a-target-by-name)
   for external writers. Custom ELF targets can supply call, address
   and DWARF relocation numbers. A shared
   [object writer](docs/modules.md#mix-typed-code-raw-code-and-data) also
   accepts raw functions and data. ELF, Mach-O and COFF modules export
   [static data](docs/modules.md#export-static-data) with separate
   constant, mutable and zero-filled storage. All six targets support
   [named addresses](docs/modules.md#take-the-address-of-a-symbol) and
   [static pointer fields](docs/modules.md#initialize-pointer-fields). [Target descriptions](docs/modules.md#select-a-target-at-runtime)
   expose the ISA, platform ABI, object format and optional RISC-V V feature. The [macOS writer](docs/modules.md#macos-x86-64)
   links x86-64 and [Apple Silicon](docs/modules.md#apple-silicon) objects
   with freestanding C code under ld64.lld. Apple arm64 supports
   [struct arguments and results](docs/modules.md#apple-silicon-struct-arguments-and-results).
   [Windows x64](docs/modules.md#windows-x64) links scalar and
   [C struct](docs/modules.md#windows-x64-c-structs) calls under lld-link
   and probes large stack allocations. Typed COFF definitions carry
   [Windows unwind metadata](docs/modules.md#windows-x64-stack-walking).
   Expand native Windows and macOS ABI coverage. Keep host feature detection out of cross builds.
   [Integer and floating-point vector kernels](docs/vectors.md) support SSE2, NEON,
   [opt-in RISC-V V](docs/riscv64.md#opting-into-the-vector-extension) and
   per-kernel scalar fallback in [functions and graphs](docs/vectors.md#inline-operations-in-functions-and-graphs).
   The [typed C interface](docs/handoff.md#vector-kernels-115) accepts multi-step kernels on buffers.
   Standalone kernels support [by-value vector parameters and results](docs/vectors.md#passing-vectors-by-value)
   on all six [platform ABIs](docs/vectors.md#selecting-the-platform-vector-abi),
   including [scalar FP arguments](docs/vectors.md#mixing-vectors-and-floating-point-scalars), and [I128 calls](docs/vectors.md#calling-a-kernel-with-i128-values)
   in typed IR. [Straight-line vectorization](docs/vectors.md#automatic-straight-line-vectorization)
   packs independent scalar lanes within a block. [Loop vectorization](docs/vectors.md#automatic-loop-vectorization)
   handles forward loops with multiple inputs, in-place updates, shared
   intermediate results, runtime overlap checks and scalar tails.
   [Integer reductions](docs/vector-reductions.md) handle wrapping sums, products
   and bitwise AND, OR and XOR over I32 and I64 arrays.
   [Vector values](docs/vectors.md#vector-values) support all six shapes,
   pure kernel applications, explicit bit reinterpretation, block
   arguments and snapshots across calls. [Vector callbacks](docs/vectors.md#calling-a-c-function-pointer-with-vectors)
   accept mixed FP and vector arguments. Plans lower named and indirect
   calls to ordinary LP64D calls on RV64. On Linux and macOS, x86-64
   and Arm64 pass the first eight arguments in SIMD registers and
   the rest on the stack. Windows x64 passes private vector copies by
   address. On x86-64 and Arm64, only signatures above 256 operand
   slots need adapters. Named calls without adapters use direct
   relocations and appear in the source map call-site list.
   Extend ordinary call signatures
   with vector ABI classification, add more loop forms and implement
   feature selection for additional instruction sets.
5. **Debugging and unwinding.** Record source positions and frame changes
   during emission, including spills, outgoing calls and multiple exits.
   [Linux](docs/modules.md#linux-source-maps), [macOS](docs/modules.md#macos-source-maps)
   and [Windows](docs/modules.md#windows-x64-source-maps) source maps support
   function entries, direct calls, callbacks, bound host calls and standalone
   static accesses from Coil archives. Linux runtime groups also preserve
   source positions through [mixed pair calls](docs/coil.md#mix-raw-and-retained-option-results)
   and map each generated implementation to the original body.
   [Separate mixed providers](docs/coil.md#compile-a-mixed-option-provider-separately)
   preserve source locations at the cross-object call and unwind ranges
   for both the public and private entries.
   [Typed hosts](docs/handoff.md#source-locations) can map entries, direct
   calls, indirect callbacks and native traps across all built-in profiles.
   [Local scopes](docs/modules.md#inspect-local-variables) support explicit
   register, memory and constant locations across these formats.
   [Inspection points](docs/modules.md#inspect-allocated-values) derive
   locations from scalar allocation across [branches and loops](docs/modules.md#inspect-branches-and-loops).
   [Statement ranges](docs/modules.md#step-through-a-statement) keep live
   scalar watches visible through operations with stable locations.
   [DWARF watches for I128 and vectors](docs/blocks.md#debug-wide-integers-and-first-class-vectors)
   follow both words through lowering and call saves. Vector watches
   preserve the lane type and memory order for all six shapes.
   [Call statements](docs/modules.md#step-over-a-call) follow values between
   registers and temporary save slots. GDB can inspect suspended
   [ELF callers](docs/modules.md#inspect-a-suspended-caller) and
   [nested JIT callers](docs/jit.md#inspect-suspended-jit-callers) from
   inside a C callee. ELF, Mach-O and Linux JIT images accept explicit
   [inline call chains](docs/modules.md#inspect-inline-calls) and
   [compilation units](docs/modules.md#set-the-primary-source-file-and-language)
   with a primary file independent of row order. A shared
   [debug descriptor](docs/modules.md#separate-source-names-from-linker-symbols)
   records source names and visibility independently of linker symbols.
   GDB distinguishes
   [scalar arguments](docs/modules.md#show-function-arguments-in-gdb)
   from lexical locals in physical and
   [inline frames](docs/modules.md#show-arguments-in-inline-frames).
   [Pointer and record types](docs/modules.md#inspect-pointers-and-records)
   describe recursive objects in ELF, Mach-O and Linux JIT images.
   [Byte and halfword types](docs/modules.md#inspect-byte-and-halfword-fields)
   preserve signedness in DWARF fields, variant tags and constants.
   DWARF and CodeView watches can expose low bytes of live integers.
   [Fixed arrays](docs/modules.md#inspect-fixed-arrays) preserve dimensions
   and element types for indexing in GDB.
   [Integer enums](docs/modules.md#inspect-integer-enums) display named
   values using the source signedness and width.
   [Tagged variants](docs/modules.md#inspect-tagged-variants) select the
   active fields using an explicit discriminant.
   [DWARF location lists](docs/modules.md#track-a-moving-value) follow
   arguments and locals across register changes, spills and gaps.
   The [scalar pipeline](docs/pipeline.md#preserve-source-positions-through-optimization)
   preserves source positions through graph rewrites and loop scheduling
   before inlining. The [graph inliner](docs/blocks.md#preserve-source-locations-through-inlining)
   carries source history, [watch stops](docs/blocks.md#watch-variables-through-inlining)
   and [statement ranges](docs/blocks.md#step-through-an-inlined-statement)
   across nested expansions. [Framed inline graphs](docs/blocks.md#unwind-an-expanded-graph)
   preserve saved locals and unwind information at retained Linux calls
   in ELF objects and JIT images. Source maps cover
   [pair returns, result buffers and vector kernels](docs/blocks.md#map-pair-results-and-vector-kernels)
   including scalar fallback. Debug results expose
   [stack slot locations](docs/modules.md#locate-a-stack-variable)
   after final spill placement and register saves.
   [Windows CodeView](docs/modules.md#windows-x64-arguments-and-moving-locals)
   records physical arguments and follows locals and arguments between
   registers and memory. [I128 locations](docs/modules.md#windows-x64-wide-integer-locations)
   describe both contiguous and split values in COFF and linked PDBs.
   [Vector watches](docs/modules.md#windows-x64-vector-locations) share
   typed arrays with physical and inline signatures.
   [Function signatures](docs/modules.md#windows-x64-function-signatures)
   describe scalar results and fixed or variadic argument lists in the
   linked PDB. [Inline frames](docs/modules.md#windows-x64-inline-frames)
   preserve nested call positions, arguments, overload signatures and
   lexical blocks in COFF objects and linked PDBs. The
   [Windows DbgHelp check](docs/modules.md#check-source-lines-on-native-windows)
   loads the combined DLL and resolves source lines at runtime.
   [ELF stack walks](docs/modules.md#linux-stack-walking) run on all three
   Linux targets, including [relocated stubs](docs/modules.md#unwind-through-hand-written-code).
   JIT plans cover import tail jumps with a single frame record.
   The Windows test uses RtlVirtualUnwind.
   [Linux landing pads](docs/modules.md#release-a-resource-during-linux-unwinding)
   release explicit owners and resume system exceptions on x86-64,
   AArch64 and RV64. [Graph calls](docs/modules.md#stack-arguments-and-indirect-calls)
   can [release several arguments in order](docs/modules.md#release-several-arguments-on-unwind).
   Direct and indirect calls support stack arguments,
   [local owners](docs/modules.md#release-a-local-owner-outside-the-argument-list),
   [pair returns](docs/modules.md#protect-a-call-that-returns-a-pair) and
   [result buffers](docs/modules.md#protect-a-call-with-a-result-buffer).
   Extend cleanup to other target ABIs. Test native
   debugger integration alongside [macOS compact unwind](docs/modules.md#macos-compact-unwind). Keep runtime panic cleanup tests separate
   from system stack walking.
6. **JIT.** The [flat image linker](docs/images.md) resolves local and imported
   symbols on Linux, macOS and Windows x64. It can rebind a layout without
   recompiling functions. The [typed interface](docs/handoff.md#read-only-word-tables-134)
   embeds read-only word tables in objects and images. Cached functions
   reference symbols so each build can supply fresh table contents.
   The [Linux loader](docs/jit.md) enforces write-then-execute permissions
   and synchronizes instruction caches. Repeated loads exercise separate
   imports and data. Optional libgcc registration enables stack walks
   through generated frames. [GDB registration](docs/jit.md#show-function-names-in-gdb)
   tracks functions and source lines for each live mapping.
   [PC maps](docs/jit.md#recover-inlined-calls) resolve saved stack frames
   and inlined calls after the image is unloaded. Protected
   calls support [native exception cleanup](docs/jit.md#release-owners-during-native-unwinding).
   [JIT locals](docs/jit.md#inspect-jit-locals) use the same scopes as objects.
   The [Windows x64 loader](docs/jit.md#windows-x64) publishes protected
   mappings and registers dynamic function tables for native stack walks.
   The [macOS loader](docs/jit.md#macos) registers DWARF entries individually
   on Intel and Apple Silicon. Add hardened-runtime support and debugger
   registration for macOS and Windows JIT images.
7. **Managed objects and runtime.** The [typed JIT](docs/handoff.md#exercise-managed-calls)
   runs borrowed and retained handles through Coil's public embedding API.
   [Local projections](docs/handoff.md#local-projections-130) track nested
   views through generated helpers until the original owner is transferred.
   Extend the Coil adapter to the remaining
   allocation, ownership, collector and error paths. Test live references
   across calls, callbacks and unwinding with the real Coil runtime. Compare
   results, cleanup, diagnostics and memory use in both AOT and JIT execution.
8. **Bootstrap and cutover.** Package Armature with a narrow versioned
   adapter that Coil's Rust driver can load without a circular build.
   Cover runtime calls, data, JIT loading, AOT packaging, debug info and
   unwind requirements. Run the existing Coil corpus and benchmarks with
   an opt-in backend. The [partial bootstrap](docs/coil.md#recompile-the-backends-emitters)
   runs integer and mixed-precision code produced by Armature's recompiled
   x86-64, AArch64 and RV64 instruction emitters.
   The [package provider](docs/mixed.md#measure-driver-coverage) also runs
   recompiled enum classifiers from the driver, with the original runtime
   responsible for validating boxed tags. The
   [mixed driver](docs/mixed.md#bootstrap-the-command-line-driver-in-a-mixed-package)
   now recompiles the emitters and checks their output against stock Coil.
   Extend coverage until Armature can compile the entire driver. Switch defaults
   only after correctness, platform coverage, compilation cost, generated
   memory use and execution performance are measured and accepted. Remove
   Cranelift once the bootstrap and release paths no longer depend on it.

The [SPIR-V investigation](docs/design.md#compute-shaders) is independent
of these milestones. Its first target is a validated integer buffer-fill
kernel running through coil-vulkan on lavapipe. CPU integration and
bootstrap remain the priority.
