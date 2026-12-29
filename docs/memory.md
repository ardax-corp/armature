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

## Optimization and backend support

The optional `armature::forward::forward_loads` pass for straight-line
functions reuses the most recent memory value when the address ID and
width match. In the example above, the returned value comes from the store.
A store through any other ID replaces the tracked value, since that address
could overlap the earlier one. At most one memory location is tracked.

When implementing a custom target or a pass, keep all reachable stores
and their inputs. `last_uses` marks a store with no result users by setting
its last use to its own ID. `remove_unused` retains those stores and
renumbers both operands. An external target that cannot emit these nodes
should return `Error::Unsupported`.

[examples/memory.coil](../examples/memory.coil) emits an object with both
access sizes. Its C signature is
`uint64_t update_words(uint64_t *a, uint64_t *b)`. Supply one readable
and writable word at `a` and three at `b`. The two regions can overlap.

```sh
coil --root ../coil-stdlib/src examples/memory.coil -- aarch64 > memory.o
readelf -Ws memory.o
```
