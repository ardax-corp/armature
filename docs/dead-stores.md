# Removing overwritten stack writes

Use `armature::dead_stores::remove_dead_stores` with `ir::transform` on
a typed function. For a graph, use `remove_dead_graph_stores` with
`graph::transform_graph`. Both passes are optional. They preserve the
function signature and graph structure and can change local value IDs.

The eight-byte store below overwrites the first two bytes before the
load can observe them. Removing the earlier halfword store still leaves
its full original input available to the XOR.

```coil
use tests::assert;
use armature::ir::{Binary, Extension, Function, Narrow, Node, Width, transform};
use armature::dead_stores::remove_dead_stores;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let p = f.push(Node::StackSlot(8));
    let old = f.push(Node::StoreNarrow(Narrow::Half, p, 0));
    let _ = f.push(Node::Store(p, 1));
    let read = f.push(Node::LoadNarrow(Narrow::Half, Extension::Unsigned, w, p));
    f.output = f.push(Node::Apply(Binary::Xor, old, read));

    let out = match transform(f, remove_dead_stores) {
        Ok(result) => result,
        Err(_) => { raise "invalid function"; },
    };
    assert!(out.nodes.len() == 4);
    assert!(out.nodes[3] == Node::Apply(Binary::Xor, 0, 4));
}
```

Several smaller writes can also cover a larger store. For example,
after an I64 write at offset 8, I32 writes at offsets 12 and 8 replace
all eight bytes in either order. Two I32 writes at offset 12 alone
leave the low four bytes observable, so the I64 write stays.

## Choosing the pass

This pass handles narrow accesses and mixed views of the same bytes.
It leaves the final store and all loads in place. If all fields have
stable types and offsets, [slot promotion](typed.md#promoting-stack-fields-to-ssa)
can eliminate the storage completely. Follow dead-store elimination with
`passes::remove_unused` or `dead::remove_dead_values` to remove unused
computations that produced discarded values.

## Keeping source positions

Use `armature::dead_stores::remove_dead_graph_stores_tracked` with
[`places::transform` or `inline_debug::optimize`](pipeline.md#preserve-source-positions-through-optimization).
A removed store loses its source key even if a later instruction uses
its result. The result then refers to the original input. Surviving
writes and the block exit retain their own keys.

For example, suppose a block allocates a slot, writes it twice and
returns the first write's value. With keys `[11, 12, 13, 14]`, deleting
the first write yields `[11, 13, 14]`. To discard unused calculations
in the same pipeline, follow this pass with
`armature::dead::remove_dead_values_tracked`.

## Safety and cost

- Only direct, constant-offset accesses to `StackSlot` or `AlignedSlot`
  in the defining block qualify. The [memory rules](memory.md#access-rules)
  still apply. The caller must guarantee alignment and valid memory.
- Exposing the slot address anywhere in the block cancels all removals
  for that slot. Examples include pointer arithmetic, storing the address,
  passing it to a call and sending it along a graph edge. An out-of-bounds
  or misaligned offset also disqualifies the slot.
- A store becomes redundant once later stores to that slot cover every
  byte of its original range. A read overlapping any part of that range
  before full coverage ends the search, even if it only reads bytes
  already replaced. Calls, including atomic helpers, vector kernels and
  unknown-address accesses stop the search for all slots. No rewrite
  crosses a block boundary or a trap.
- Each pending store uses a mask with one bit per byte, up to 16 bytes.
  Each access checks at most eight pending stores. Evicting an older
  candidate can miss an optimization. Workspace scales with the number
  of local values, independent of slot sizes. Blocks without a slot
  followed by at least two stores skip the analysis.

## Execution tests

Run `scripts/check-dead-cover.sh --cross` with Clang, LLD and QEMU on
Linux x86-64. The [fixture](../testing/dead_cover.coil) checks single
and combined overwrites, overlapping reads, call barriers and a
[15-byte stack copy](small-moves.md) that must preserve byte 16.
The C harness checks all 65,536 halfword values on x86-64, AArch64
and RV64. Omit `--cross` for native execution only.
