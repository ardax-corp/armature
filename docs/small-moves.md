# Expanding short byte moves

Use `armature::small_moves::expand_small_moves(graph, symbol, mode)`
to specialize calls to a known [overlap-safe move](memory.md#overlap-safe-copies).
It validates the input graph and matching direct-call signatures and returns
`Result<Graph, Error>`. Run constant folding first if lengths come from
expressions. Retain a definition of the helper or use `inline_calls` for
any remaining calls.

The caller must guarantee a fixed, non-interposable definition with the
semantics of `copy::move_bytes`. The three I64 inputs are the destination
address, source address and signed byte count, in that order. The result
is I64 zero. Equal pointers and nonpositive counts cause no accesses.
Otherwise the caller provides readable source and writable destination
ranges. Overlap is allowed. The helper has no other effects. A C
`memmove` symbol has a different result and count contract.

```coil
use tests::assert;
use armature::copy::Access;
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};
use armature::small_moves::expand_small_moves;

fn main() {
    let w = Width::I64;
    let b = Block::new([w, w]);
    let n = b.push(Node::Const(w, 3));
    let zero = b.push(Node::Direct("shared_move", [0, 1, n], w));
    b.exit = Exit::Return(zero);
    let g = new Graph([b], w);
    let out = match expand_small_moves(g, "shared_move", Access::AlignedWords) {
        Ok(result) => result,
        Err(_) => { raise "invalid move"; },
    };
    assert!(out.blocks.len() == 3);
    assert!(out.blocks[1].nodes.len() == 6);
}
```

## Access policy and expansion limits

When both pointers name **different stack slots defined in the same block**
and the literal count fits both slots, either mode can copy up to 32 bytes.
`StackSlot` and `AlignedSlot` both provide at least eight-byte alignment.
For these disjoint ranges, the pass emits alternating loads and stores
using aligned 8, 4, 2 and 1 byte pieces. There is no address comparison
or extra block. A graph containing only these expansions needs no
function-wide SSA conversion. [Removing overwritten stores](dead-stores.md)
afterward can eliminate redundant destination initialization.

For other addresses the following limits apply.

| Mode | Maximum positive literal | Access sizes |
| --- | ---: | --- |
| `Access::AlignedWords` | 8 bytes | 1 byte |
| `Access::UnalignedWords` | 32 bytes | 8, 4, 2 or 1 byte |

The portable expansion uses bytes because alignment is unknown. Use
`UnalignedWords` only when both the target and the memory permit
unaligned integer accesses. Each guarded expansion loads the entire source
before storing any destination byte. The last piece ends exactly at
the requested length.

A constant nonpositive count or identical operand IDs yield a constant
zero without adding blocks. For addresses that might alias, a small
positive literal adds an
address comparison, a transfer block and a continuation. The comparison
also protects equal addresses supplied through different parameters.
The pass expands at most eight positive-length calls per original block,
counting both guarded and disjoint copies. Dynamic lengths, oversized
moves and further copies keep the helper. Expansion
can discard unreachable blocks and renumber blocks and local values.
