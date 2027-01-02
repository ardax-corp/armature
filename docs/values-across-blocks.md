# Values across blocks

Use `armature::global::reuse_across_blocks` and
`armature::global::hoist_loop_values` with `transform_graph` or
`transform_graph_many`. They find equal values in different blocks, where
[common subexpression elimination](typed.md#reusing-common-subexpressions)
sees one block at a time.

`reuse_across_blocks` does three things:

- **Loads.** A load takes the value of an earlier load or store of the same
  bytes, if that one runs first on every path and nothing in between may
  write to them.
- **Operations.** An operation takes the value of the same operation in an
  earlier block, if nothing writes or calls in between. A value that has to
  live through a call costs more than a short operation.
- **Tests.** A branch whose outcome follows from an earlier test becomes a
  jump. After `i < n` in unsigned order, the tests `i < n`, `n > i`,
  `i >= n` and `i != n` are decided. After `tag < 5`, so are `tag < 9` and
  `tag == 7`.

`hoist_loop_values` does the same and also moves work out of loops:

- An operation whose inputs don't change in a loop runs once in front of it.
  A floating literal other than zero counts as one.
- So does a load, if no round can write to its bytes and every round runs it
  before anything can end the loop.

```coil
use tests::assert;
use armature::global::hoist_loop_values;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::ir::{Binary, Node, Width};

/// Adds the word at p + 8 n times, for a positive n.
fn repeated() -> Graph {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let none = entry.push(Node::Const(w, 0));
    entry.exit = Exit::Jump(new Edge(1, [0, 1, none]));
    let body = Block::new([w, w, w]); // p, rounds left, sum
    let x = body.push(Node::LoadAt(w, 0, 8));
    let sum = body.push(Node::Apply(Binary::Add, 2, x));
    let one = body.push(Node::Const(w, 1));
    let left = body.push(Node::Apply(Binary::Sub, 1, one));
    let zero = body.push(Node::Const(w, 0));
    let more = body.push(Node::Apply(Binary::GtS, left, zero));
    body.exit = Exit::Branch(more, new Edge(1, [0, left, sum]), new Edge(2, [sum]));
    let done = Block::new([w]);
    done.exit = Exit::Return(0);
    return new Graph([entry, body, done], w);
}

fn main() {
    let out = match transform_graph(repeated(), hoist_loop_values) {
        Ok(result) => result,
        Err(_) => { raise "invalid graph"; },
    };
    // The load now runs once, and the loop carries its result.
    assert!(out.blocks[0].nodes.len() == 2);
    assert!(out.blocks[1].nodes.len() == 5 && out.blocks[1].params.len() == 4);
}
```

For [source-mapped graphs](pipeline.md#preserve-source-positions-through-optimization),
use `reuse_across_blocks_tracked` and `hoist_loop_values_tracked`. A moved
operation keeps its position. A replaced load loses its own, and a decided
branch keeps the position of the test.

## Where they belong

1. Fold constants, [offsets](memory.md) and slots first, and merge blocks.
2. Run `reuse_across_blocks` while loops still test at the top. The test of
   the loop then decides the same test in its body.
3. [Test the loops at the bottom](rotate-loops.md). The first block of a
   loop now runs in every round, so its loads can move.
4. Run `hoist_loop_values`, then `merge_blocks`.
5. Run value reuse and dead value removal, which clean up what is left.
   [Schedule the blocks](blocks.md#loop-aware-layout) last.

## How values are compared

Blocks only see their own values and parameters. The pass first finds the
origin of each parameter, which is the one value that all edges pass, if
there is one. Memory counts as one more parameter of every block, and an
operation that may write makes a new state of it. Two loads are equal if
they read the same bytes in the same state.

The state looks past a store to other bytes:

- The same base with an offset that doesn't overlap.
- Two different stack slots, within their bounds.
- A stack slot and a pointer that the function received as an argument.

Every call, and every vector kernel that writes to memory, counts as a
write to everything.

## What stays in place

- A comparison, because it belongs next to its branch, and an integer
  literal.
- A load in a loop behind a test that can end the loop, unless an equal
  load already ran in front of it.
- Values of a loop that already has ten parameters. Each moved value takes
  a register for the whole loop.
- Operations that not every round runs, and loops with two entrances. An
  operation that leaves an inner loop can still leave the next one, even if
  a test skips the inner loop in some rounds. It then runs once in place of
  once per round. Loads stay behind that test.

A graph where nothing repeats comes back unchanged.

## What it saves

Instructions executed compared with GCC -O2, as a geometric mean with every
optional pass enabled. Both passes run on the [cost workloads](costs.md) and
on the [62 kernels](kernels.md).

| Programs | Target | Without | With | Code bytes |
| --- | --- | ---: | ---: | ---: |
| Workloads | x86-64 | 1.205 | 1.180 | 1.170 → 1.168 |
| Workloads | AArch64 | 1.244 | 1.222 | 1.210 → 1.211 |
| Workloads | RV64 | 1.155 | 1.131 | 1.110 → 1.104 |
| Kernels | x86-64 | 1.082 | 1.063 | |
| Kernels | AArch64 | 1.197 | 1.175 | |

## Remove masks that change nothing

`armature::masks::remove_masks` removes an `And` with a literal of low ones,
and the zero extension of a truncated value, when the bits they clear are
never set. It knows how many low bits each operation can set:

- an unsigned narrow load 8 or 16, a comparison 1, a literal its own length;
- `And` the shorter operand, `Or`, `Xor` and `Select` the longer one;
- `ShrU` by a literal fewer bits, `DivU` and `RemU` by a literal other than
  zero no more than before.

The arguments of every edge decide what a block parameter holds. A state that
goes around a loop keeps its eight bits if each round does:

```text
state = (state ^ byte) & 255     the mask goes if the first state is a byte
state = (state + byte) & 255     the mask stays
```

Functions without such a mask cost one look at each operation. The pass is part
of the full level. Use `remove_masks_tracked` with source positions, and remove
unused values afterwards.
