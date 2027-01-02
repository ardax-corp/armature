# Adding a native target

A frontend can keep using [functions](typed.md) and [graphs](blocks.md)
with its own implementations of `Backend` and `GraphBackend`. The two
traits accept verified IR, including widths for every value. Apply optional
passes with `transform` or `transform_graph` before generating code.

For register-based integer targets, reuse Armature's allocator, parallel
copies, stack frames and graph traversal. This lower-level interface is
experimental. The following program uses the AArch64 instruction encoder
and calls the shared graph path directly. It runs on either host.

```coil
use armature::a64::{machine, emit_nodes};
use armature::branches::GraphCompiler;
use armature::graph::{Block, Exit, Graph, generate_graph};
use armature::ir::{Binary, Node, Width};

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let sum = entry.push(Node::Apply(Binary::Add, 0, 1));
    entry.exit = Exit::Return(sum);
    let g = new Graph([entry], w);
    let compiler = GraphCompiler::new(machine(), emit_nodes);
    let bytes = generate_graph(compiler, g)?;
}
```

Keep the compiler across functions to amortize target setup. Each call to
`generate_graph` verifies its input and creates fresh per-function state.
Treat the descriptor as immutable while in use.

For a new encoder, replace the two imports from `a64` with your own.
The built-in `Target` enum is only needed by the convenience APIs and
the legacy postfix compiler. Custom targets can stay in a separate package.
See the [trace target test](../tests/machine.coil) for a custom convention
with a nonzero result register.

## Native target model

Use `TargetModel::parse` to inspect or edit a built-in native profile. The
model separates the instruction set, operating system, environment, calling
convention, object format, pointer width in bits, byte order, deployment
minimum, scalar CPU features and RISC-V vector switch. For example, Android
and Linux on ARM64 both use AAPCS64 and ELF64. Android has a separate
deployment minimum and does not provide Armature's Linux image loader.

```coil
use armature::targets::{Minimum, TargetModel};

fn main() {
    let model = TargetModel::parse("aarch64-linux-android")?;
    model.minimum = Minimum::AndroidApi(35);
    let spec = model.resolve()?;
    let caps = spec.capabilities();
    let writer = spec.open_object(true)?;
}
```

`resolve()` checks the whole combination before returning a `TargetSpec`.
All current native backends use 64-bit little-endian pointers. A 32-bit
layout, big-endian byte order, incompatible file format or calling convention,
or unavailable CPU extension fails validation. The simulator environment
requires iOS. Use `spec.model()?` to recover an editable description from
an existing spec. The original constructor and target names still work.
`PlatformAbi` remains the compatibility selector for lower-level APIs.

| Destination | Minimum | JIT images and exception cleanup | Object unwind |
| --- | --- | --- | --- |
| Linux | `Unspecified` | Yes | DWARF |
| FreeBSD | `Unspecified` | Yes | DWARF |
| Windows ARM64 | `Unspecified` | Yes | Windows ARM64 |
| Windows x64 | `Unspecified` | Yes | Win64 |
| macOS | `Apple(0x000b0000)` fixed at 11.0 | Yes | Compact |
| iOS device and simulator | `Apple(0x000e0000)` or later | No | Compact |
| Android | `AndroidApi(28)` or later | No | DWARF |

Apple versions use 16 bits for the major version and 8 each for minor and
patch. The Mach-O writer records the minimum. Android API levels identify
the build and isolate cached bodies. The driver must still pass the same
API level to the NDK linker. The default API 28 preserves the original
Android cache keys and records.

Call `spec.capabilities()` on a resolved spec. The `jit` field describes
image support, independently of whether this host can execute the image.
`cleanup` covers exception cleanup. `unwind` describes the object format's
unwind records even when the caller can omit them. The `atomics` flag
covers the selected profile's atomic helpers. RV64 atomics use the separate
`riscv64+a` helper profile. `simd` indicates hardware vector support, so
scalar RV64 needs `+v` for this flag. `pic` indicates position-independent
code support. `tls` is false because the object writers lack thread-local
address relocations.

[WebAssembly](wasm.md) and [SPIR-V](spirv.md) use their own target APIs.

## Built-in backend descriptor

Resolve a validated native spec with `armature::backend::Descriptor::resolve(spec)?`.
The descriptor keeps the editable target model, compiled platform identity and
capabilities together. Treat the resolved descriptor as immutable. To change
a feature, edit the model, resolve it and create another descriptor.

- Use `registers(calls)` for the register banks, scalar ABI, stack conventions
  and physical-to-DWARF register mapping. Use `pairs()` for I128 placement.
- Use `instruction_bytes()` for code boundaries. Use `lowering(tables)` once
  per graph so its encoder and unwind trace share only that graph's state.
- Compare the full `platform` for cached bodies. The instruction encoder alone
  cannot distinguish operating systems, deployment minima or optional features.
  Graph keys and serialized bodies retain their existing wire encodings.
- Use `image_identity(platform)` to select a loader. The reverse lookup
  `host_spec(machine)` returns a baseline spec. Check optional CPU features
  separately before loading an image.

Add each built-in profile to `targets::catalog()`. Start with
`Capabilities::disabled` and enable the operations the backend implements.
The shared scalar profile covers integer and floating-point operations,
I128 lowering, variadic calls, aggregate handling, objects and debug output.
Individual ABI restrictions still apply, including the supported aggregate
shapes and whether an I128 can cross a C boundary.

[Backend conformance tests](../tests/backend_model.coil) enumerate the catalog.
They check compilation, cache round trips, object installation and the loader
identity in both frame modes. Add architecture-specific execution and C ABI
fixtures alongside this common coverage.

## Registering a target by name

Use `armature::registry::TargetRegistry` when a driver needs to select
both [built-in targets](modules.md#select-a-target-at-runtime) and external
writers by name. Each registry belongs to its caller. Registration stores
a factory without opening a module. Names are case-sensitive and cannot be
empty, contain a NUL or shadow a built-in or previously registered name.

Use `TargetRegistry::new()` to include all built-in writers.
`TargetRegistry::custom_only()` accepts only explicitly registered
factories and lets the compiler omit unused built-in encoders.
Built-in names remain reserved in both modes.

Here a driver gives its deployment profile a local name and requires
unwind tables. A new encoder can return its own `ObjectWriter` in the
same way. The driver can attach an [optimization pipeline](pipeline.md)
to either an external or a built-in emitter.

```coil
use armature::registry::TargetRegistry;
use armature::targets::{ObjectWriter, open_object};

fn deployment(bool tables) -> Result<ObjectWriter, string> {
    if !tables {
        raise "this deployment requires unwind tables";
    }
    return open_object("riscv64+v", true);
}

fn main() {
    let targets = TargetRegistry::new();
    targets.register("service-rvv", deployment)?;
    let writer = targets.open_object("service-rvv", true)?;
    let another = targets.open("service-rvv", true)?;
    let builtin = targets.open("x86_64", false)?;
}
```

`open_object(name, tables)` gives access to code and data. Use
`open(name, tables)` for just the typed emitter. Each call requests a
fresh module. A factory must honor the requested unwind setting or
return an error. Factory errors propagate without falling back to a
different target. Registration leaves the built-in `TargetSpec` parser,
the Coil command-line adapter and other registries unchanged.

### External ELF relocations

An external encoder can supply its own ELF64 little-endian relocation
numbers. Set up an [ELF module](modules.md#custom-targets) with
`Module::with_target` or `Module::with_unwind` and return
`armature::targets::object_from_elf(module)` from the factory.

Call `code.relocate(kind, symbol, addend)` at the start of the field
to patch. The signed addend belongs to the RELA record. Emit the field
itself and return `code.artifact()` to retain the relocations.

| Kind | Symbol and source map |
| --- | --- |
| `RelocKind::ElfCall(machine, number, width, prefix)` | Requires a function symbol and contributes to `call_sites` and `symbol_sites` |
| `RelocKind::ElfAddress(machine, number, width, prefix)` | Can name code or storage and contributes only to `symbol_sites` |

- `machine` must match the ELF header. `number` is the processor's
  nonzero unsigned 32-bit relocation type.
- `width` is the positive number of bytes covered by the patch. A
  26-bit branch field in a four-byte instruction uses width 4.
- `prefix` counts bytes from the instruction start to the field. Use
  zero for a whole instruction and one for the displacement after the
  x86 call opcode. Source positions refer to the instruction start.
- Fields must be ordered, aligned to the target instruction size and
  contained in the body. A prefix must also respect that alignment and
  cannot extend back into a previous field.
- Each custom fixup emits one record. The target owns the opcode, ABI
  semantics, number and field size. The linker resolves symbol addresses
  and checks displacement ranges. Mach-O and COFF reject these ELF kinds.

For DWARF, call `module.set_debug_relocations(address, section)?` before
wrapping the module. Supply the ELF types for a 64-bit absolute address
and a 32-bit section offset. Both must be in 1 through 0xffffffff.
The [static pointer](modules.md#initialize-pointer-fields) and
[unwind](modules.md#custom-unwind-rules) mappings remain independent.

[The LoongArch64 example](../examples/custom-rela.coil) registers a
small external encoder for one I64 add-immediate pattern. It emits two
objects. The first calls the second through `R_LARCH_B26` and reads data
through an `R_LARCH_64` literal with an eight-byte addend. The example
rejects other functions, graphs and unwind requests. It demonstrates
the extension API and does not provide a complete LoongArch backend.

Run `scripts/check-custom-rela.sh` with Coil, `readelf` and
`qemu-loongarch64` on PATH. The script looks for `ld.lld` on PATH and
then in the Rust toolchain. Set `LD_LLD` to select a specific linker.
The test checks both relocations, links the
objects without a target sysroot, reads the linked line table and runs
the executable.

## Lowering I128

Backends receive [I128](typed.md#128-bit-integers) as a single typed
value. A little-endian target with two integer return registers can
reuse `armature::wide::expand_function(f, widths)?` or
`expand_graph(g, types)?` on verified IR. Run these after any wide
optimizations and before allocation. Use `verify` or `verify_graph`
on the result to rebuild the width tables. Skip this work on ordinary
functions by checking `has_wide(widths)` first.

The two helpers above reject I128 arguments at the C boundary until
you provide the target's register placement rule. For by-value support
use `expand_function_for(f, widths, Some(policy))?` and
`expand_graph_for(g, types, Some(policy))?`. Construct `policy` with
`new Policy(convention, rule)` from `armature::wide_args`. Supply the
same `Convention` as the scalar emitter. Choose `PairRule::Consecutive`
for System V, `PairRule::Even` for Linux AAPCS64, `PairRule::Whole` for
Apple arm64 or `PairRule::Split` for LP64D. Whole permits odd starting
registers and exhausts the integer bank when a pair cannot fit. See [register and stack placement](calls.md#128-bit-integer-arguments).
The planner creates ordinary scalar slots for the physical signature.
Only pass those slots to `Convention.classify`.

For [source-mapped compilation](blocks.md#debug-wide-integers-and-first-class-vectors),
use `inline_debug::compile_with_pairs(profile, input, kernels, Some(rule))?`.
Pass `None` when the target supports only scalar arguments. For an
existing frontend source table, create `let places = new Places(rows);`
with [one key per node and exit](pipeline.md#preserve-source-positions-through-optimization).
Call `wide::expand_graph_tracked(g, types, Some(policy), Some(places))?`
directly on verified IR and read `places.rows` after success. This step
can change the physical signature, so run it after the ordinary
signature-preserving pass pipeline.

For live value IDs as well as positions, pass a fifth argument
`Some(watches)` to `wide::expand_graph_watched` with the same first
four arguments. Construct `new WatchRows(rows)` from
`armature::wide_watches` with one row per block, including empty rows.
Each row lists `(before, value)` pairs in ascending boundary order.
Both numbers count parameters first. Repeat a boundary to inspect
several values. Read the rewritten rows only after success. A split
value produces two entries at the same boundary, low word first. A
scalar produces one entry. This tracks
IDs through legalization. Use the higher-level `inline_debug` API for
source breakpoint validation and machine locations.

[Wide division](typed.md#i128-division) needs control flow. If
`wide_div::needs_loop(f.nodes, widths)` is true, convert the verified
function with `wide_div::as_graph(f)` and pass `[widths]` as the graph's
type table. Use the graph expansion above. The straight-line helper
cannot represent a division loop. Graph expansion uses SSA to preserve
values across each loop, so the 256-slot block limit applies to the
loop state plus any live inputs.

The expansion assigns two independent I64 IDs to each internal I128,
including block parameters and edge arguments. It maps I128 results
to the existing `I64Pair` calling convention at the ABI boundary.
Keep the original signature for module type checking. Targets with
different word ordering or return conventions need their own lowering.
The integer-only `GraphCompiler` requires already expanded graphs and
cannot emit paired returns.

## Register convention

Construct `armature::machine::Abi` with the following fields in order.

| Field | Meaning |
| --- | --- |
| `args` | Distinct integer argument registers in order |
| `result` | Register holding the integer return value |
| `available` | Bit mask of allocatable caller-saved registers, including the argument registers |
| `pointer` | Indirect call destination and scratch for graph transfers |
| `temporary` | Second scratch for spills and call permutations |
| `alignment` | Stack alignment in bytes, a power of two of at least eight |
| `entry_bytes` | Bytes occupied by the stacked return address, zero for a link register |
| `link` | Link register saved across calls, or -1 for a stacked return address |
| `preserved` | Ordered list of callee-saved integer registers available for promotion |
| `frame_limit` | Maximum aligned fixed frame size in bytes, including spills and saves |

Append `frame_limit` after `preserved` in existing constructors. Use
`4080` for a target that only supports the previous range. Built-in
targets use `armature::machine::BUILTIN_FRAME_LIMIT` (96 KiB).
The stack callbacks must also reach incoming arguments above the frame
and reload spills while the outgoing area is active. Probe large
allocations in `frame` and keep unwind rules valid throughout the
adjustment. See [guard pages](memory.md#large-frames-and-guard-pages).

Set `preserved` to `[]` to keep caller saves only.
Otherwise supply distinct registers outside `available`, the result,
link, scratch and fixed registers. The allocator stops at the first
duplicate or conflict with a declared register. Include only registers
that every instruction callback can encode, including stack accesses.

Use register numbers 0 through 31. Exclude fixed registers from the mask.
Scratch registers must be distinct and outside the argument list. They may
be allocatable in a register-only function. Graph allocation always reserves
`pointer`, and the spill retry reserves both. Reserve any additional
address scratch your stack encoder needs. The integer-only path uses
eight-byte stack slots beginning at the caller's stack pointer. For
shadow space or natural argument alignment use the scalar path below.

Custom emitters can use `armature::ir::call_inputs(node)` for the
pointer and argument IDs. A pointer of −1 denotes a named call.
Use `call_result(node)` for the declared result, including `Width::Void`.
For both `Node::Variadic` and `Node::VariadicAt`, `variadic_signature(node)`
returns the complete prototype and fixed parameter count. Follow the
[target variadic convention](calls.md#variadic-c-calls) even when all
arguments are integers.

For `Node::IndirectAt`, `Node::VariadicAt` and `Node::PackedCallAt`, call
`code.mark_call(log, key)` after argument setup and immediately before
the indirect call instruction. Publish only the final layout with
`code.artifact()`. See [recording callback locations](calls.md#record-callback-locations)
for a complete example.

## Instruction callbacks

Pass the ABI followed by these callbacks to `new Machine(...)`. They write
to `armature::Code` using `emit` for one byte and `word` for four little-endian
bytes. Register and offset arguments are Coil integers.

| Callback | Contract |
| --- | --- |
| `copy(code, dst, src)` | Copy the whole register |
| `stack(code, reg, slot, store)` | Load or store a whole word at SP + 8 × slot |
| `frame(code, bytes, enter)` | Subtract bytes from SP on entry, add them on exit |
| `jump(code, condition)` | Emit an unconditional jump for -1, otherwise jump when the low 32 bits of the register are zero. Return the patch site |
| `patch(code, site, destination)` | Resolve byte offsets within the code buffer. Return false for an unreachable destination to report `JumpRange`. Keep instruction sizes fixed |
| `ret(code)` | Return to the caller |
| `call(code, reg)` | Call the address in the supplied register |
| `fits(op, n)` | Decide whether the signed literal can be folded into this binary operation |
| `branch_fits(op, n)` | Decide whether an exit comparison can use the literal directly. RV64 accepts zero via x0 |
| `branch(code, condition, invert, far)` | Emit a comparison and conditional jump together. Return the patch site |
| `resolve(code, site, destination)` | Patch a short conditional jump. Return false on a range miss |
| `trap(code)` | Emit a synchronous trap instruction. Preserve the first two integer argument registers |
| `import_bool(code, reg)` | Normalize an incoming C Boolean to I32 zero or one in place without disturbing other registers |
| `address(code, dst, name)` | Emit a named address into the destination register and record the fixup |
| `indexed` | Optional scalar load and store callback for scaled addresses |
| `overflow` | Optional signed arithmetic and conditional branch callback |
| `features` | [Optional scalar instructions](cpu-features.md) that built-in encoders may use. Pass `Features::none()` from a custom target |
| `tail` | How to end with a [tail call](blocks.md#tail-calls), or `None` to reject them. See [below](#ending-with-a-call) |

Append `indexed`, `overflow`, `features` and `tail` after `address` when constructing a machine.
Pass `None` for either of the two callbacks to use the portable expansion.

With `Some(overflow_branch)`, the graph emitter can defer a signed check
to the branch. The callback receives
`(code, op, wide, dst, lhs, rhs, invert, far)`. Emit `Binary::Add`,
`Sub` or `Mul` at I64 when `wide` is true and I32 otherwise. Write the
wrapped result to `dst` on both paths. Preserve both input registers,
which may coincide with each other and are distinct from `dst`. Both ABI
scratch registers are available. Jump on overflow, or on success when
`invert` is true. Follow the same `far` and fixup conventions as `branch`.

For `indexed`, pass `None`
to keep ordinary address arithmetic. With `Some(callback)`, allocation
may mark an adjacent pointer as `armature::indexed::FOLDED` (−4).
Skip that pointer during emission. For the following integer operation
use `armature::indexed::emit_integer(code, m, nodes, widths, regs, id, dst)`
before ordinary lowering. It returns true when handled. Complete the
usual spill writeback. The shared floating-point emitter dispatches its
own accesses.

The callback receives `(code, m, width, bytes, signed, dst, value, base,
index, shift, offset)`. Compute `base + (index << shift) + offset` using
64-bit wrapping arithmetic. The shift is 0 through 3 and the byte offset
is signed 32-bit. Both address operands and an integer store source may
be registers or spill slots. A value of −1 requests a load. Use `bytes`
for the access size and `signed` for narrow load extension. Normalize
Boolean loads. Return the full store source in the destination register
unless it is `EFFECT_ONLY`. Floating-point operands arrive in FP registers.
Read inputs before overwriting an aliased destination.

The address callback must preserve all other live registers. Record a
[relocation](modules.md#code-and-relocation-records) for the displacement
or instruction pair. A custom backend without symbol support should
reject `Node::Address` before emission. For `import_bool`, use an empty
callback if the ABI already guarantees a widened zero or one.
For a target with
one branch range, use the same patch function for `resolve` and `patch`.

`armature::machine::Condition` supplies `op` (any [integer comparison](typed.md#integer-comparisons)), `wide` (I64),
`lhs` (a register), `rhs` and `literal`. If `literal` is true the right input
is a signed immediate. Otherwise it is a register. Support an I32 equality
test against literal zero even when other immediates are disabled. The
`invert` flag requests a jump when the comparison is false. Use
`armature::ir::is_comparison(op)` to classify operations in passes and
encoders. Custom targets that only implement a subset must reject
unsupported predicates before graph lowering.

During a graph `jump` or `branch`, read `code.branch_destination` to
choose an encoding when the destination block has already been emitted.
The value is an absolute byte offset in this buffer, including zero for
a loop back to the first byte. A negative value means the destination
is unknown. Use `>= 0` to test for a bound label. Targets can ignore
this hint. The driver calls the matching
patch callback immediately for known destinations and defers forward
block fixups until the labels are bound. Treat the site as a target-owned
token. For example, x86-64 emits a complete two-byte jump if the signed
displacement from its end fits in eight bits and returns -1 to tell
its patch callback that no work remains. No callback may resize an
instruction during patching.

For a forward block edge, `code.short_forward()` allows a target to try a
short encoding. It reads a reserved destination value of -2. The ordinary
unknown value is -1. Sharing the field keeps all four fields of `Code`
inline in Coil. Ignore it for fixed-width jumps. On x86-64 a two-byte
jump reserves a displacement byte at `site` and returns
`armature::SHORT_JUMP - site`.
Both patch callbacks decode that token and accept distances from 0
through 127 bytes after the instruction. Outside that range they return
false. A local branch over at most four edge moves receives this hint too,
and so does a branch to moves that stand after the last block.

For conditional branches with `far` false, return a site for `resolve`.
With `far` true, return a site for `patch`. A target can emit an inverted
condition over an unconditional jump. Unconditional jumps always use
`patch`. Both callbacks receive the site and an absolute byte offset in
the current buffer. Read a word with `code.read_word(site)` and rewrite
it with `code.replace_word(site, bits)`.

Keep emission replayable. On a range miss the driver retries with
`far` true, disabling `short_forward()` for the forward sites that missed.
Other forward sites may still have the hint on this retry. If widening
pushes another site out of range, one final layout disables the hint
everywhere. A remaining range miss produces `JumpRange`. Each attempt
uses the same register placements and a fresh code buffer. Only the
successful layout publishes call and trap offsets.

For a complete operand walk, first check `ir::variable_inputs(node)`.
If it returns `None`, use `ir::fixed_inputs(node)` and visit every
nonnegative ID in the triple. For `Node::Select(cond, yes, no)`, the
triple is `(yes, no, cond)`. The older two-address helper
`ir::operands(node)` returns only `(yes, no)`. Shared liveness tracks
the condition separately from the target's two-operand `Inputs::uses`
policy. Test the low 32 bits for nonzero before overwriting any input.
A selection can read three stack slots. Preserve all other live values
and handle coincident input IDs. The allocator can reuse a dying condition
register for the result when both alternatives stay live. Consume the
condition before writing the destination, including when a 32-bit test
chooses between 64-bit values.

On x86-64 and AArch64, an integer comparison can feed a following
selection through condition flags. Sharing the same allocated location
proves that the predicate cannot be needed after the selection, even on
an outgoing edge. The predicate must not be an alternative itself, and
both instructions must belong to the same emission range. A debug
boundary between them preserves the materialized comparison.

The node emitter takes `(code, target, nodes, widths, regs, saved)`, all
of them `readonly` except `code`. The type is `armature::machine::NodeEncoder`.
A range emitter, `RangeEncoder`, also takes the first value, the end and the
mask of registers in use. Both emit one block without the exit. A readonly
node cannot hand out its call log, so use `code.mark_key(key)` for a call
with a key. The driver supplies the log. Use `immediates::select(target.fits,
nodes, parameter_count, op, a, b)` so physical uses agree with allocation.
It returns the register operand and the ID of the literal. For `0 - b` it
returns `b` and the zero if `target.fits(Binary::Sub, 0)`, and
`immediates::negates(op, literal, b)` then tells the emitter to negate `b`.
For an I32 mask it may return a literal that `fits` only accepts with its
32 bits repeated in both halves, as the logical immediates of AArch64 need.
A location of -1 has no code to emit. A location of -2 still requires
the effect. Locations 32 and above are stack slots starting at 32.
Use `stack::reload` and `stack::access` for those locations.

A location of `stack::REMATERIALIZE` (−3) marks a deferred constant.
Skip its definition. For each register operand of `Apply` or `Convert`,
use `stack::input(code, target, nodes, params, id, regs[id], scratch, emit_constant)`.
It returns the register holding the input. Supply a callback of type
`fn(Code, int, readonly Node) -> unit` that writes the constant into the requested
register using your target's I32 extension convention. Choose distinct
scratch registers for the left and right operands. Even when the final
frame is empty, the allocator reserves both scratches if it defers a
constant. If an operation destroys an input and needs it again, repeat
the input lookup. See AArch64 remainder in [a64.coil](../src/armature/a64.coil).

For integer calls use `calls::integer_call(code, target, regs, node,
saved[call_index], dst, direct_call, emit_constant)`. Advance the live
mask index once per call. The direct callback emits a named call.
The constant callback materializes an I64 zero when a void call's ID
is live. This helper also normalizes Boolean results. The lower-level
`calls::indirect` and `calls::emit_call` accept a destination of −1
to skip result capture. A void ABI signature uses `Location::Void`
and a void definition skips the result move. Call `code.relocate(kind, symbol, addend)` at
the start of the field to patch. Return `code.artifact()` from the backend
to preserve [relocations](modules.md#code-and-relocation-records).
When using the lower-level helpers for a live Bool result, invoke `target.import_bool(code, dst)`
before spilling or using it. The shared mixed scalar path handles this
automatically.
For [division and remainder](typed.md#division-and-remainder), preserve
the defined results on zero and signed overflow. RV64IM supplies these
directly. AArch64 adjusts the quotient on zero and computes the remainder
with a multiply-subtract. x86-64 guards hardware division and preserves
the implicit input and output registers around it.
For [high-half products](typed.md#high-half-multiplication) use the
operand width to choose the split point. AArch64 and RV64 use native high
products for I64 and widen I32 operands before extracting bits 32–63.
RV64 also restores the ABI sign extension of each word result. x86-64
can emit an adjacent `Mul` and `MulHighS` or `MulHighU` on identical
operands as one instruction when the low result is in RAX, both inputs
and the high result are in registers, and any live RDX can be saved in
a free R11. Other placements work independently.

For [unary integer operations](typed.md#byte-swaps-and-bit-counts), preserve
the input width and define both zero counts on zero input. Allow the
destination to alias the input. If an expansion uses additional registers,
preserve their contents or reserve them in the target. For example, the
AArch64 population count uses V16, which future vector allocation must
account for.

[Bool](typed.md#booleans) has one byte of storage. Normalize loaded bytes
and `Conversion::ToBool` results to zero or one, ignoring unused input
bits on targets that allow them. `Unary::Not` inverts this logical value.
The built-in targets pass Bool as a canonical I32 and can implement
`Conversion::BoolToI32` as a register copy. Accept both types in branch
conditions.

`Conversion::Spill` and `Conversion::Reload` copy a whole register between
any two homes. Pass them to `stack::relocate(code, machine, dst, src)`. The
plan for a graph with [split live ranges](design.md#split-live-ranges) may
start a parameter of block zero in a slot, so the prologue must store it.

The encoder owns width conversions and instruction-specific restrictions.
Reject unsupported operations before lowering, since these callbacks
assume the IR is supported.

For graphs, the shared emitter reserves the largest block spill frame
and any callee saves once before block zero. Only external entry reads the caller's stack
arguments. Your node encoder must accept internal parameters in any
allocatable register or spill slot. The pointer scratch holds a saved
value during edge cycles. When both blocks spill, the second scratch
is also free to move words between slots. The stack callback must
preserve other registers during those loads and stores.

If you supply a custom allocation policy through `branches::Locations`,
the `at(source, index, block, incoming, previous)` hook receives two extra
vectors. For an edge from the preceding block, `incoming[i]` names the
source value for parameter `i` and `previous[incoming[i]]` is its location.
An empty `incoming` means there are no hints. You may ignore the hints.
Return a tuple of locations, aligned frame size in bytes and call masks.
Honor the external ABI for block zero. Keep parameter homes distinct for
live inputs and reserve the scratch registers as described above.
`branches::placements(policy, graph)?` collects the initial volatile
assignments for a verified graph. Use
`branches::plan_for(policy, target, graph)?` for the final plan with
callee saves, as used by `lower`. Reuse it only with that graph, target
and instruction selection. The first `plan.kept` entries of `preserved`
are saved above the `plan.frame` bytes of spill space. Leave
`preserved` empty to disable promotion. In a leaf graph with spills in
a loop, the final plan can replace entire spill slots with preserved
registers and compact the remaining slots. Multi-block leaf loops may
also rename integer registers within a block to eliminate transfers.
In functions with calls, moving live values to preserved registers can
free volatile registers for integer spills in other blocks. This applies
to call-free blocks outside loops and in reducible loops, excluding
the entry block. The entry ABI, frame size
and call masks stay intact during this step. Treat initial
parameter assignments as preferences. Allocate integer spill slots
consecutively from `FIRST_SLOT`. Supply a mask for every call, including
a zero mask when no values cross the call. Use the final locations
and frame size for debug information and stack offsets.

For an integer block with a custom placement policy, use
`branches::block_uses(machine, block, fuse, low)` to compute the last
physical read of every local. Get `low` from
`branches::checked_exit(machine, block, fuse)` with the same fusion
setting. Pass a verified block. The returned vector is indexed by local
ID. An exit read has position `block.params.len() + block.nodes.len()`.
Repeated arguments on either branch arm need only one mark. Both the
trap reason and site stay live. A folded address has the special
`addressing::FOLDED` marker. Use `branches::roots` instead if you need
an explicit list of exit operands.

For a custom terminator, initialize a vector of that same length with
`-1` and set every exit operand's entry to the end position. Call
`passes::trace_selected(policy, params, nodes, last, indexed)` with the
parameter count and the initialized vector. It fills in earlier reads in
place. Enable `indexed` only when the encoder supports folded addressing.
Use `registers::layout_live` for a completed last-use table with at most
`MAX_ARGUMENTS` parameters. The usual `layout_native` entry point checks
the parameter limit and builds the table from explicit roots.

An instruction result can reuse the register of a dying right operand
after slot promotion. Read that input before copying the left operand
into the destination. On x86-64, commutative instructions can exchange
operands. Subtraction and variable shifts instead save the right input
in the reserved reload register. The [encoding tests](../tests/x64_reuse.coil)
show these assignments with R14 as both input and destination.

For a verified straight-line function, use
`preserve::function_plan(target, f)?`. It returns
`(regs, frame, saved, kept)`. The first three fields have the same meaning
as in `registers::layout_for`, with the promoted registers removed from
the per-call masks. Call
`preserve::enter(code, target, f.params, regs, frame, kept)`
before emitting nodes. It reserves the aligned frame, saves preserved
registers and imports register and stack arguments. Both `preserve::enter`
and `stack::load_params(code, target, params, regs, frame)` now take the
parameter widths in place of a count. The latter handles external entry
only and no longer takes an `external` flag. Copy the result
to its ABI register **before** calling
`preserve::leave(code, target, frame, kept)`, then emit the return.
The shared graph emitter already handles these steps. See [x64.coil](../src/armature/x64.coil) and
[a64.coil](../src/armature/a64.coil) for complete implementations.
Package the output with [custom ELF flags](typed.md#custom-elf-flags)
or [a custom module](modules.md#custom-targets).

### Ending with a call

`Machine.tail` holds an optional `armature::machine::TailJump`. Graphs
with a [tail call](blocks.md#tail-calls) use the scalar path, so they need
the floating-point encoders below as well.

| Field | Contract |
| --- | --- |
| `leave(code, last)` | Do everything that `ret` does before its final instruction, such as popping a frame record, then call `last(code)` once. Use `leave_bare` if `ret` is a single instruction |
| `address(code, reg)` | Jump to the address in `abi.pointer`. The shared code never leaves it in a preserved register |
| `symbol(code, name)` | Jump to a named function and record the fixup |

If you wrap `ret` to undo what your entry sequence did, call
`m.leave_with(leave)` instead of assigning it. This updates the return and
the tail call together. Describe the same unwind states on both paths, and
restore the state of the function body after the jump, since other blocks
can follow. Windows recognizes an epilogue by its instructions. Put
nothing between the last `pop` or `add rsp` and the jump, and encode an
indirect jump with a REX.W prefix.

A named jump uses the same relocation as a named call. The image linker
and the object writers accept `JMP` and `B` in place of `CALL` and `BL`. On
RV64 the pair goes through T1 in place of RA.

## Floating-point encoders

The public `Backend` trait receives the complete verified scalar type
table. Before integer allocation, check whether `f.result` is
`Width::IndirectResult`, `ir::has_float(widths)` is true or
`ir::needs_scalar_nodes(f.nodes)` finds an indirect result call or
a local stack slot.
A target can reject these functions with `Error::Unsupported` or call
`armature::fp::emit_float(machine, target, f, widths)`. See
[`float_target` in the AArch64 implementation](../src/armature/a64.coil).

1. Build an `armature::convention::Convention` with the integer ABI,
   ordered floating argument registers, floating result register and a
   flag for floating overflow into unused integer registers. Use
   `classify(params, result)` for fixed scalar signatures. The returned
   `Signature` uses separate `Location::Integer` and `Location::Float`
   register numbers. `Location::Stack` counts bytes from the caller's
   SP before the call. `stack_bytes` rounds up to a full save word and
   excludes any further padding for call alignment.

   The last nine constructor arguments of `Convention` are
   `second_integer_result`, `second_float_result`, `buffer`,
   `mixed_return`, `stack`, `setup`, `bare`, `variadic` and `vectors`. Use
   `ArgumentStack::Words, None, None, Variadic::Unsupported, VectorRule::Unsupported`
   for a fixed word-based ABI without [variadic calls](calls.md#variadic-c-calls)
   or vectors in signatures. Provide the second integer return register
   or -1 to reject [two-word results](calls.md#two-word-integer-results).
   Classification returns `Location::IntegerPair(low, high)` for these
   results. The registers must be distinct. The mixed allocator keeps
   the first word in the integer bank and the second in the floating
   bank or their respective spill slots. The target's 64-bit `bits`
   and `to_bits` callbacks must preserve arbitrary bits. These results
   bypass the single-register `record_result` callback.

   For register banks sharing argument positions select
   `ArgumentStack::Positional`. Supply equally long integer and floating
   lists and disable floating overflow to integer registers. Each
   position reserves an eight-byte home slot even for shorter calls.
   The scalar scheduler leaves holes when moving floating arguments.
   See [Win64](../src/armature/win64.coil) for an example, including the
   choice of volatile scratch registers for inline vectors.

   For compact stack arguments select `ArgumentStack::Natural(access)`.
   The callback receives code, width, integer register, byte offset from
   SP and a store flag. Emit an access of exactly the declared width.
   Floating stack arguments use the existing FP memory callback. Spills
   and saved registers still use full words. To use this convention
   even on integer-only graphs, call `scalar_graph::lower_packed_with`
   with the same arguments as `lower_packed_for` and a final `true`.
   This conservatively uses the shared SIMD bank.

   For [forwarding wrappers](calls.md#forwarding-incoming-stack-arguments),
   the scalar emitter reads incoming word slots at
   `m.abi.entry_bytes + off` relative to entry SP. Include any return
   address on the stack in `entry_bytes`. The classifier includes
   positional home space in `off`. The call emitter adds the outgoing
   frame size once. If your setup callback pushes a frame record, include
   its size in `entry_bytes` and undo it on both returns and trap exits.

   Mixed scalar graphs can use `m.abi.preserved` for integer values live
   across loop calls. The emitter saves those registers above the shared
   frame, including any locals and private result storage. Its argument
   importer uses the total aligned displacement for both banks. Set
   `preserved` to an empty list to disable this choice. A target supplying
   `t.abi.setup` must also opt in to recording saves, as described below.

   If the ABI requires scalar classification but can lend extra vector
   registers in integer-only code, use
   `scalar_graph::lower_classified(machine, graph, types, target, unshared, pairs, packing)`.
   Supply the configured `FloatTarget` and an alternate range emitter
   with the same signature as `target.integer`. The latter handles the
   shared bank. The alternate handles `shared_fp == false` and may use
   the full volatile bank. Both must honor the same argument locations,
   frame and spill offsets. Use the same register masks in the packing
   callback and the corresponding emitter. The dispatcher checks the
   verified types again after scalar expansion, since a floating kernel
   can introduce scalar register use. See [Win64](../src/armature/win64.coil)
   and the [framed ELF targets](../src/armature/elf_unwind.coil).

   To record saves on a fixed-frame target, use
   `scalar_graph::lower_classified_with_saves` with the same arguments
   and a final `Some(new SaveMap(record, record_floats, forget, false, moved))`.
   Import `armature::fp::SaveMap`. The first two callbacks take
   `(int pc, readonly Vec<int> regs, int count, int distance)` and return
   `unit`.
   They report integer and floating registers, each only if the function
   saves some. They run after all stores and before incoming parameters
   move. `pc` is a byte offset from the function start. Read the first
   `count` entries of `regs`. Entry `i` holds the target register number
   saved at the caller's pre-call SP minus `distance` plus `8 * i`.

   A function can [save registers after an early return](design.md#saves-after-an-early-return).
   Blocks are emitted in graph order, so the saves may not hold in the
   next block. `forget(pc)` says that no register is saved from there on,
   and the other callbacks run again where the saves hold once more.

   Pass `true` instead of `false` if one unwind rule must describe the
   whole body. Then a function that calls anything without the saves keeps
   them from its start, and a trap saves the registers if necessary and
   leaves the frame in place. See [macOS](../src/armature/darwin_frames.coil).

   `moved` is `None`, or `Some` of a callback that takes a
   `readonly armature::Moves`. Without it, the driver emits a function again
   when an x86-64 jump needs more than one byte of distance. With it, the
   driver makes room in the finished code and calls `moved(moves)` once.
   Replace every offset that you recorded for this function by
   `moves.of(offset)`.

   Reset the recorded state in `setup` on each attempt, including branch
   retries. The common epilogue reloads these registers and releases the
   local frame before invoking `ret` or `trap`. Update the rules there and
   restore the body rules for subsequent blocks. See the [ELF example](../src/armature/elf_unwind.coil).
   Pass `None` or use `lower_classified` to keep fixed-frame targets on
   per-call saves.

   Some systems describe saved registers only in a fixed prologue. Set
   `t.abi.saves` to an `armature::convention::EntrySaves` for them and use
   `lower_classified`. `enter(code, integers, floats)` replaces `setup` in a
   function that saves registers. It stores the first `integers` registers of
   `m.abi.preserved` and the first `floats` of `t.preserved`. `leave` restores
   them after the frame is released, before a return or a tail call. `bytes`
   returns the stack space of `enter` that `m.abi.entry_bytes` does not
   include. It must keep the stack aligned. These saves are never in the frame, and they are
   not delayed on paths without calls. Traps don't restore them. See
   [the Windows prologue](../src/armature/win64_saves.coil).

   Targets with a separate integer fast path can use
   `scalar_graph::lower_banked`. Pass the arguments to `lower_packed_with`
   followed by `Some(unshared)`. With `scalar = false`, the dispatcher
   constructs a `FloatTarget` only when required. For example, a graph
   with aligned local storage needs the frame planner but can still use
   the alternate SIMD range emitter. Passing `None` preserves the
   conservative behavior of `lower_packed_with`.

   For straight-line code, `scalar_graph::bank_usage(nodes, widths)`
   returns two flags. The first indicates whether any value needs
   floating-point allocation. The second indicates whether to restrict
   inline SIMD to scratch registers. The flags differ for a final
   `Node::Words` joining two integers when no earlier value uses the FP
   bank. Recheck after expanding vector operations. Local slots and
   indirect results independently require scalar frame planning. See
   [the System V function emitter](../src/armature/x64.coil).

   For a fixed entry sequence, set `setup` to `Some(callback)` taking a
   `Code`. The scalar emitter calls it once before allocating locals.
   Include any stack adjustment in `Abi.entry_bytes`, restore it in the
   return and trap callbacks and set `Abi.link` to -1 if the prologue
   already saves the link. See [Darwin arm64](../src/armature/darwin.coil).

   A [leaf function that uses no stack](design.md#leaf-functions-without-a-frame-record)
   can do without this sequence. Set `bare` to `Some(new Bare(begin, steady))`
   from `armature::convention` to allow that. The emitter then calls
   `begin(code)` instead of `setup(code)`, and the return and trap
   callbacks must not undo a setup that did not run. Return false from
   `steady(node)` for each operation whose code moves the stack pointer,
   even for an instant. A function with such a node keeps its setup. With
   `None`, every function runs `setup`.

   Set `second_float_result` to the second floating return register
   or -1 to reject [double pairs](calls.md#two-double-struct-results).
   Classification returns `Location::FloatPair(first, second)`. Both
   registers must be distinct. The shared emitter transfers the first
   field through the integer bank and keeps the second in the floating
   bank. These moves use the same bit-preserving callbacks as integer
   pairs.

   For [mixed 64-bit results](calls.md#mixed-64-bit-struct-results), append
   a `convention::MixedReturn` policy after `buffer`. Use `Separate` for
   `Location::Mixed(integer, float)`, which identifies registers by type
   for either field order. Use `IntegerPair` for two integer registers in
   declaration order. This requires a valid `second_integer_result`.
   Use `Unsupported` to reject these signatures during classification.
   If calling `fp::scalar_result` directly, pass the nodes and all value
   widths of the returning block after the plan, and the classified
   `Signature.result` as its final argument. The shared function and graph
   emitters do this automatically.

   For [indirect results](calls.md#indirect-struct-results), supply
   `Buffer::FirstAndReturn` for a leading integer argument returned
   in the integer result register, `Buffer::First` for a leading
   argument with no return guarantee, or `Buffer::Dedicated(reg)` for a
   distinct volatile integer register outside the argument and scratch
   sets. Use `Buffer::Unsupported` for an unsupported ABI. The signature
   reports the destination as argument zero. Its integer result location
   carries the address after Armature restores it if necessary.

   `Buffer::DedicatedDoubles(reg)` adds support for [three- and
   four-double results](calls.md#three-and-four-double-results) and
   [float results](calls.md#float-struct-results) to the
   dedicated buffer convention. Choose this for an ABI like AAPCS64
   with a 16-byte aligned stack and the first three or four floating
   argument registers also used for returns. `Location::Doubles(n)`
   and `Location::Singles(n)` identify the sequence and field precision.
   Select `FloatResult::new(n, FloatReturn::Individual)?` from
   `armature::float_result` for this float convention. The other options
   `FloatingWords` and `IntegerWords` use the target's corresponding
   two-word return convention for three and four floats. All three
   policies use the existing F32Pair convention for two floats.
   The shared emitter schedules
   independent field writes as parallel copies to those registers.
   Reserve a floating scratch register outside the destination set for
   cycles. When addressable storage is required, the emitter initializes
   the dedicated integer register with a local address on entry. The
   caller saves its own destination before the call and copies the
   result there before restoring live registers. The other buffer
   conventions reject these register result markers.

   For [two-word integer arguments](calls.md#two-word-integer-arguments),
   `word_args::WordPlan::new(registers, policy, args)?` accepts the
   integer argument register count and a `LastRegister` policy. Use
   `Reuse` to leave a single remaining register for a later scalar,
   `Skip` to exhaust the bank or `Split` to pass the first word there.
   Split uses ordinary scalar placement, including floating overflow
   into integer registers. Reuse and Skip assume independent banks.
   The default is eight floating argument registers. Use
   `WordPlan::with_floats(registers, floats, policy, args)?` for another
   count. For [double pairs](calls.md#two-double-struct-arguments),
   Reuse and Skip apply to the final floating register too. Split sends
   both fields through the integer convention when the pair cannot fit.

   For [float struct arguments](calls.md#float-struct-arguments),
   `Reuse` packs two fields per FP slot with a final F32 for odd counts.
   `Skip` assigns one FP register per field when the group fits, otherwise
   it consumes the remaining FP registers as padding and packs the fields
   on the stack. `Split` uses FP registers only for a pair that fits and
   passes all other groups as integer words. The planner records the
   conversions so callers can work with individual F32 IDs.
   Use `WordPlan::natural(registers, floats, args)?` with
   `ArgumentStack::Natural` for the [Apple arm64 rule](modules.md#apple-silicon-struct-arguments-and-results).
   It uses Skip for both banks and preserves individual F32 slots for
   stacked homogeneous float groups.

   For [mixed 64-bit arguments](calls.md#mixed-64-bit-struct-arguments),
   `Reuse` requires a free register in each bank or places both fields
   on the stack. `Skip` treats the record as two integer words. `Split`
   uses both banks when possible and falls back to the integer convention
   when either bank is exhausted. If these rules do not fit a new ABI,
   provide a separate argument planner for that target.

   For [large records](calls.md#large-struct-arguments), classify the
   layout first, including any ABI exceptions. Use
   `large_args::LargeArgument::new(layout, passing)?` with
   `Passing::PrivateCopy` for a pointer to a private object or
   `Passing::Stack` for inline stack words. The latter requires
   `LastRegister::Reuse`. Its `Argument::StackWords(n)` reserves
   consecutive stack slots and leaves free integer registers for
   later scalar and two-word arguments.

   Use `Passing::HomogeneousDoubles` with `LastRegister::Skip` for
   AAPCS64 records containing only three or four doubles. The planner
   counts nested fields and array elements. It reserves the remaining
   floating registers when the group cannot fit, leaving the integer
   register sequence unchanged. Other passing modes continue to handle
   the same layout on System V and LP64D.

2. Build an `armature::fp::FloatTarget` with the convention, a volatile
   register mask including the argument and result registers, two distinct
   scratch registers outside the mask and the target stack pointer.
   Register numbers must be below 32. The shared allocator assigns live
   floating values using that mask. It reserves both scratches, reuses
   eight-byte slots and tracks the integer register file independently.
3. Supply the scalar copy, bidirectional register bit transfer, bit-pattern
   constant, precision conversion, arithmetic and memory callbacks. The
   width flag is true for F64 and packed two-field results. Supply
   `record_result(code, width, incoming)` after `direct`.
   This replaces the earlier `pair_result(code, incoming)` callback.
   Handle `F32Pair`, `I32F32` and `F32I32` in declaration order. The
   convention reports the internal packed location `Float(float_result)`
   for all three. When `incoming` is true, transfer the physical ABI
   result into that register immediately after a call, before restoring
   live registers. Otherwise transfer it to the ABI registers before
   returning. Keep the first field in the low 32 bits and preserve both
   bit patterns. See [mixed returns](calls.md#mixed-struct-results).

   When a block returns its final call's register record unchanged,
   the scalar emitter leaves the value in its ABI locations and skips
   both transfers. Keep `record_result` limited to representation changes.
   Stack cleanup and the function epilogue must preserve every ABI
   result register. Calls that return through storage still follow the
   target's buffer rules.

   After `integer`, supply `hooks` and then
   `choose(code, wide, dst, cond, yes, no)` to `FloatTarget`. The shared
   emitter reloads all three inputs before calling `choose`. Test the low
   32 bits of the integer register `cond` and copy the chosen FP register
   into `dst` without changing its bits. The destination can overlap an
   alternative. The flag `wide` is true for F64 and false for F32.

   The last argument, `preserved`, lists floating registers whose low 64
   bits survive calls, in the order to save them. Leave them out of the
   volatile mask, the scratches and the ABI registers. The emitter uses
   them for [values live across calls](calls.md#preserved-registers) in
   functions without vectors. Pass `[]` if there are none, or if the
   unwinder in use cannot restore them. Then pass `None` for `framed`, or
   `Some(new FramedSaves(multiple, move_all))` to keep the saved registers
   right below a frame record that `abi.setup` creates.
   `move_all(code, integers, floats, store)` stores or reloads both counts
   of registers. The emitter rounds each count up to a multiple of
   `multiple`, for example 2 for instructions that move a pair.

   Pass `None` for `hooks` for ordinary scalar lowering. To reserve private storage
   around non-packed calls, set `hooks` to `Some(new CallHooks(reserve,
   prepare, record, None))` from `armature::fp`. The emitter calls
   `reserve(name)` once per non-packed call in layout order, with an
   empty name for pointer calls. Return zero to skip that site or a
   positive count of eight-byte slots. After placing arguments it calls
   `prepare(code, machine, signature, base)`. The reserved slots start
   at word index `base` from SP, above the ABI argument area and below
   live-register saves. Preserve SP, arguments and the callee pointer.
   Finally `record(start, end)` receives the half-open byte range of
   the call. Reset any per-layout state in `abi.setup` for branch retries.
   See [ELF cleanup](modules.md#stack-arguments-and-indirect-calls)
   for a use of these callbacks.

   To read local values before argument placement, replace the final
   `None` with `Some(new CallUses(allocation, capture))`. In this mode
   `capture(code, machine, gp, words, base)` replaces `prepare`. The
   emitter now calls `reserve` for **every** call, including packed SIMD
   calls. Count them when matching reservations to graph nodes. The
   allocation graph must retain the input block order, IDs and original
   operands. Append extra local IDs only to call inputs for liveness.
   Never emit this extended argument list. The original graph determines
   the ABI and call instruction. When lowering can renumber values,
   legalize the allocation graph with `scalar_graph::legalize_classified`
   before assigning capture IDs. Remap the original calls to their new
   operands, removing private uses from the emitted graph. The ELF
   implementation in `cleanup_lower::restore_calls` also preserves the
   original indirect prototypes and call logs across this step.
   Read an integer value's location with
   `armature::calls::source(gp[id], words)` to adjust spilled values
   for the outgoing frame. Write only the reserved slots starting at
   `base` and preserve all argument sources. See
   [local owner cleanup](modules.md#release-a-local-owner-outside-the-argument-list).

   Put `local_address(code, dst, offset)` between `record_result` and
   `integer`. Compute the address of the fixed frame's stack pointer
   plus the byte offset in integer register `dst`, preserving all other
   live registers. Handle offsets from 0 to 4,072 in steps of eight.
   The planner reserves disjoint storage above spills. Keep distinct
   `StackSlot` and `AlignedSlot` instructions separate when optimizing,
   even for equal sizes. Set `abi.entry_bytes` to the space occupied
   on entry (eight for the x86-64 return address, zero for link-register
   targets). The planner uses this offset to align addresses relative to
   the caller's stack. Sixteen-byte locals require `abi.alignment` of
   at least 16 and a multiple of 16.

   Use `bits(code, wide, dst, src)` to move
   from integer to floating registers and `to_bits(code, wide, dst, src)`
   for the reverse. Preserve NaN payloads and follow the target ABI for
   upper bits of F32 and I32 results. For numeric conversion, implement
   `from_int(code, wide, long, ext, dst, src)`. The second flag selects
   I64 instead of I32. Interpret the input according to `ext` and round
   once to the destination precision. Implement the reverse direction with
   `saturate(code, wide, long, ext, dst, src)`. Here `wide` selects F64 input,
   `long` selects I64 output and `ext` selects the signed or unsigned
   [saturation range](floating.md#converting-floats-to-integers). Preserve
   live inputs and map NaN to zero. For `convert`, `wide` describes the
   destination precision. The source always has the other precision. The memory callback receives a floating register, integer
   base, signed byte displacement and store flag. Reserve any extra
   integer scratch registers outside the argument list. Arithmetic
   permits the result to overwrite the left input. A distinct right
   register survives until the operation.

4. For `unary(code, op, wide, dst, src)`, handle `Unary::FloatNeg`,
   `Unary::FloatAbs` and `Unary::Sqrt`. Allow the destination to alias
   the source. When registers differ, keep the input intact. Sign operations
   must preserve NaN payloads, including the signaling bit.
5. Supply a comparison callback with two floating inputs and an integer
   destination. Return a canonical Bool for every [predicate](floating.md#comparisons).
   Keep extra integer scratch registers outside the allocatable mask.
   The integer range callback receives a half-open range of value IDs
   and the occupied integer mask. It shares the integer emitter with
   ordinary functions. The two files share a stack frame with disjoint
   spill regions. Both use the same last-use analysis, including reads
   that produce a value in the other register file.

6. Provide `direct(code, machine, symbol)` to emit a call instruction
   and its relocation. Indirect calls use `machine.call`. The shared
   emitter classifies [outgoing arguments](calls.md#mixed-scalar-calls),
   writes stack slots and resolves integer register moves before copying
   any overflow floats into integer registers. Floating moves come last.
   The `copy` callback with `wide = true` must preserve the entire low
   64 bits, including boxed F32 values. Stack reloads use the stored width.
   The helper saves live registers from both files before placing arguments
   and captures the result before restoring those registers.

For a verified graph, use
`scalar_graph::lower_native(machine, graph, types, float_target, emit_nodes)`.
For by-value I128 arguments use `scalar_graph::lower_native_for` with
the same arguments followed by `Some(rule)`. This builds the policy
from the floating target's convention when wide values occur.
The dispatcher builds a `FloatTarget` lazily for graphs containing floating
values, indirect results or local storage. For custom allocation, check
`needs_scalar_graph(graph, types)` and use
`emit_scalar_graph(machine, target, graph, types)` when true.
`GraphCompiler` remains the integer-only helper. It does not split live
ranges, so functions under register pressure can be larger.

Both paths use `armature::branches::emit_layout` for jump placement,
range retries and trap exits. A `GraphBody` supplies the prologue,
instruction emission, result move and edge transfers. Its `instructions`
method takes a final `low` argument. A nonnegative ID identifies a wrapped
result that the overflow branch will emit. Skip that node while emitting
the block and retain its assigned location for both edges. A value of −1
means there is no deferred arithmetic.

Mixed graphs
schedule integer registers, spill slots and floating registers together
because a slot can hold different types in successive blocks. Preserve
all 64 bits for spill copies and cycle breaks, including F32 NaN boxing.
The shared scalar path assumes little-endian eight-byte slots and two
reserved integer scratch registers.

## Update a custom target

A list of changes that need an edit in a target, pass or frontend outside this
repository. Graphs built from `Graph`, `Block`, `Node`, `Edge` and `Exit`, and
passes of type `Graph -> Graph`, keep working.

### January 2027: callbacks read what they are given

A Coil function that can write a parameter may receive its own copy. The
callbacks of a target never write what they read, so their types now say it,
and compilation copies less.

- Write `readonly` before the type of each `Machine`, `Signature`, `Vec`,
  `Node`, `Kernel` and enum parameter of a callback. `Code` stays as it is.
  This applies to the callbacks of `Machine`, `FloatTarget`, `CallHooks`,
  `CallUses`, `Bare`, `SaveMap`, `ArgumentStack::Natural` and
  `Packing::Custom`. A function with an ordinary parameter is refused with
  E0107, and the message names the parameter.
- Helpers such as `stack::reload`, `stack::access` and `calls::integer_call`
  take readonly values, so a readonly parameter can be passed on.
- Replace `code.mark_call(log, key)` in a node emitter by `code.mark_key(key)`.
- `new SaveMap(...)` takes a fifth argument. Pass `None` to keep the old
  behavior, or a callback that [moves recorded offsets](#floating-point-encoders).
- `ir::call_inputs(node)` and `ir::variable_inputs(node)` return a
  `readonly Vec<int>`. Copy the IDs into a new vector before you append to it.
- An x86-64 encoder returns `armature::SHORT_JUMP - site` for a short forward
  jump, where it returned `-2 - site`.
- `pipeline::scalar_graphs(slots)` returns one pass instead of eight or nine.
  Use `scalar_graph_steps(slots)` to run or check them one at a time.

## Verifying a native target

Record the OS, architecture, ABI, CPU features, toolchain and revision for
each run. Distinguish object inspection, [emulated execution](differential.md)
and execution on the target OS and CPU. Report each capability separately.

- Before claiming native object support, link with the platform toolchain
  and run calls in both directions with C. Cover register and stack
  arguments, preserved registers and aggregate returns.
- For JIT support, load, relocate, invoke and release an image on that
  platform. Include calls to host functions and check the platform's
  executable memory and instruction cache requirements.
- For unwind support, walk a generated frame with the system unwinder.
  For exception cleanup, propagate an exception across that frame and
  verify that each cleanup runs once.
- For optional instructions, run on a CPU with the feature and exercise
  the baseline path without it. Record the optimization levels exercised
  and any checks skipped.

## Adding an object format

Use `armature::object::Unit::new(instruction_bytes, machine, emit,
emit_graph, patch_size)` to collect verified definitions in source
order. Supply the instruction alignment in bytes, the format's machine
number, and two callbacks returning `Result<Artifact, Error>` for a
function and graph respectively. The last callback takes the machine
number and a `Relocation`. Return its patch width in bytes or zero to
reject it. Check format-specific restrictions such as implicit addends
here. The unit checks ordering, overlap, alignment, bounds, names and
typed signatures before accepting a definition.

Wrap the unit in a format-specific module. Forward `declare`, `function`,
`graph`, `define` and `define_artifact` to the unit. Treat `unit.functions`
as read-only when writing the file. Each definition carries its original
symbol, UTF-8 name bytes, body and function-relative relocations. Apply
symbol decoration, file layout and relocation numbering in the writer.
See [Mach-O](../src/armature/macho.coil) for an example that reuses the
x86-64 emitters and converts explicit call addends to inline displacements.

For [pointer initializers](modules.md#initialize-pointer-fields), forward
`data_with_pointers` to the unit. Use `object::module_layout(functions,
segments)` with the segments in output symbol order. It indexes function
definitions, storage definitions and imports, including symbols referenced
only by data. Each `Segment.pointers` offset is already relative to the
section. ELF writes explicit addends in `.rela.data`. Supply the
[absolute relocation number](modules.md#custom-targets) through the
target descriptor when adding a new ELF machine.
For formats with implicit addends, call `segment.write_addends(out, base)`
after writing the bytes at file position `base` and emit the corresponding
absolute 64-bit relocation records.
