# Removing overwritten stack writes

Use `armature::dead_stores::remove_dead_stores` with `ir::transform` on
a typed function. For a graph, use `remove_dead_graph_stores` with
`graph::transform_graph`. Both passes are optional. They preserve the
function signature and graph structure and can change local value IDs.

In this example the first write to the low two bytes is redundant. A
later write covers the same bytes before the read. The first store's
result still contributes the full original input to the XOR.

```coil
use tests::assert;
use armature::ir::{Binary, Extension, Function, Narrow, Node, Width, transform};
use armature::dead_stores::remove_dead_stores;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let p = f.push(Node::StackSlot(8));
    let old = f.push(Node::StoreNarrow(Narrow::Half, p, 0));
    let _ = f.push(Node::StoreNarrowAt(Narrow::Half, p, 0, 1));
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

## Choosing the pass

This pass handles narrow accesses and mixed views of the same bytes.
It leaves the final store and all loads in place. If all fields have
stable types and offsets, [slot promotion](typed.md#promoting-stack-fields-to-ssa)
can eliminate the storage completely. Follow dead-store elimination with
`passes::remove_unused` or `dead::remove_dead_values` to remove unused
computations that produced discarded values.

## Safety and cost

- Only direct, constant-offset accesses to `StackSlot` or `AlignedSlot`
  in the defining block qualify. The [memory rules](memory.md#access-rules)
  still apply. The caller must guarantee alignment and valid memory.
- Exposing the slot address anywhere in the block cancels all removals
  for that slot. Examples include pointer arithmetic, storing the address,
  passing it to a call and sending it along a graph edge. An out-of-bounds
  or misaligned offset also disqualifies the slot.
- A later store must overwrite exactly the same range. Any overlapping
  read or partial write ends the earlier candidate. Calls, including
  atomic helpers, vector kernels and unknown-address accesses stop the
  search. No rewrite crosses a block boundary or a trap.
- The pass tracks at most eight pending ranges across the block. Under
  pressure it can miss an optimization. Its workspace scales with the
  number of local values, independent of the slot sizes. Each access
  checks at most eight candidate ranges. Blocks without a slot followed
  by at least two stores skip the analysis.
