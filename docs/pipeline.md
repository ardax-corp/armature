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
  simplifies identities](typed.md#reusing-common-subexpressions) and
  removes unused values.
- `scalar_graphs(slots)` also propagates branch conditions, bypasses jumps
  and merges blocks immediately after constant folding. This is the scalar
  pass order used by the Coil adapter with optimization enabled. The adapter
  separately places blocks after rewriting.
- Pass `true` for `slots` when you want [stack field promotion](typed.md#promoting-stack-fields-to-ssa).
  With `false` the pipeline skips that analysis.
- An empty list passes the original callback through. For example, use
  `with_passes(raw, Vec::new(), [reorder])` to schedule graphs alone.

To choose your own passes, supply a `Vec<Function -> Function>` and a
`Vec<Graph -> Graph>`. For private memory, consider [load forwarding](graph-forward.md)
before [removing overwritten stores](dead-stores.md), then remove dead
values. After a pass unifies local values, [merge matching block
parameters](coalesce-params.md) before removing dead values. For loops, run [vectorization](vectors.md#automatic-loop-vectorization)
and [integer reductions](vector-reductions.md) while the expected loop
structure is still present. Append `reorder` after any pass that changes
control flow. Select vector passes according to the destination and workload.

For fixed copy helpers with a known contract, [expand short moves](small-moves.md)
after folding lengths and before inlining the remaining calls. Handle
the fallible graph transformation before passing the result to the emitter.

## Validation and module state

Each nonempty list validates the input and every intermediate result.
Invalid IR or a signature change returns an error before the definition
reaches the underlying emitter. The caller can correct and retry the
definition. A custom pass must preserve observable effects and semantics.
Validation checks structure and types. It cannot prove behavioral equivalence.

The wrapper and the original emitter share declarations, symbol IDs,
source line callbacks, and the same output object. This lets you compile
individual definitions with different policies. Finish the module once.
For an `ObjectWriter`, wrap its `code` field and continue adding data with
the original writer. Raw artifacts and data definitions bypass IR passes.

To inspect the optimized IR or attach source positions after rewriting,
run `transform_many` or [`transform_graph_many`](blocks.md#validation-passes-and-emission)
directly and submit the result to the original emitter. Passes can change
local IDs, block numbers and the sequence of calls.
