# Reading and writing caller memory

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
  four bytes for I32 or F32 and eight for I64 or F64. See the
  [floating-point restrictions](floating.md#operations). A boolean load maps any nonzero
  byte to true. A boolean store writes exactly one byte, zero or one.
  Use the ordinary or offset forms for Bool. Narrow operations require
  an integer width.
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

## Bytes and halfwords

Use `Node::LoadNarrow(size, extension, width, address)` to read a
`Narrow::Byte` (8 bits) or `Narrow::Half` (16 bits). All three native targets
are little endian. Choose `Width::I32` or `Width::I64` for the result.
`Extension::Signed` copies the sign bit into the high bits.
`Extension::Unsigned` fills them with zeros. For example, reading byte
0xff yields -1 with signed extension and 255 with unsigned extension.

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

The optional `armature::forward::forward_loads` pass for straight-line
functions reuses the most recent memory value when the base ID, byte offset
and width match. In the increment example, the returned value comes from the store.
Every full-width store replaces the tracked value. Different offsets
or different base IDs can still describe overlapping byte ranges. At most one full-width location is tracked. Narrow loads always read
memory when their result is live. A narrow store invalidates the tracked
location even if the addresses have different IDs. [Calls](calls.md)
also invalidate all tracked memory values.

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
