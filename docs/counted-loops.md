# Counted loops

Use `armature::counted_loops::vectorize_counted_loops` to turn loops over
arrays into SIMD loops in the form that most frontends emit them: an index
or a moving pointer, a bounds check per element, several arrays, narrow
integers, or a running total. The pass changes nothing it can't prove, and
it needs no alias annotations. Run it before block layout.

This example scales I32 elements after checking each index against the
capacity of both arrays. It has the C signature
`uint64_t scale(uint32_t *dst, const uint32_t *src, uint64_t n, uint64_t capacity)`
and returns the index where it stopped.

```coil
use armature::counted_loops::vectorize_counted_loops;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph_many};
use armature::ir::{Binary, Error, Node, Width};
use armature::loops::reorder;
use armature::targets::{Emitter, open_target};

fn scale_loop() -> Graph {
    let w = Width::I64;
    let entry = Block::new([w, w, w, w]);
    let first = entry.push(Node::Const(w, 0));
    entry.exit = Exit::Jump(new Edge(1, [0, 1, 2, 3, first]));

    // dst, src, n, capacity, index
    let head = Block::new([w, w, w, w, w]);
    let more = head.push(Node::Apply(Binary::LtU, 4, 2));
    head.exit = Exit::Branch(more, new Edge(2, [0, 1, 2, 3, 4]), new Edge(4, [4]));

    let check = Block::new([w, w, w, w, w]);
    let inside = check.push(Node::Apply(Binary::LtU, 4, 3));
    check.exit = Exit::Branch(inside, new Edge(3, [0, 1, 2, 3, 4]), new Edge(4, [4]));

    let body = Block::new([w, w, w, w, w]);
    let two = body.push(Node::Const(w, 2));
    let offset = body.push(Node::Apply(Binary::Shl, 4, two));
    let from = body.push(Node::Apply(Binary::Add, 1, offset));
    let value = body.push(Node::Load(Width::I32, from));
    let factor = body.push(Node::Const(Width::I32, 10));
    let scaled = body.push(Node::Apply(Binary::Mul, value, factor));
    let to = body.push(Node::Apply(Binary::Add, 0, offset));
    let _ = body.push(Node::Store(to, scaled));
    let one = body.push(Node::Const(w, 1));
    let next = body.push(Node::Apply(Binary::Add, 4, one));
    body.exit = Exit::Jump(new Edge(1, [0, 1, 2, 3, next]));

    let done = new Block([w], Vec::new(), Exit::Return(0));
    return new Graph([entry, head, check, body, done], w);
}

fn build(Emitter writer) -> Result<Vec<byte>, Error> {
    let input = scale_loop();
    let g = transform_graph_many(input, [vectorize_counted_loops, reorder])?;
    if g.blocks.len() == input.blocks.len() {
        raise Error::Unsupported("loop was not vectorized");
    }
    let _ = writer.graph("scale", g)?;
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

The pass adds blocks in front of the loop and keeps the loop itself.

1. A guard calculates how many iterations pass **every** exit test. It
   also checks the distance between arrays that could overlap.
2. If at least eight iterations pass and the distances are safe, a packed
   loop runs whole groups of them.
3. The original loop continues at the next element. It handles the
   remainder, so each bounds failure, early return or trap happens at the
   same element as before, with the same values stored before it.

If the guard fails, the original loop runs from the start. The packed
loop never touches an element that the original loop would not reach, and
uses no temporary array.

**Overlapping arrays** give the result of the original loop. For each load
and store, the guard rejects the distances at which one group would read
or write an element too early. Exact aliasing and distances of 16 bytes or
more stay packed. A distance that is a constant, as in `a[i + 1] - a[i]`,
is settled at compile time.

## Accepted loops

The loop must be a single path from its header back to itself, over up to
16 blocks and 96 operations. Each block after the header has one
predecessor. Inner loops qualify.

| Part | Accepted |
| --- | --- |
| Exit tests | Any number, at the top, in the middle or at the bottom. Each compares an I32 or I64 value that moves by a constant per iteration with an unchanging value, signed or unsigned. Joined tests (`And`, `Or`) and unchanging conditions also work, and so do [overflow checks](#check-totals-and-indices-for-overflow) of a total or an index |
| Addresses | Pointers that advance by the element size, or a base plus a scaled index. An I32 index can be sign- or zero-extended. The guard ends the packed loop before it wraps |
| Elements | 8, 16, 32 and 64-bit integers, F32 and F64. All loads and stores of a loop must use the same element size |
| Results | Several stores and running totals in one loop |
| Integer operations | `Add`, `Sub`, `Mul`, `And`, `Or`, `Xor`, shifts, `Select` and comparisons |
| Floating-point operations | The `Float` operations of a [vector kernel](vectors.md) |
| Totals | I32 and I64 `Add`, `Sub`, `Mul`, `And`, `Or` and `Xor`, minimum and maximum, each also under a condition. The elements can be [smaller than the total](#add-small-elements-to-a-wide-total) |
| Other operands | Constants and values that do not change in the loop |

Narrow elements are calculated in I32 or I64 in the input graph. The pass
uses lanes of the element size if their low bits are the same. A comparison
or right shift also needs the bits above the element. The pass then
calculates in lanes of 16 or 32 bits, one element of each lane after the
other, and puts the results together again. `(a[i] * 77 + b[i] * 179) >> 8`
over bytes takes 16-bit lanes, because the pass knows that the sum fits.
With an unknown factor it takes 32-bit lanes.

The pass leaves these loops alone:

- Calls, atomic operations, traps inside the repeated path, and loops with
  two paths back to the header. Use `Select` for a conditional value.
- Exit tests on loaded data, such as a search. Those are
  [search loops](search-loops.md) with a pass of their own, as long as they
  keep no total.
- An overflow check of a total whose elements have the same size as the
  total, because two of them can be enough to overflow.
- Floating-point totals, since their result depends on the order.
- Floating-point `Select`, division and remainder of integers.
- Addresses that move backwards or skip elements.

## Add small elements to a wide total

A total can be wider than the elements that it adds, such as a 64-bit sum
of bytes, a 64-bit count of matches or an I32 sum of products of bytes. All
elements that the total uses must have the same size.

For `Add` and `Sub`, the pass calculates each term in the narrowest lanes
that hold it exactly. It knows this from the types of the loads and from
literals: the product of two signed bytes fits 16 bits, and a comparison
fits eight. A sign- or zero-extended I32 always fits 32 bits. A last kernel
then adds neighbors until they fill a lane of the total. Other operations,
and terms without a known range, use lanes of the total's size throughout.

| Total | Term | Lanes of the term |
| --- | --- | --- |
| I64 or I32 | An extended byte or halfword | None, the elements are added directly |
| I64 | `a[i] == k` over bytes, extended | 8 bits |
| I64 or I32 | `a[i] * b[i]` over bytes, or their absolute difference | 16 bits |
| I64 | `a[i] * b[i]` over signed halfwords | 32 bits |
| I64 | A 32-bit difference, sign-extended | 32 bits |
| I32 | `a[i] * b[i]` over halfwords | 32 bits, the total's own |

A single total without stores takes 32 bytes per iteration if the kernels
fit the registers, so it needs at least 32 bytes of elements to run packed.
The calculation can have at most 64 steps per kernel. A longer one stays
scalar.

## Check totals and indices for overflow

Leave the loop when [checked arithmetic](typed.md#checked-arithmetic) sets
its flag, as a language with overflow traps does for every `total += a[i]`
and `i += 1`. The packed loop has no such test. The guard finds a number of
iterations for which no check can fail, and the original loop handles the
rest. It leaves at the same element and with the same total as before.

- **Totals** of `Add` and `Sub`, when the type of each term limits its
  size: an extended byte, halfword or I32, or a calculation with a
  [known range](#add-small-elements-to-a-wide-total). The total must start
  in the middle half of its type, from −2⁶² to 2⁶² for a signed I64 and
  below 2⁶² for an unsigned one. An I32 total stays packed for about 2³⁰
  divided by the largest term, which is 16,384 halfwords or 4 million
  bytes. That is enough for any array with an I64 total. Several checks in
  one iteration are fine.
- **Indices** and other counters, when the check looks no further ahead
  than the next iteration.

Checks of an element itself, such as `d[i] = a[i] + b[i]`, can fail at any
element. [Search loops](search-loops.md#check-elements-for-overflow) accept
those.

## Choosing loops for a target

A wide kernel can need more registers than the target has, and is then
[expanded to scalar operations](vectors.md#selecting-a-lowering). By
default the pass therefore takes a loop only if all its kernels fit both
SSE2 and NEON. It also skips ordered comparisons of I64 elements, which
SSE2 has to assemble from many instructions.

Apply your own policy with `vectorize_counted_loops_if(g, select)`. The
`Kernel -> bool` callback sees each legal kernel, and the loop stays as it
is when one is rejected. Skip the pass for baseline RV64, which has no
packed instructions. This policy also accepts only I32 kernels.

```coil
use armature::counted_loops::vectorize_counted_loops_if;
use armature::graph::Graph;
use armature::ir::{Kernel, Shape};

fn words(Kernel k) -> bool {
    return k.shape == Shape::I32x4 && k.steps.len() <= 8;
}

fn select_loops(Graph g) -> Graph {
    return vectorize_counted_loops_if(g, words);
}

fn main() {}
```

The older [array loop](vectors.md#automatic-loop-vectorization) and
[reduction](vector-reductions.md) passes accept one fixed form each, with
a smaller guard. You can run them first. This pass recognizes the scalar
remainder that they leave, and its own, so neither is packed again.

## Keep source positions

Use `vectorize_counted_loops_tracked`, or
`vectorize_counted_loops_if_tracked(g, select, places)` with a policy, in
[mapped optimization](pipeline.md#preserve-source-positions-through-optimization).
Each kernel takes the position of its store or total. The guard and setup
take the position of the first exit test. The original loop keeps all of
its positions.

## Cost and testing

See the [measurements](design.md#counted-loops) for run time, code size
and compile time.

Run `scripts/check-graph-runtime.sh vector_counted --cross` on Linux
x86-64 to compare [28 loops](../testing/loop_shapes.coil) and 64 random
ones with their scalar form at every length up to 70, or 40 under QEMU.
The first group is also compared with a [C reference](../tests/vector_counted.c).
Arrays end at a protected page in one part of the test and overlap in both
directions in another. To try other random loops, pass a seed to the
emitter:

```sh
mkdir -p target
coil package --fold-calls off --root testing --root src --root ../coil-stdlib/src \
    testing/vector_counted.coil -o target/emit-counted
target/emit-counted x86_64 7 > target/counted.o
cc -std=c11 -O2 tests/vector_counted.c target/counted.o -o target/counted
target/counted
```
