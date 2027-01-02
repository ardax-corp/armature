# WebAssembly target

Armature emits a complete WebAssembly binary directly from typed
[functions](typed.md) and [graphs](blocks.md). Select
`open_target("wasm32", false)` or `TargetRegistry::new().open("wasm32", false)`
for the standard `Emitter`. For a driver that only needs WebAssembly,
use `armature::wasm::Module::new()` as in [the example](../examples/wasm.coil).
Both paths verify input before committing a definition. Run any desired
IR passes before emission.

## Target names

| Compiler target | Artifact | Host or linker |
| --- | --- | --- |
| `wasm32`, `wasm32-unknown-unknown` | Freestanding module | Wasm engine with application imports |
| `wasm32-wasip1` | Command or reactor module | WASI Preview 1 |
| [`wasm32-wasip1-threads`](#wasi-threads) | Shared-memory module | WASI threads host |
| [`wasm32-object`](#relocatable-objects) | Relocatable object | `wasm-ld` |
| [`wasm32-unknown-emscripten`](#emscripten) | Relocatable object | `emcc` |

The WASI profiles export memory and check the signatures of defined
`_start` and `_initialize` entry points. Use a qualified name such as
`wasi_snapshot_preview1.args_sizes_get` for a Preview 1 import with two
I32 offsets and an I32 errno result. The writer validates the physical
signature and emits the module and field separately. Other host calls
use `env` and keep their original names.

## Optional runtime adapters

Armature leaves frontend runtime conventions to the producer. To keep
the Coil prelude names and integer ABI, select the
[Coil Wasm adapter](../adapters/coil_wasm/README.md). Existing C callers
using those helpers should link the separate library in `target/coil-wasm/`.

Other frontends can supply an `armature::wasm_adapter::Adapter` to
`Module.finish_with` or `typed::handoff::compile_wasm_with`. Its
`resolve` hook can supply a private body and an optional dependency for
each directly called, undefined symbol. Its `bind` hook chooses the
module and field for unresolved host imports. The ordinary `finish()`
and typed C API use no adapter. Link choices are local to a single
output and do not change cached function bodies.

## WASI threads

Select `wasm32-wasip1-threads` and supply shared `env.memory` to each
instance of the module. The host must provide fresh zeroed memory for
a new program, with a declared maximum of at most 65536 pages. Page
zero is available to the client. Static data starts at page one. When
there is initialized data, reserve an extra four-byte aligned word
after static storage for atomic initialization. The first instance
copies passive data segments once. Later instances preserve changes.

Each instance with addressable slots or outgoing argument space grows
the shared memory by 16 pages at startup. Allow enough space for every
worker. Startup traps if the allocation fails. Stacks are permanent
allocations, so reuse worker instances for long-running programs.

A producer that allocates the stacks itself calls `Module.given_stacks()`.
The first instance then has the static stack of a module without threads,
and the instance of a thread has none until `wasi_thread_start` calls
[`wasm_threads::use_stack`](../src/armature/wasm_threads.coil) with the
bounds of one. A function with a frame traps there before that.

A linked object cannot check this. Until an instance calls `use_stack`, it
uses the linker's one stack, which all instances share, and has no check for
its end. Each thread must call it before any function with a frame, and the
first instance should call it too. The same file has
the bodies for atomic operations on words and for `memory.atomic.wait32`
and `notify`, to resolve through an
[adapter](#optional-runtime-adapters).

The producer supplies `wasi_thread_start(i32, i32) -> void`. The host
implements `wasi.thread-spawn(i32) -> i32` when requested. A worker
instantiates the same module with the same shared memory and calls
`wasi_thread_start` with its thread ID and argument. Use the qualified
`wasi.thread-spawn` name for the host import. Ordinary loads and stores
require appropriate synchronization. The [worker test](../tests/typed_threads.mjs)
shows a host running the optional Coil adapter.

## Try it

Run from the Armature checkout with Coil and Node on PATH.

```sh
coil --root src --root ../coil-stdlib/src examples/wasm.coil > divide.wasm
node -e 'const bytes = require("fs").readFileSync("divide.wasm");
const instance = new WebAssembly.Instance(new WebAssembly.Module(bytes));
console.log(instance.exports.divide(84n, 2n))'
```

The example prints `42n`. The output needs no assembler, linker, WASI
runtime or JavaScript glue. Run `scripts/check-wasm.sh` to validate and
execute a larger [fixture](../testing/wasm.coil) against independent
[Node assertions](../tests/wasm.mjs).

## Compile through the typed C interface

A frontend can pass the same [typed word stream](handoff.md) to
`armature_compile_typed_v1("wasm32", symbols, words, count, flags)`.
Use the usual size, copy and release functions. The copied bytes are
the final module. See the [C producer](../tests/typed_wasm.c) and
[JavaScript consumer](../tests/typed_wasm.mjs) for a complete example.

Use Node 24 for the exception tests. Run the shared-library checks on Linux with

```sh
scripts/build-library.sh
scripts/check-typed-wasm.sh
```

The same decoder checks version bits, types, ownership, conditional
transfers and guards before emission. Set bit 0 for scalar optimization
and pass `ARM_ALLOW_MEMORY` for the memory extension, including word
tables. Compilation is serial regardless of the requested worker budget.
Use `armature_compile_typed_cached_v1` for repeated builds. The cache
stores verified function bodies with symbolic references. Each build
reassigns function indices and data addresses and installs the current
tables, even when every body hits. Native and Wasm keys are distinct.

The target rejects native unwind tables, images, bounded
groups and closed native text. Use explicit failure returns or guard
status for recoverable failures.

## Exceptions and ownership

With [typed cleanup](handoff.md#handle-cleanup-on-unwind-122) and compile
flag 2, Armature emits standard Wasm `try_table`, `catch_all_ref` and
`throw_ref` instructions. A throwing call restores its frame, releases
the live owners in the order specified by the ownership analysis and
rethrows the same exception. The release import must never throw.
The lower-level `Module.graph_cleanup_values` accepts explicit release
actions. Protected groups bypass the body cache. See the [runtime
tests](../tests/typed_unwind_wasm.mjs) for transfer, guard and variadic
examples. Wasm traps such as out-of-bounds loads cannot be caught this way.

For source locations, `armature_compile_typed_debug_v1` accepts the
[usual rows](handoff.md#source-locations). It emits a Wasm `name` section
and an inline version 3 map in `sourceMappingURL`. Generated positions
are absolute module byte offsets on line zero. Entry rows point to the
first instruction after the local declarations. Calls, table addresses
and traps use their final positions after variable-length indices have
been inserted. The [debug test](../tests/typed_debug_wasm.mjs) resolves
a trap offset from a Node stack trace.

## Host contract

- Every definition is exported by name, as are data and the table, unless
  `Module.export_only(names)` says which. The memory is always exported. Direct calls can resolve forward
  or recursively. A called but undefined name imports a function from
  `env` with that name, except for the WASI bindings above.
  Declarations alone create no imports. Inspect
  `WebAssembly.Module.imports(module)` before instantiation and supply
  only the host functions the program should have.
- I32 and Bool use i32. Bool parameters and call results normalize any
  nonzero input to one. I64 uses i64 (JavaScript BigInt). F32 and F64
  use f32 and f64. Void has no Wasm result. A void call produces the
  usual internal I64 zero. Floating-point operations use WebAssembly
  rounding and NaN rules. Saturating conversions require the standard
  non-trapping float-to-int instructions.
- I128 consumes two i64 arguments in low, high order. Results return
  two i64 values in that same order. For JavaScript, pass signed BigInt
  words and reinterpret the bits with `BigInt.asUintN` as needed.
- The typed handoff flattens pairs of I64 or F64 fields into consecutive
  parameters. Results use Wasm multi-value in field order. Compact pairs
  of 32-bit fields travel as one i64 bit pattern with the first field
  in the low word. Treat opaque handles as I64 tokens owned by the host.
- `Node::Address` can resolve a function defined in this module. Its I64
  pointer is the definition ID plus one. Zero is null. `Call` and
  `Indirect` check the table index and Wasm signature at runtime.
  Bool and I32 share a physical signature. Table indices are local
  to an instance and cannot refer to native host addresses. With indirect
  calls, the host can register a compatible Wasm function via
  `instance.exports.__indirect_function_table.grow(1, fn)`. Pass the
  returned index as a BigInt. Leave the null and definition slots intact.
- A variadic import takes the fixed parameters followed by one i32 byte
  offset into linear memory, zero for an empty tail. Read promoted I32,
  I64 and F64 values in order with natural 4- or 8-byte alignment.
  The area starts on a 16-byte boundary and is valid only during the call.
  A host shim must know the tail types from the fixed arguments or the
  agreed protocol. See the [variadic test](../tests/typed_varargs_wasm.mjs).
- Modules using data, loads, stores or slots export `memory`. Reserve that
  name in these modules. Pointers are I64 byte offsets. Effective
  addresses must fit wasm32 and the entire access must fit memory.
  Memory starts with at least one 64 KiB page and the host can grow it.
- Outside the threaded profile, slots or outgoing arguments reserve at least
  17 pages. Page zero remains
  available to the client. Pages 1 through 16 hold a downward-growing
  stack with 16-byte aligned slots. Frames larger than 1 MiB fail
  emission and runtime stack exhaustion traps. The reserved pages are
  visible to code with memory access. Discard the instance after a
  trap or an exception through an unprotected frame, as either can
  leave the stack pointer below its starting position.

## Relocatable objects

Use `open_object("wasm32-object", false)` or pass `"wasm32-object"`
to the typed C entry point for WebAssembly linking metadata version 2.
This output needs a linker. Direct calls and data references remain
symbolic. The linker assigns the final table slots and addresses and
supplies `__stack_pointer` and `__stack_low` for addressable frames.
Data addresses exported by the linker are i32 globals. Armature code
zero-extends them to I64. Pair and wide calls still use the Armature
signatures above, so a C caller may need a wrapper.

A function that is declared and not defined is the linker's to find, also
where only its address is taken, in code or in data. An adapter that
binds one to a module other than `env` makes it an import of the linked
module under that name. All definitions are visible to other objects.
After `Module.export_only(names)` only those with these names are, and the
linked module exports them. Each object can then have functions of its
own with names that a C library also uses.

Run `scripts/check-wasm-object.sh` after building the library to link
independently compiled objects and execute the result. Set `WASM_LD`
to a specific `wasm-ld` executable if needed. For example, to link
the test objects after running that script

```sh
wasm-ld --no-entry --export-all --export-table --growable-table \
  target/increment.wasm.o target/fixture.wasm.o -o target/linked.wasm
node tests/wasm.mjs --linked <target/linked.wasm
```

Source maps currently require final module offsets. The object writer
rejects debug output. Unlike standalone modules, zeroed object segments
occupy space in the object file.

## Emscripten

`wasm32-unknown-emscripten` emits a relocatable object for `emcc`.
Link your entry point, runtime and C libraries in the same invocation.
The object leaves runtime symbols for the linker. The frontend or SDK
provides JavaScript and HTML packaging, the browser frame loop and
pthreads. The [Coil adapter](../adapters/coil_wasm/README.md) includes
an example that links a C shim and exercises the generated loader in Node.

## Static data

Use `open_object("wasm32", false)` to combine typed code with `data`,
`data_with_pointers` and `zeroed`. Each item exports an immutable i64
global containing its address, accessible as `exports.name.value`.
`Node::Address` uses that same byte offset. The writer returns offsets
relative to the data area, which begins after page zero and the optional
stack. It resolves forward references at finish. Pointer initializers
occupy eight bytes. Function pointers require a zero addend. Data
addresses must fit wasm32. Zeroed storage consumes memory without
adding its contents to the file.

The host and the program share one writable memory. Constant data and
typed word tables are read-only by convention. The writer cannot enforce
per-item protection. The names `memory` and `__indirect_function_table`
are reserved when the corresponding exports are present.

## Coverage and limits

The scalar path handles all I32 and I64 binary operations, including
high products and Armature's total division, scalar unary operations,
float arithmetic and comparisons, scalar conversions and bitcasts,
selects, full and narrow memory operations with displacements, and
aligned and ordinary stack slots. Edge operands are read before any
destination is written.
A bare trap emits `unreachable`. To report its reason and site, call
a host function before the trap.

Vector kernels operate on 16-byte snapshots. Common arithmetic,
comparisons, shifts by one count, shuffles and sign masks use SIMD128. Kernels with per-lane
shift counts, byte multiplication or unsigned I64 ordering fall back to
scalar instructions. A module with packed instructions requires a SIMD
engine. Use explicit buffers for vector parameters and results.

## Control flow and locals

Loops become `loop` and forward jumps leave a `block`, so an engine sees
the same loops as the graph has. A graph with an irreducible cycle, which is one
that can be entered at more than one block, falls back to a loop around a branch
table. Blocks are laid out [by loop](blocks.md#loop-aware-layout), whatever their order in the
graph.

A value used once becomes an operand of its user when nothing between the
two can change it. The others get locals, which values of the same type
share when they do not live at the same time. A block parameter takes over
the local of the value that reaches it where that is possible.
Results that nobody uses are dropped. Engines compile large functions much
faster with few locals, and refuse more than 50,000.

A pointer is an I64, and an access through it traps unless the address fits
32 bits. That check costs a few instructions for each access. A producer whose
pointers always come from the module's own memory can leave it out with
`Module.trust_pointers()`. It applies to the functions defined afterwards and
covers each pointer and its sum with a displacement. Accesses outside
the memory still trap.

An engine keeps calls on a stack of its own. Its size differs between engines,
and a program cannot ask how much is left or catch the end of it. With
`Module.count_calls()` the frame of each function that has stack slots is at
least as large as an estimate of what the function takes of that stack.
A producer that compares the address of a slot with a limit can then end
a deep recursion in its own way, well before the engine does. Functions
without slots get no frame for that.

`Module.tail_calls()` turns each direct call whose result the function returns
at once into a tail call, so a recursion of such calls takes no stack. The
frame of the function is gone by then, so the callee may not use an address
of one of its slots. Functions with release actions or source maps keep their calls.
To choose for one call, or to end with an indirect call, use
[`Exit::Tail`](blocks.md#tail-calls) in the graph instead. It always becomes
a tail call and needs no setting of the module.

Pass the same `Choices` to `wasm_key` when bodies are cached.

## Left out

The target still excludes native artifacts, arbitrary C record ABIs,
native unwind metadata and object source maps. Very large functions can hit
an engine's limits on the size of a body or the nesting of blocks. The native `TargetSpec` and
the suspended archive adapter retain their existing platform choices.
The frontend remains responsible for supplying typed input, runtime
imports and a memory allocation policy.
