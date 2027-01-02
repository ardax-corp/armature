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
| x86-64 | 1.26 | 1.22 | 1.12 → 1.18 |
| AArch64 | 1.30 | 1.26 | 1.16 → 1.22 |
| RV64 | 1.21 | 1.17 | 1.08 → 1.12 |

On the [62 kernels](kernels.md) the same ratio goes from 1.47 to 1.39 on
x86-64 and from 1.47 to 1.40 on AArch64.
