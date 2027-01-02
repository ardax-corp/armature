# Reading and writing memory

The [typed function](typed.md) and [block](blocks.md) APIs accept native
addresses in I64 values. The following program compiles a C-callable
`uint64_t increment(uint64_t *p)` to an x86-64 ELF object in memory.

```coil
use armature::Target;
use armature::ir::{Function, Width, Node, Binary, transform};
use armature::forward::forward_loads;
use armature::elf::typed_object;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let old = f.push(Node::Load(w, 0));
    let one = f.push(Node::Const(w, 1));
    let next = f.push(Node::Apply(Binary::Add, old, one));
    let _ = f.push(Node::Store(0, next));
    let observed = f.push(Node::Load(w, 0));
    f.output = observed;
    let optimized = transform(f, forward_loads)?;
    let object = typed_object(Target::SystemV64, "increment", optimized)?;
}
```

## Access rules

- `Node::Load(width, address)` reads one byte for [Bool](typed.md#booleans),
  four bytes for I32 or F32, eight for I64 or F64 and 16 for
  [I128](typed.md#128-bit-integers). See the
  [floating-point restrictions](floating.md#operations). A boolean load maps any nonzero
  byte to true. A boolean store writes exactly one byte, zero or one.
  Use the ordinary or offset forms for Bool. Narrow operations require
  I32 or I64.
- Use 16-byte alignment for I128. The built-in targets split each
  access into two non-atomic I64 operations, low word first. Reserve
  local space with `Node::AlignedSlot(16, 16)`.
- `Node::Store(address, value)` writes the width of the value. The node's
  result is the value written. Discarding that result preserves the write.
- Use the [offset forms](#constant-byte-offsets) for fields or fixed array
  indices. Compute variable addresses with I64 arithmetic. An I32 store
  leaves the following four bytes unchanged.
- The verifier checks address width and operand IDs. The caller must
  supply valid, naturally aligned memory with the required lifetime,
  extent and permissions. Generated code performs no bounds or null checks.
  The caller owns the buffers. Memory operations provide no reference
  counting, synchronization, volatile access or atomicity.

Accesses on the executed path observe earlier writes, including when two
different address IDs point to the same storage. A load with an unused
result may be eliminated. Do not rely on a read to trigger an external
side effect.

## Overlap-safe copies

`armature::copy::move_bytes(access)` returns a graph with three I64 inputs
(destination address, source address, signed byte count) and an I64 zero
result. Emit it once with `module.graph("shared_copy", graph)?` or
[inline it](blocks.md#inlining-direct-calls). It has no libc dependency.
For known short lengths, [expand small moves](small-moves.md) before inlining.
The [typed C interface](handoff.md#overlap-safe-moves-120) offers the same
semantics through one instruction.

The graph copies as if the source were saved first. It uses a backward
loop when the destination begins inside the source at a higher address.
All other distinct ranges use a forward loop. The working space is
constant. A nonpositive count or identical addresses cause no accesses.
Otherwise the caller must supply valid readable and writable ranges.

Choose `Access::AlignedWords` for portable code. It uses eight-byte
transfers when both cursors start aligned and falls back to bytes for
other alignments. `Access::UnalignedWords` also uses eight-byte transfers
on unaligned addresses. Only use it on targets and memory that permit
such accesses. Both modes copy the last partial chunk byte by byte.

## Atomic word operations

Use `armature::atomics::atomic_helpers(arch, helpers)` to generate an
ELF, Mach-O or COFF object containing just the C-callable functions you
request. Pass a nonempty vector of `(Operation, string)` pairs with
distinct, nonempty symbol names. The result is a
`Result<Vec<byte>, string>`. Link the object once per program. The helpers
need no external library. They are separate calls, so callers pay the
ordinary [call cost](calls.md). The optimizer treats them as observable
calls even when the previous value is unused.

| Function | I64 arguments in order | Effect |
|---|---|---|
| Compare-exchange | address, expected, desired | Replace the word only if it equals expected. Retry a lost reservation. |
| Fetch-add | address, delta | Add modulo 2⁶⁴. |
| Exchange | address, desired | Replace the word unconditionally. |
| [Fetch-and, fetch-or, fetch-xor](atomic-bits.md) | address, mask | Combine the word with the mask using AND, OR or XOR. |

All return the **previous word** and are sequentially consistent. For
compare-exchange, equality between the return value and expected indicates
success. Use an eight-byte aligned, live, writable word in normal shared
memory. All concurrent accesses to the same word must be atomic. Never mix
ordinary IR loads or stores with concurrent atomic updates.

```coil
use armature::atomics::{Operation, atomic_helpers};

fn main() {
    let object = atomic_helpers("aarch64", [(Operation::Exchange, "exchange_word")])?;
}
```

The example emits `uint64_t exchange_word(uint64_t *address, uint64_t desired)`.
Call it from C or use `Node::Direct` with two I64 inputs and an I64 result.
The target is independent of the build machine.

For the existing [Coil host bindings](coil.md#link-atomic-word-operations),
`atomic_object(arch, cas_name, add_name)` still emits only
`Operation::CompareExchange` and `Operation::FetchAdd`, in that order.
The [direct Coil producer](direct-memory.md#atomic-words) uses the same two helpers.

| Target | Implementation |
|---|---|
| `x86_64`, `x86_64-macos` | Locked CMPXCHG (including bitwise retry loops), locked XADD and memory XCHG with System V registers |
| `x86_64-windows` | Locked CMPXCHG (including bitwise retry loops), locked XADD and memory XCHG with Windows x64 registers |
| `aarch64`, `aarch64-macos` | LDAXR and STLXR loops without an LSE requirement |
| `aarch64+lse`, `aarch64-macos+lse` | One CASAL, LDADDAL, SWPAL, LDCLRAL, LDSETAL or LDEORAL, for [CPUs with LSE](cpu-features.md) |
| `riscv64+a` | LR.D.AQRL and SC.D.RL loop, AMOADD, AMOSWAP, AMOAND, AMOOR and AMOXOR with .D.AQRL |
| `loongarch64` | LL.D and SC.D with DBAR for compare-exchange, ordered AM*_DB.D instructions for the other five operations |

These helpers are leaf functions. They preserve the stack pointer and
do not need a frame. Pass C symbol names without a leading underscore
on macOS. Use 64-bit integer types for expected values, new values,
deltas and results on every platform, including Windows where C `long`
is 32 bits.

The RISC-V helper requires the A extension. The ordinary `riscv64`
profile is rejected for helper generation. The linker merges the helper's
architecture attributes into the final executable.

An address that is not a multiple of eight is outside the contract. AArch64
and RV64 can fault on it. On x86-64 an access that crosses a cache line is
slow, and Linux can be configured to reject it. The helpers do not check.
Run `scripts/check-atomic-exchange.sh --cross` to test all six helpers. The [native test](../tests/atomic_contention.c) checks that
contending threads each receive a distinct previous word, that words on
either side stay unchanged, and that the sequentially consistent order holds
between two words.

## Local stack storage

`Node::StackSlot(bytes)` produces an I64 address of uninitialized
storage aligned to eight bytes. Use it for local arrays, writable
copies and [indirect results](calls.md#indirect-struct-results).
When a callee requires stricter alignment, use
`Node::AlignedSlot(bytes, alignment)`. Both arguments are in bytes.
For example, `f.push(Node::AlignedSlot(16, 16))` reserves space for
one C `__int128` passed by pointer. Alignment 8 is equivalent to
`StackSlot`. Other alignments besides 8 and 16 are rejected.

This function calls a C factory and reads the last
field of the returned struct.

```c
struct triple { uint64_t x, y, z; };
typedef struct triple (*factory)(uint64_t);
extern uint64_t last(factory make, uint64_t seed);
```

```coil
use armature::ir::{Function, Node, Prototype, Width, generate};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let dst = f.push(Node::StackSlot(24));
    let proto = new Prototype([w, w], Width::IndirectResult);
    let _ = f.push(Node::Indirect(0, [dst, 1], proto));
    f.output = f.push(Node::LoadAt(w, dst, 16));
    let code = generate(new SystemV(), f)?;
}
```

- The byte count is a positive compile-time integer. Use
  `Node::StackSlot(layout.size())` for records aligned up to eight
  bytes and `Node::AlignedSlot(layout.size(), 16)` for records with
  I128 fields.
  Initialize each field before reading it and stay within the requested
  extent. The verifier checks the size, not memory access bounds.
- Each live slot instruction owns a distinct object for one function
  invocation. Loop iterations reuse its address and contents. A pointer
  can cross block edges or be passed to a synchronous callee. Never
  return the pointer or let a callee retain it beyond the invocation.
- A dead slot consumes no space. Each live size rounds up to its
  requested alignment. The largest block spill area comes first,
  followed by all eight-byte locals, then all 16-byte locals.
  The planner inserts up to eight bytes between groups, accounting
  for x86-64's return address. The frame rounds up to 16 bytes on
  built-in targets. A single 16-byte object aligned to 16 needs
  32 bytes on x86-64 and 16 on AArch64 and RV64.
  Built-in targets return `Error::FrameLimit` when the fixed frame
  exceeds 96 KiB (98,304 bytes). A 64 KiB buffer leaves up to 32 KiB
  for spills, saved registers, private results, padding and other locals.
  Pass larger buffers by address.

### Large frames and guard pages

A stack allocation of at least 2 KiB touches memory 2 KiB below the
starting stack pointer, at intervals of at most 4 KiB thereafter, and at
the bottom of the allocation. These probes let a guard page catch
overflow. They do not ensure that the thread has enough stack for
recursion, callees or temporary call storage. Size the thread stack for
the deepest call chain. Enable unwind tables on the object writer to
walk through generated frames.

The [limit checks](differential.md#representable-limits) cover every frame
size around the immediate boundaries. See [the large-frame example](../testing/large_frames.coil). Run
`scripts/check-graph-runtime.sh large_frames --cross` on Linux to test
a stack walk, a protected page and a spill-heavy call on all three CPUs.

## C structs and arrays

Use `armature::layout::Layout` to access naturally aligned C structs through
an I64 pointer on the three built-in Linux targets. The layout is computed
during compilation using the target's LP64 storage rules. It does not depend
on the host. This example builds the body of `double read_sample(const struct batch *p)`.

```c
struct sample { short increment; double value; _Bool active; };
struct batch { unsigned int tag; struct sample samples[3]; };
```

```coil
use armature::layout::Layout;
use armature::ir::{Extension, Function, Narrow, Width};

fn main() {
    let increment = Layout::small(Narrow::Half, Extension::Signed);
    let value = Layout::scalar(Width::F64);
    let active = Layout::scalar(Width::Bool);
    let sample = Layout::record([increment, value, active])?;
    let batch = Layout::record([Layout::scalar(Width::I32), sample.array(3)?])?;
    let f = Function::new([Width::I64], Width::F64);
    f.output = f.push(batch.load(0, [1, 2, 1])?);
}
```

The path `[1, 2, 1]` means field 1 of the batch, element 2 of the array,
then field 1 of the sample. All indices start at zero. Each sample has
size 24 and alignment 8. The batch places the array at byte 8. The
selected double is at byte 64, computed as 8 + 2 × 24 + 8. The emitted
IR is a single `Node::LoadAt(Width::F64, 0, 64)`.

| Operation | Meaning |
| --- | --- |
| `Layout::scalar(w)` | Use Bool for C `_Bool`, I32, I64 or I128 for integer storage, F32 or F64 for floating point, and I64 for pointers |
| `Layout::small(n, ext)` | Use one byte or a halfword, with signed or unsigned extension to I32 on load |
| `Layout::record(fields)?` | Snapshot members in declaration order, aligning each member and rounding total size up to the largest alignment |
| `item.array(count)?` | Fixed array with stride `item.size()`, storing one layout regardless of count |
| `item.size()`, `item.alignment()` | Size including tail padding and required base alignment in bytes |
| `item.resolve(path)?` | Return the byte offset and selected layout. An empty path selects the root |
| `item.offset(path)?` | Return just the byte offset |
| `item.load(base, path)?` | Build a scalar load from the pointer value ID and a compile-time path |

For writes, use `Node::StoreAt(base, item.offset(path)?, value)` with a
value of the field's exact type. Use `StoreNarrowAt` for byte and halfword
integers. The IR verifier sees the resulting memory operation and cannot
check it against the original C definition. For a runtime array index,
multiply the I64 index by the element size and add it to the base pointer.
The [linked example](../examples/floating.coil) updates a nested double
using a signed halfword, with [C checks](../tests/floating.c).

Layout operations return `LayoutError` on empty records, nonpositive
counts, signed 64-bit size overflow, invalid paths or loads of whole
aggregates. `InvalidIndex(depth, index)` identifies the failing path
component. `load` returns `OffsetTooLarge` beyond the signed 32-bit
displacement range. Use `offset` and explicit pointer arithmetic there.

Packed and over-aligned structs, unions, flexible arrays and bit-fields are
outside this API. See [small structs by value](calls.md#small-structs-by-value)
to pass or return an integer-only struct of up to eight bytes.
[Two-word arguments](calls.md#two-word-integer-arguments) and
[results](calls.md#two-word-integer-results) support integer records
of 9 through 16 bytes. `Layout::scalar(Width::I64Pair)` describes two
full I64 words with size 16 and alignment 8. `Layout::scalar(Width::F64Pair)`
uses the same size and alignment for two F64 fields. `Width::I64F64`
and `Width::F64I64` describe 16-byte records aligned to 8 bytes with
the integer and double in the indicated order. Access each pair's
fields separately at offsets 0 and 8. An I128 field has size
16 and alignment 16. Records containing I128 are supported in memory
only. The by-value record helpers reject them. Use the original C layout
for a shorter or less aligned record. For [indirect results](calls.md#indirect-struct-results)
use the actual record layout to size the output buffer. The signature
marker describes only the address.
`Width::F32Pair`, `Width::I32F32` and `Width::F32I32` layouts have size 8
and alignment 4. A whole-record
load or store uses one 64-bit access and requires 8-byte alignment.
For ordinary C pointers with only 4-byte alignment, access the two
32-bit fields separately at offsets 0 and 4.

[Float wrappers and pairs](calls.md#floating-point-structs) use separate ABI rules.

## Constant byte offsets

Use an `At` operation to access a field relative to an I64 pointer. Put the
signed byte offset immediately after the base ID. The offset is a literal,
so it does not consume a value ID or a register in the IR. The verifier
accepts −2,147,483,648 through 2,147,483,647 inclusive and otherwise
returns `Error::InvalidOffset(id, offset)`. Use an I64 constant and
`Binary::Add` for larger distances. The effective address must be valid
and aligned for the access. The caller can supply a pointer into a buffer
and use negative offsets to reach earlier fields.

| Operation | Effect |
| --- | --- |
| `LoadAt(w, p, off)` | Load a scalar from p + off |
| `StoreAt(p, off, v)` | Store the full width of v and return v |
| `LoadNarrowAt(size, ext, w, p, off)` | Read a byte or halfword and extend it to w |
| `StoreNarrowAt(size, p, off, v)` | Store the low byte or halfword and return the full v |

The original operations remain available and use offset zero. For
example, this function reads the previous word and copies its low
halfword into the next word. Its C signature is
`uint64_t copy_field(uint64_t *middle)`. Pass the address of the
middle element of a writable three-word array.

```coil
use armature::ir::{Function, Width, Node, Narrow, generate};
use armature::a64::Aapcs;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let previous = f.push(Node::LoadAt(w, 0, -8));
    f.output = f.push(Node::StoreNarrowAt(Narrow::Half, 0, 8, previous));
    let bytes = generate(new Aapcs(), f)?;
}
```

| Target | Single-instruction addressing |
| --- | --- |
| x86-64 | Signed 8-bit displacement where possible, signed 32-bit otherwise |
| AArch64 | 0 through 4095 times the access size in steps of that size, or −256 through 255 bytes unscaled |
| RV64 | −2048 through 2047 bytes |

For other valid offsets AArch64 and RV64 compute an adjusted base using
reserved scratch registers. These choices do not depend on host features.

## Indexed array access

For an eight-byte element behind a 16-byte header, shift the I64 index
left by three, add the array address, and use a byte displacement of 16.
This example generates the System V x86-64 instructions
`mov rax, [rdi + rsi*8 + 16]` and `ret` (six bytes total).

```coil
use armature::graph::{Block, Exit, Graph, generate_graph, transform_graph_many};
use armature::ir::{Binary, Node, Width};
use armature::loops::reorder;
use armature::pipeline::scalar_graphs;
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let b = Block::new([w, w]);
    let k = b.push(Node::Const(w, 3));
    let bytes = b.push(Node::Apply(Binary::Shl, 1, k));
    let address = b.push(Node::Apply(Binary::Add, 0, bytes));
    b.exit = Exit::Return(b.push(Node::LoadAt(w, address, 16)));
    let g = transform_graph_many(new Graph([b], w), scalar_graphs(false))?;
    let code = generate_graph(new SystemV(), reorder(g))?;
    let _ = code.len();
}
```

Selection runs during allocation, including when you omit the optional
scalar passes. It handles scalar loads and stores, including narrow
accesses, with byte scales 1, 2, 4 and 8. Use the index directly for
scale 1. Keep the shift, addition and access adjacent. A constant add
or subtract immediately before the access can also contribute to the
signed 32-bit displacement. The combined address wraps at 64 bits.
Check array bounds before the access if your language requires it.

Shared pointers, watched intermediates and unsupported patterns can
keep separate arithmetic instructions. AArch64 can use register-offset
addressing when the scale and displacement allow it, or a shifted add
followed by a memory operation. On RV64, opt into [Zba](riscv64.md)
only when the destination supports it. Baseline RV64 keeps ordinary
arithmetic. Memory passes still see the original pointer IDs and offsets.

### Share an index between accesses

`a[i] + b[i]` needs the offset of element `i` twice. After [value
reuse](typed.md#reusing-common-subexpressions) both additions read one
shift, so neither access can contain it. `addresses::repeat_addresses`
gives each access its own copy of the arithmetic again, which then costs no
instruction.

```coil
use armature::addresses::{address_form, repeat_addresses};
use armature::dead::remove_dead_values;
use armature::graph::{Block, Exit, Graph, generate_graph, transform_graph_many};
use armature::ir::{Binary, Node, Width};
use armature::targets::{PlatformAbi, TargetSpec};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let b = Block::new([w, w, w]);
    let k = b.push(Node::Const(w, 3));
    let offset = b.push(Node::Apply(Binary::Shl, 2, k));
    let p = b.push(Node::Apply(Binary::Add, 0, offset));
    let q = b.push(Node::Apply(Binary::Add, 1, offset));
    let x = b.push(Node::Load(w, p));
    let y = b.push(Node::Load(w, q));
    b.exit = Exit::Return(b.push(Node::Apply(Binary::Add, x, y)));
    let form = address_form(TargetSpec::baseline(PlatformAbi::LinuxSystemV));
    let g = transform_graph_many(
        new Graph([b], w),
        [fn (Graph g) use (form) => repeat_addresses(g, form), remove_dead_values],
    )?;
    // Both loads contain rdx*8.
    let _ = generate_graph(new SystemV(), g)?;
}
```

`address_form(spec)` describes what an access of the target can contain.

| Target | Form | Contents |
| --- | --- | --- |
| x86-64 | `Form::Scaled` | An index times 1, 2, 4 or 8 and a displacement |
| AArch64 | `Form::Sized` | An index times 1 or the size of the access, without a displacement |
| RV64, also with Zba | `Form::Plain` | No index. The pass returns the graph unchanged |

The pass repeats only what accesses of the same block read, so the copy in
a register disappears. A sum or product that something else reads stays
where it is. Run it after every pass that merges equal values, and
`remove_dead_values` after it. Both [optimization
levels](pipeline.md#start-from-an-optimization-level) do. Multiply by 2, 4
or 8 if you prefer, since [division reduction](typed.md#reducing-scalar-division-by-constants)
turns it into the shift.

### Share a base between neighbouring elements

`a[i - 1]`, `a[i]` and `a[i + 1]` have three indices, but only one if the
constants leave the product:

```text
p + (i + 1) * 8     →     (p + i * 8) + 8
```

`index_offsets::separate_offsets` rewrites loads and stores this way, and the
last part becomes the displacement of the access. It looks through sums,
differences and products with a constant, as in `p + (i * 2 + 1) * 4` for the
second field of a pair. All of this wraps at 64 bits, so the address is the
same.

Pass the form of the target. x86-64 contains index and displacement in one
access, and RV64 has no index that a sum could lose. AArch64 has accesses with
an index or with a displacement, so there the pass compares both versions of a
block and only changes it if that takes fewer instructions.

Run the pass before those that merge equal values, and `remove_dead_values`
after it. Both levels do. On x86-64 a linked list of pairs in the
[kernels](kernels.md) takes 20% fewer instructions and a hash table 13% fewer.
`separate_offsets_tracked` gives a new operation the position of its access.

## Bytes and halfwords

Use `Node::LoadNarrow(size, extension, width, address)` to read a
`Narrow::Byte` (8 bits) or `Narrow::Half` (16 bits). All three native targets
are little endian. Choose `Width::I32` or `Width::I64` for the result.
`Extension::Signed` copies the sign bit into the high bits.
`Extension::Unsigned` fills them with zeros. For example, reading byte
0xff yields -1 with signed extension and 255 with unsigned extension.

For a value already in an I32 register, use
`armature::chunks::extend_narrow(sink, value, size, extension)`.
It appends integer operations to a function, block or SSA builder and
returns an I32 value ID. For example, `Narrow::Half` and
`Extension::Signed` turn 0x1234ffff into -1 without accessing memory.

`Node::StoreNarrow(size, address, value)` writes the low 8 or 16 bits
of an I32 or I64 value. The node returns the **original value** at its
original width. To use the truncated result, load the field again with
the desired extension.

This example emits `int64_t put_byte(uint8_t *p, uint32_t v)`. Calling
it with 511 writes 0xff and returns -1.

```coil
use armature::Target;
use armature::ir::{Node, Function, Width, Narrow, Extension, Conversion};
use armature::elf::typed_object;

fn main() {
    let f = Function::new([Width::I64, Width::I32], Width::I64);
    let _ = f.push(Node::StoreNarrow(Narrow::Byte, 0, 1));
    let field = f.push(Node::LoadNarrow(Narrow::Byte, Extension::Signed, Width::I32, 0));
    let result = f.push(Node::Convert(Conversion::SignExtend, field));
    f.output = result;
    let object = typed_object(Target::Aapcs64, "put_byte", f)?;
}
```

See [examples/narrow.coil](../examples/narrow.coil) for a function
combining all eight size, extension and result width combinations.

## Optimization and backend support

If your frontend already builds `p + k`, `k + p` or `p - k` with an I64
constant, run `fold_offsets` before forwarding loads. The pass looks
through one arithmetic operation per access, combining the constant with
any existing displacement if the sum fits the signed 32-bit range.
It keeps value IDs intact so other uses of the pointer still work.
Code generation skips dead arithmetic. Use `remove_unused` if you also
want to compact the function for subsequent passes.

```coil
use armature::ir::{Function, Width, Node, Binary, transform, generate};
use armature::offsets::fold_offsets;
use armature::rv64::Lp64d;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let stride = f.push(Node::Const(w, 16));
    let field = f.push(Node::Apply(Binary::Add, 0, stride));
    f.output = f.push(Node::Load(w, field));
    let folded = transform(f, fold_offsets)?;
    let bytes = generate(new Lp64d(), folded)?;
}
```

For graphs, use `transform_graph(g, fold_graph_offsets)?` with
`armature::offsets::fold_graph_offsets`. Each block is optimized
independently, preserving its exit and edge arguments.
Use `armature::offsets::fold_graph_offsets_tracked` in a
[source-mapped pipeline](pipeline.md#preserve-source-positions-through-optimization).
The folded access keeps the load or store's location. A later dead-value
pass can discard unused address arithmetic and its source positions.

### Forward repeated loads

Use `armature::forward::forward_loads` with `transform` for straight-line
functions, as in the increment example above. The pass uses the same
eight-entry cache as [graph load forwarding](graph-forward.md). It
reuses a load or full-width store result when the base value, byte
offset and type match. If a forwarded load supplies a pointer, later
accesses use its replacement as the base.

For example, after reading a signed halfword at offset 0, a byte write
at offset 2 leaves both bytes intact. A second signed halfword read can
reuse the original result. A byte write at offset 1 would invalidate it.
Narrow reads must match in size, sign extension and result width. Narrow
stores return the original input, which may exceed the stored range,
so they cannot supply a subsequent read.

A write through a different base can alias any cached location. The
pass preserves entries for distinct direct stack slots when both
accesses fit within their slots. [Calls](calls.md), atomic helpers and
buffer kernels clear the cache. The pass preserves all writes.
Run [dead-store elimination](dead-stores.md) separately to remove
overwritten writes to private slots.

### Preserve writes in a custom target or pass

When implementing a custom target or a pass, keep all reachable stores
and their inputs. `last_uses` marks a store with no result users by setting
its last use to its own ID. `remove_unused` retains those stores and
renumbers both operands. Use `armature::passes::remap_node(node, ids)`
to translate operand IDs through a value map while preserving literal offsets. An external target that cannot emit these nodes
should return `Error::Unsupported`.

[examples/memory.coil](../examples/memory.coil) emits an object with 32-bit
and 64-bit accesses. Its C signature is
`uint64_t update_words(uint64_t *a, uint64_t *b)`. Supply one readable
and writable word at `a` and three at `b`. The two regions can overlap.

```sh
coil --root ../coil-stdlib/src examples/memory.coil -- aarch64 > memory.o
readelf -Ws memory.o
```
