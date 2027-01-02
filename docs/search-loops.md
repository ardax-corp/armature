# Search loops

Use `armature::search_loops::vectorize_search_loops` to run loops that stop
on loaded data with SIMD: find a value, find the end of a string, or find
the first element outside a range. Callers need no promise about the memory
behind the match. The pass changes nothing it can't prove. Run it before
block layout, in any order with [counted loops](counted-loops.md), which
handles the loops that stop on an index alone.

This example searches for an I32. It has the C signature
`uint64_t find(const uint32_t *p, uint64_t n, uint32_t needle)` and returns
the index of the first match, or `n`.

```coil
use armature::graph::{Block, Edge, Exit, Graph, transform_graph_many};
use armature::ir::{Binary, Error, Node, Width};
use armature::loops::reorder;
use armature::search_loops::vectorize_search_loops;
use armature::targets::{Emitter, open_target};

fn find_loop() -> Graph {
    let w = Width::I64;
    let entry = Block::new([w, w, Width::I32]);
    let first = entry.push(Node::Const(w, 0));
    entry.exit = Exit::Jump(new Edge(1, [0, 1, 2, first]));

    // p, n, needle, index
    let head = Block::new([w, w, Width::I32, w]);
    let more = head.push(Node::Apply(Binary::LtU, 3, 1));
    head.exit = Exit::Branch(more, new Edge(2, [0, 1, 2, 3]), new Edge(4, [3]));

    let test = Block::new([w, w, Width::I32, w]);
    let two = test.push(Node::Const(w, 2));
    let offset = test.push(Node::Apply(Binary::Shl, 3, two));
    let at = test.push(Node::Apply(Binary::Add, 0, offset));
    let value = test.push(Node::Load(Width::I32, at));
    let same = test.push(Node::Apply(Binary::Eq, value, 2));
    test.exit = Exit::Branch(same, new Edge(4, [3]), new Edge(3, [0, 1, 2, 3]));

    let step = Block::new([w, w, Width::I32, w]);
    let one = step.push(Node::Const(w, 1));
    let next = step.push(Node::Apply(Binary::Add, 3, one));
    step.exit = Exit::Jump(new Edge(1, [0, 1, 2, next]));

    let done = new Block([w], Vec::new(), Exit::Return(0));
    return new Graph([entry, head, test, step, done], w);
}

fn build(Emitter writer) -> Result<Vec<byte>, Error> {
    let input = find_loop();
    let g = transform_graph_many(input, [vectorize_search_loops, reorder])?;
    if g.blocks.len() == input.blocks.len() {
        raise Error::Unsupported("loop was not vectorized");
    }
    let _ = writer.graph("find", g)?;
    return writer.finish();
}

fn main() {
    let writer = open_target("x86_64", true)?;
    if build(writer).unwrap_or(Vec::new()).len() == 0 {
        raise "empty object";
    }
}
```

## What runs

The packed loop only looks for the iteration that may leave the loop. The
original loop then runs that iteration, so results, exits and traps are its
own.

1. A guard checks that at least 24 iterations pass every test that does not
   depend on data. Without such a test, as in `strlen`, there is no limit
   to check.
2. A copy of the loop runs the first eight iterations. Many searches end
   there, before the setup below would pay off.
3. A packed loop tests blocks of 16 bytes until it reaches a multiple of 64
   bytes, then four blocks at a time.
4. When a lane would leave the loop, its index follows from the position of
   the lowest set bit in the mask. The original loop continues there, and
   also where the limit is reached.

If the guard fails, the original loop runs from the start.

## Memory behind the match

The original loop stops at the match, so the elements behind it may be on a
page that is not mapped. The packed loop reads only aligned blocks that
contain at least one element the original loop reads as well. An aligned
block of 16 or 64 bytes lies in a single page, so it never causes a fault
that the original loop would not have caused.

- It can **read** up to 15 bytes in front of the array and up to 63 bytes
  behind the last element that the original loop reads. Those values never
  affect the result.
- It expects elements at a multiple of their size. The guard sends other
  arrays to the original loop.
- Tools that track memory in smaller units than a page report these reads,
  for example Valgrind and Arm memory tagging. Leave the pass out of such
  builds, and use it for ordinary memory only, not for device registers.

If every element below the index limit is readable even behind a match, as
in a slice, promise that with `vectorize_search_loops_if(g, select, true)`.
The packed loop then starts at the first element, needs no alignment, and
reads nothing outside the limit. The code is smaller, too.
The promise has no effect on a loop without an index limit.

## Accepted loops

The loop must be a single path from its header back to itself, over up to
16 blocks and 96 operations, as for [counted loops](counted-loops.md#accepted-loops).

| Part | Accepted |
| --- | --- |
| Tests on data | Any number, each with its own exit. Each compares calculated lanes with constants or unchanging values. Joined tests (`And`, `Or`) and negated ones work |
| Other tests | None, or any number of those that counted loops accept |
| Addresses | One array. Each iteration loads the same element, once or several times, and moves forward by one element |
| Elements | 8, 16, 32 and 64-bit integers, F32 and F64 |
| Operations before the test | Those of a counted loop, in lanes of the element size |
| Values that change | I32 and I64 values that move by a constant, such as an index, a pointer or a remaining length |

NaN and negative zero behave as in the scalar comparison. A narrow element
can be compared with a runtime I32. The guard checks that the value fits
the element, and the original loop runs if it does not.

These loops stay as they are:

- Two arrays, such as `memcmp`, and loops that store, such as `strcpy`.
- Loops that keep a total or the last element, call, or use atomics.
- Arrays that move backwards or skip elements.

## Choosing loops for a target

The default takes a loop if its kernels fit both SSE2 and NEON, as
[described for counted loops](counted-loops.md#choosing-loops-for-a-target).
Supply a `Kernel -> bool` callback to decide for yourself. It sees the
kernel for one block first and then those for several. The pass keeps the
largest group of blocks that it allows.

Skip the pass for baseline RV64, which has no packed instructions. With the
vector extension the same aligned blocks are used, so no fault-only-first
load is necessary.

```coil
use armature::graph::Graph;
use armature::ir::{Kernel, Shape};
use armature::search_loops::vectorize_search_loops_if;

fn bytes(Kernel k) -> bool {
    return k.shape == Shape::I8x16;
}

// Every slice of this client is readable up to its length.
fn select_loops(Graph g) -> Graph {
    return vectorize_search_loops_if(g, bytes, true);
}

fn main() {}
```

To write a search by hand, [return a mask from a kernel](vectors.md#comparisons-and-lane-masks).

## Keep source positions

Use `vectorize_search_loops_tracked(g, places)`, or
`vectorize_search_loops_if_tracked(g, select, readable, places)`, in
[mapped optimization](pipeline.md#preserve-source-positions-through-optimization).
Each kernel takes the position of a test on data. The guard and setup take
the position of the first exit test. Both copies of the loop keep their
positions.

## Cost and testing

See the [measurements](design.md#search-loops) for run time, code size and
compile time.

Run `scripts/check-graph-runtime.sh vector_find --cross` on Linux x86-64 to
compare [19 loops](../testing/search_shapes.coil) and 64 random ones with
their scalar form. The [test](../tests/vector_find.c) puts a match in each
lane of the first groups at every start offset, surrounds the array with
elements that match as well, and ends it at a protected page, with limits
far behind that page. [`scripts/fuzz.py --only searches`](fuzzing.md) tries
other random loops.
