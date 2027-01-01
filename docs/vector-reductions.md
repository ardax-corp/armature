# Integer reductions

This pass accepts one fixed loop form. For totals with an index, a bounds
check, a condition or a product of two arrays, and for minima and maxima,
see [counted loops](counted-loops.md).

Use `armature::vector_reductions::vectorize_reductions` to replace a
counted loop with a SIMD reduction and a scalar tail. The pass supports
wrapping sums and products, plus bitwise AND, OR and XOR over I32 and
I64 arrays. Enable it before block layout. The graph's entry signature
and result stay the same.

This example constructs a sum with C signature
`uint32_t sum(const uint32_t *p, uint64_t n, uint32_t seed)`.
It emits a Linux x86-64 object in memory. Change the target name to
[select another profile](vectors.md#selecting-the-platform-vector-abi).

```coil
use armature::graph::{Block, Edge, Exit, Graph, transform_graph_many};
use armature::ir::{Binary, Error, Node, Width};
use armature::loops::reorder;
use armature::targets::{Emitter, open_target};
use armature::vector_reductions::vectorize_reductions;

fn sum_loop() -> Graph {
    let w = Width::I64;
    let lane = Width::I32;
    let head = Block::new([w, w, lane]);
    let zero = head.push(Node::Const(w, 0));
    let more = head.push(Node::Apply(Binary::Ne, 1, zero));
    head.exit = Exit::Branch(more, new Edge(1, [0, 1, 2]), new Edge(2, [2]));

    let body = Block::new(head.params);
    let value = body.push(Node::Load(lane, 0));
    let total = body.push(Node::Apply(Binary::Add, 2, value));
    let stride = body.push(Node::Const(w, 4));
    let one = body.push(Node::Const(w, 1));
    let next = body.push(Node::Apply(Binary::Add, 0, stride));
    let left = body.push(Node::Apply(Binary::Sub, 1, one));
    body.exit = Exit::Jump(new Edge(0, [next, left, total]));

    let done = new Block([lane], Vec::new(), Exit::Return(0));
    return new Graph([head, body, done], lane);
}

fn build(Emitter writer) -> Result<Vec<byte>, Error> {
    let g = transform_graph_many(sum_loop(), [vectorize_reductions, reorder])?;
    let _ = writer.graph("sum", g)?;
    return writer.finish();
}

fn main() {
    let writer = open_target("x86_64", true)?;
    let bytes = build(writer).unwrap_or(Vec::new());
    if bytes.len() == 0 {
        raise "empty object";
    }
}
```

Pass a count of **elements**. A zero count returns the seed without
reading the input. Otherwise supply at least `n` naturally aligned
elements in ordinary readable memory. The pointer need not be aligned
to a vector boundary. The seed participates exactly once, including
when the last batch ends at the last element.

To compute a product, change only the accumulator operation in
`total` to `Binary::Mul`. Keep the pointer increment as `Binary::Add`.
A seed of one computes the product of the elements. A different seed
scales the product once. Each multiplication keeps the low 32 or 64 bits.

To intersect permission masks, use `Binary::And` with `UINT32_MAX` as
the seed. For a union, use `Binary::Or` and pass zero. The first lane
starts with your seed. The other lanes start with the identity for the
operation.

| Operation | Identity in each remaining lane |
| --- | --- |
| `Binary::Mul` | One |
| `Binary::And` | All bits set |
| `Binary::Add`, `Binary::Or`, `Binary::Xor` | Zero |

## Loop shape

- Give the header and body the same three parameters in any order.
  Use an I64 pointer, an unsigned remaining count in I64, and an
  accumulator of the element width.
- In the header compare the count with a preceding I64 zero using
  `Eq` or `Ne`. Branch to the body when the count is nonzero and pass
  the parameters unchanged. The other edge may use any header values.
- Use one `Load` or zero-offset `LoadAt` from the pointer. Combine it
  with the accumulator using one of the operations in the table, in
  either operand order. Add 4 or 8 to the pointer, subtract one from
  the count and jump back with the updated values.
  Put the two I64 constants on the right of their respective operations.

The pass leaves other loops alone. In particular it preserves checks,
side effects, floating-point order and non-associative operations by
skipping those loops. Use raw `Binary::Add` and `Binary::Mul` only when
wraparound is the intended behavior. Keep overflow guards on checked
arithmetic.

## Cost and testing

A full batch consumes 32 bytes (eight I32 or four I64 elements). Each
iteration combines two 16-byte inputs and the running vector in a
single kernel. One private aligned 16-byte slot holds the running vector.
The generated function reserves that space even for a short input.
After all full batches, the pass combines the lanes once and runs the
original scalar calculation on the remainder.

The target selects the packed instructions or expands the kernel to
scalar operations. For short arrays or a target without native SIMD,
measure against the original loop. To filter legal reductions, call
`vectorize_reductions_if(g, select)` from your graph pass. The
`Kernel -> bool` callback can check the proposed shape and steps.
Returning false leaves the candidate unchanged.

## Debug a vectorized reduction

Use `vectorize_reductions_tracked` from `armature::vector_reductions`
with [mapped optimization](pipeline.md#preserve-source-positions-through-optimization).
The [debug_sum example](../testing/emit_reductions.coil) attaches positions
from the [scalar reference](../tests/debug_reduction.c) before rewriting
the loop. It calls `optimize(input, [vectorize_reductions_tracked, reorder_tracked])?`
and emits the resulting graph with `compile_unwind`. A frontend with a
target policy can wrap `vectorize_reductions_if_tracked(g, select, places)`
instead.

The accumulator expression covers several instruction ranges. A
breakpoint there may hit while initializing the lanes, processing a
batch, combining the lanes or adding a remaining element. The pointer
and count updates retain their own locations. For one stop per input
element, keep the scalar loop.

To inspect the example on Linux x86-64, run these commands from the
repository root with Coil and GDB on your path. Line 8 in the reference
function is the accumulator update.

```sh
mkdir -p target
coil package --fold-calls off --root src --root testing --root ../coil-stdlib/src \
    testing/emit_reductions.coil -o target/emit-reductions
target/emit-reductions x86_64 --debug-sum > target/tracked-sum.o
cc -O2 tests/debug_reduction.c target/tracked-sum.o -o target/tracked-sum
gdb -batch -ex 'list tests/debug_reduction.c:8' -ex 'maint info line-table debug_reduction.c' target/tracked-sum
objdump -dl --disassemble=tracked_sum target/tracked-sum
```

Run `scripts/check-vector-reductions.sh` on Linux x86-64 to check
generated code against a [C reference](../tests/vector_reductions.c)
with a protected page after each input. Add `--cross` with Clang, LLD
and QEMU user emulators to run the Arm64 and both RV64 profiles.
