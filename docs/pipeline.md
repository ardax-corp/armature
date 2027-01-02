# Choosing optimization passes for an emitter

Use `armature::pipeline::with_passes` to apply the same policy to every
definition in a module. The two ordered pass lists apply independently
to straight-line functions and control-flow graphs. You can use any
[emitter](modules.md), including one supplied by your own target.

This example builds a relocatable object containing a function that adds
two to its input. It applies the scalar passes, then schedules the graph
for emission. Change the target name to cross-compile.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Binary, Error, Node, Width};
use armature::loops::reorder;
use armature::pipeline::{scalar_functions, scalar_graphs, with_passes};
use armature::targets::{Emitter, open_target};

fn build(Emitter raw) -> Result<Vec<byte>, Error> {
    let graphs = scalar_graphs(false);
    graphs.push(reorder);
    let out = with_passes(raw, scalar_functions(false), graphs);

    let w = Width::I64;
    let b = Block::new([w]);
    let one = b.push(Node::Const(w, 1));
    let two = b.push(Node::Apply(Binary::Add, one, one));
    b.exit = Exit::Return(b.push(Node::Apply(Binary::Add, 0, two)));
    let _ = out.graph("plus_two", new Graph([b], w))?;
    return out.finish();
}

fn main() {
    let raw = open_target("aarch64", true)?;
    if build(raw).unwrap_or(Vec::new()).len() == 0 {
        raise "object emission failed";
    }
}
```

## Choosing the order

- `scalar_functions(slots)` folds constants, optionally promotes private
  slots, reduces divisions by constants, [reuses common expressions and
  simplifies identities](typed.md#reusing-common-subexpressions),
  [forwards matching loads](memory.md#forward-repeated-loads) and
  removes unused values.
- `scalar_graphs(slots)` also propagates branch conditions, bypasses jumps
  and merges blocks immediately after constant folding. [Load forwarding](graph-forward.md)
  can reuse values across incoming edges. This is the scalar
  pass order used by the Coil adapter with optimization enabled. The adapter
  separately places blocks after rewriting.
- The list from `scalar_graphs` holds one pass, so the graph is checked once
  after all of its rewrites. While you look for a rewrite that breaks a graph,
  use `scalar_graph_steps(slots)`: the same rewrites as separate passes, each
  followed by a check.
- Pass `true` for `slots` when you want [stack field promotion](typed.md#promoting-stack-fields-to-ssa).
  The pipeline then also folds constant offsets into loads and stores, which
  makes fields behind computed addresses visible to it. With `false` it skips
  both passes.
- An empty list passes the original callback through. For example, use
  `with_passes(raw, Vec::new(), [reorder])` to schedule graphs alone.

Value reuse and load forwarding find work for each other, so
`armature::load_reuse::reuse_graph_loads` runs them in turns. Two reads match
once their addresses are one value, even if each access computed its own. One
read in place of two in turn lets the optimizer replace a bitwise OR of those
results with the byte itself. The pass stops when forwarding finds nothing,
or after three turns. Functions without repeated loads pay for one.
`reuse_loads` does the same for straight-line functions.
The [Coil memory example](coil.md#compile-raw-memory-operations) demonstrates
this on all three Linux targets. Use ordinary memory for these loads.
Represent synchronization and device access with calls that preserve
the required effects.

To choose your own passes, supply a `Vec<Function -> Function>` and a
`Vec<Graph -> Graph>`. For private memory, consider [load forwarding](graph-forward.md)
before [removing overwritten stores](dead-stores.md), then remove dead
values. After a pass unifies local values, [merge matching block
parameters](coalesce-params.md) before removing dead values. For loops, run
`reuse_graph_loads` and then [vectorization](counted-loops.md) while the
expected loop structure is still present, with a separate pass for
[searches](search-loops.md). A loop that reads each element once matches more
often. Then [test the loops at the bottom](rotate-loops.md), with a pass
before and after it that [reuses values across
blocks](values-across-blocks.md). Two smaller vector passes cover one
[array loop](vectors.md#automatic-loop-vectorization) and one
[reduction](vector-reductions.md) form. Append `reorder` after any pass
that changes control flow. Select vector passes according to the destination and workload.

For fixed copy helpers with a known contract, [expand short moves](small-moves.md)
after folding lengths and before inlining the remaining calls. Handle
the fallible graph transformation before passing the result to the emitter.

## Preserve source positions through optimization

Use `armature::inline_debug::optimize` to keep breakpoints and inline call
sites attached to the operations that survive optimization. The
[worked example](../examples/inline_graph.coil) uses this path in
`--lines-only` mode. Folding the scale factor and deleting its inputs
changes the call's node number, but the call still points to line 8.

1. Build a [source map](blocks.md#preserve-source-locations-through-inlining)
   with `mapped(graph, positions)?` for each function.
2. Choose `armature::pipeline::tracked_graphs(false)` for the same pass
   order as `scalar_graphs(false)`. Pass `true` to promote private slots.
   Append `armature::loops::reorder_tracked` for loop scheduling.
3. Call `optimize(input, passes)?` and use the returned map for inlining
   and compilation. Plan watches using the optimized graph's value IDs.
   Optimization rejects maps that already contain inline spans or watch
   stops. The ordinary pipeline allocates no source tables.

For a frontend with its own source database, use
`armature::places::transform(graph, rows, passes)?`. It returns the new
graph and rows together. Supply one row per block in graph order, including
unreachable blocks. Each row holds one integer key per node followed by
one for the exit. Skip block parameters. A block with no nodes still needs
its exit key.

Folding keeps the original operation's key. Forwarded loads lose their
keys and the surviving definition retains its own key. Expanding a division can give
several instructions the same key. Eliminating a duplicate keeps the first
definition's location. Merging blocks discards the connecting jump and
keeps the final exit. Pruning and scheduling move whole rows with blocks.

The following optional passes work with the same source map. Import
each function from its module under `armature` and add it to the list
you pass to `optimize` or `places::transform`.

| Pass | Effect on source positions |
| --- | --- |
| [`offsets::fold_graph_offsets_tracked`](memory.md) | Each load or store keeps its position after folding the address. |
| [`dead_stores::remove_dead_graph_stores_tracked`](dead-stores.md) | Overwritten stores lose their positions. |
| [`coalesce_params::coalesce_params_tracked`](coalesce-params.md) | Merging repeated parameters leaves all positions intact. |
| [`vector_loops::vectorize_loops_tracked`](vectors.md#automatic-loop-vectorization) | The packed kernel takes the first scalar load's position. |
| [`counted_loops::vectorize_counted_loops_tracked`](counted-loops.md#keep-source-positions) | Each packed kernel takes the position of its store or total. |
| [`search_loops::vectorize_search_loops_tracked`](search-loops.md#keep-source-positions) | Each packed kernel takes the position of a test on loaded data. |
| [`vector_reductions::vectorize_reductions_tracked`](vector-reductions.md#debug-a-vectorized-reduction) | The packed reduction takes the accumulator operation's position. |
| [`rotate::rotate_loops_tracked`](rotate-loops.md) | The copied test keeps its position and the jump back loses its own. |
| [`global::reuse_across_blocks_tracked`](values-across-blocks.md) | A replaced operation loses its position. A decided branch keeps the one of its test. |
| [`global::hoist_loop_values_tracked`](values-across-blocks.md) | An operation in front of a loop keeps its position. |
| [`slp::vectorize_graph_tracked`](vectors.md) | Each fused group takes the first load's position. |

Run `dead::remove_dead_values_tracked` after offset folding so unused
address calculations do not hide private slots from dead-store
elimination. Slot promotion ignores them by itself. The [combined example](../tests/places_pipeline.coil)
shows this order and checks the resulting lines after code generation.

Custom passes have type `fn(Graph, Option<Places>) -> Graph`. When given
`Some(places)`, update `places.rows` alongside the graph. Treat keys as
opaque and copy an existing key to each replacement. Use
`places.select(order)` for a list of old block IDs in new layout order.
The driver checks graph validity, signature and row lengths after each
pass. A swap of two same-sized rows can pass these checks, so test the
actual source locations as well.

## Validation and module state

Each nonempty list validates the input and every intermediate result.
Invalid IR or a signature change returns an error before the definition
reaches the underlying emitter. The caller can correct and retry the
definition. A custom pass must preserve observable effects and semantics.
Validation checks structure and types. It cannot prove behavioral equivalence.

A block that comes back as the same object keeps its earlier result. Only
new or modified blocks, and blocks with an edge into changed parameters,
are validated again. Return the input graph when a pass finds nothing to
do, and reuse the `Block` objects that it leaves alone.

The wrapper and the original emitter share declarations, symbol IDs,
source line callbacks, and the same output object. This lets you compile
individual definitions with different policies. Finish the module once.
For an `ObjectWriter`, wrap its `code` field and continue adding data with
the original writer. Raw artifacts and data definitions bypass IR passes.

To inspect the optimized IR or attach source positions after rewriting,
run `transform_many` or [`transform_graph_many`](blocks.md#validation-passes-and-emission)
directly and submit the result to the original emitter. Passes can change
local IDs, block numbers and the sequence of calls.
