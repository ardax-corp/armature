# Testing a loop at the bottom

Use `armature::rotate::rotate_loops` with `transform_graph` or
`transform_graph_many` to remove a jump from every round of a loop.

A simple frontend writes `while` as a header that tests the condition, a
body, and a jump back to the header. Each round then takes the branch of
the test and the jump. The pass copies the test to the end of every block
that jumps back. The header stays in front of the loop as a guard, so the
same tests run in the same order as before.

Run `armature::merge::merge_blocks` afterwards. Nothing else jumps to the
header any more, so it joins the block in front of it, and a body of
several blocks becomes shorter.

```coil
use tests::assert;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph_many};
use armature::ir::{Binary, Node, Width};
use armature::merge::merge_blocks;
use armature::rotate::rotate_loops;

/// Halves a number until it is at most the limit.
fn halve() -> Graph {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    entry.exit = Exit::Jump(new Edge(1, [0, 1]));
    let head = Block::new([w, w]);
    let more = head.push(Node::Apply(Binary::GtS, 0, 1));
    head.exit = Exit::Branch(more, new Edge(2, [0, 1]), new Edge(3, [0]));
    let body = Block::new([w, w]);
    let one = body.push(Node::Const(w, 1));
    let half = body.push(Node::Apply(Binary::ShrS, 0, one));
    body.exit = Exit::Jump(new Edge(1, [half, 1]));
    let done = Block::new([w]);
    done.exit = Exit::Return(0);
    return new Graph([entry, head, body, done], w);
}

fn main() {
    let out = match transform_graph_many(halve(), [rotate_loops, merge_blocks]) {
        Ok(result) => result,
        Err(_) => { raise "invalid graph"; },
    };
    // The guard, the loop and the return.
    assert!(out.blocks.len() == 3);
    if let Exit::Branch(_, again, _) = out.blocks[1].exit {
        assert!(again.target == 1);
    } else {
        raise "expected a test at the bottom";
    }
}
```

For [source-mapped graphs](pipeline.md#preserve-source-positions-through-optimization),
use `armature::rotate::rotate_loops_tracked`. A copied operation keeps the
position of the test, and the jump back loses its own.

## Where it belongs

- Vectorize loops first. [Those passes](counted-loops.md) expect the test
  at the top.
- Run it before load forwarding and value reuse. They find what the copied
  test has in common with the body, such as a constant or a load.
- Run [block scheduling](blocks.md#loop-aware-layout) last, as always.

## Which loops it changes

- Every block that jumps back must do so without a condition of its own.
- The header's branch must leave the loop on one side.
- The test may hold no call and no stack slot. All copies together may add
  twelve operations. Constants don't count, because they usually become
  part of another instruction.
- A loop with a second entrance stays as it is.

A graph without such a loop comes back unchanged.

## What it saves

Instructions executed by the [cost workloads](costs.md) compared with
GCC -O2, as a geometric mean with every optional pass enabled.

| Target | Test at the top | Test at the bottom | Code bytes |
| --- | ---: | ---: | ---: |
| x86-64 | 1.25 | 1.21 | 1.11 → 1.17 |
| AArch64 | 1.29 | 1.24 | 1.15 → 1.21 |
| RV64 | 1.20 | 1.16 | 1.08 → 1.11 |

On the [62 kernels](kernels.md) the same ratio goes from 1.14 to 1.08 on
x86-64 and from 1.26 to 1.20 on AArch64.

## Update a counter after its last use

A frontend often computes the next index before the load that uses the old
one. Both values are then needed at the same time, so each round copies one
of them. `armature::updates::delay_updates` moves an operation with a
literal operand behind the last use of its other operand:

```text
next = i + 1                    x = load(p + i)
x = load(p + i)         →       next = i + 1
```

Both values can then share a register. The pass leaves an address next to
its access, a test next to its branch and the two halves of a product next
to each other, because targets combine them. It doesn't move an operation
behind a call that takes the old value, as the value would then have to
survive the call.

Run it after all passes that merge values, such as value reuse and
[addresses inside accesses](memory.md#share-an-index-between-accesses).
`updates::delay_updates_tracked` keeps the source position of each operation.

## Replace index arithmetic

A frontend computes each element address from the counter. In a loop of one
block, `armature::strides::simplify_indices` replaces that work in two ways:

- A product such as `i * columns` grows by the same amount in every round. It
  becomes a value of its own that the loop adds to, together with the sums and
  shifts around it. A whole address becomes a moving pointer.
- An address with several fixed parts, as in `p + (row + i) * 8`, gets their
  sum `p + row * 8` from in front of the loop, and adds only the counter.

```text
x = load(p + (i * n + j) * 8)   →   x = load(at)
i = i + 1                           at = at + n * 8
                                    i = i + 1
```

Pass the [`address_form`](memory.md#share-an-index-between-accesses) of the
target. x86-64 and AArch64 keep `p + i * 8` as it is, because their loads
contain it. With `Form::Plain`, for RV64 and WebAssembly, it becomes a pointer.

The pass leaves a product alone if its high half is read too, as in a check
for overflow. A loop carries at most twelve integers, as more would not stay in
registers. All arithmetic wraps as before, and no load moves.

Run it after [values have left the loop](values-across-blocks.md), and
`merge_blocks` after it. Instructions executed in the full level:

| | x86-64 | AArch64 | RV64 |
| --- | ---: | ---: | ---: |
| `matrix` | 1,835 → 1,589 | 1,721 → 1,596 | 2,112 → 1,586 |
| `matmul_f32` in the [kernels](kernels.md) | −26% | −19% | −37% |
| All 62 kernels, geometric mean | −1.4% | −1.3% | −4.5% |

`strides::simplify_indices_tracked` gives the operations in front of the loop
the source position of its first operation.
