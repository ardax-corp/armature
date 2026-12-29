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

- `Node::Load(width, address)` reads four bytes for I32 or eight for I64.
- `Node::Store(address, value)` writes the width of the value. The node's
  result is the value written. Discarding that result preserves the write.
- Both arguments to a store are value IDs. For a field or array element,
  compute an I64 address with `Binary::Add` and a byte offset. An I32
  store leaves the following four bytes unchanged.
- The verifier checks address width and operand IDs. The caller must
  supply valid, naturally aligned memory with the required lifetime,
  extent and permissions. Generated code performs no bounds or null checks.
  The caller owns the buffers. Memory operations provide no reference
  counting, synchronization, volatile access or atomicity.

Accesses on the executed path observe earlier writes, including when two
different address IDs point to the same storage. A load with an unused
result may be eliminated. Do not rely on a read to trigger an external
side effect.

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

The optional `armature::forward::forward_loads` pass for straight-line
functions reuses the most recent memory value when the address ID and
width match. In the example above, the returned value comes from the store.
A store through any other ID replaces the tracked value, since that address
could overlap the earlier one. At most one full-width location is tracked. Narrow loads always read
memory when their result is live. A narrow store invalidates the tracked
location even if the addresses have different IDs. [Calls](calls.md)
also invalidate all tracked memory values.

When implementing a custom target or a pass, keep all reachable stores
and their inputs. `last_uses` marks a store with no result users by setting
its last use to its own ID. `remove_unused` retains those stores and
renumbers both operands. An external target that cannot emit these nodes
should return `Error::Unsupported`.

[examples/memory.coil](../examples/memory.coil) emits an object with 32-bit
and 64-bit accesses. Its C signature is
`uint64_t update_words(uint64_t *a, uint64_t *b)`. Supply one readable
and writable word at `a` and three at `b`. The two regions can overlap.

```sh
coil --root ../coil-stdlib/src examples/memory.coil -- aarch64 > memory.o
readelf -Ws memory.o
```
