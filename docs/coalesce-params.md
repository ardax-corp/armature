# Coalescing repeated block parameters

Use `armature::coalesce_params::coalesce_params` with `transform_graph`
or `transform_graph_many` to shrink repeated payloads on jumps and
branches. Two positions can share one parameter if every incoming edge
passes the same local value ID to both positions. The value can differ
between edges.

In this example both branch arms jump to the same block. Each arm
supplies a different input twice. Both operands of the addition are
live, so removing unused values alone would retain both parameters.

```coil
use tests::assert;
use armature::coalesce_params::coalesce_params;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::ir::{Binary, Node, Width};

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w, Width::Bool]);
    entry.exit = Exit::Branch(2, new Edge(1, [0, 0]), new Edge(1, [1, 1]));
    let sum = Block::new([w, w]);
    let x = sum.push(Node::Apply(Binary::Add, 0, 1));
    sum.exit = Exit::Return(x);
    let g = new Graph([entry, sum], w);
    let out = match transform_graph(g, coalesce_params) {
        Ok(result) => result,
        Err(_) => { raise "invalid graph"; },
    };
    assert!(out.blocks[1].params.len() == 1);
    assert!(out.blocks[1].nodes[0] == Node::Apply(Binary::Add, 0, 0));
}
```

For [source-mapped graphs](pipeline.md#preserve-source-positions-through-optimization),
use `armature::coalesce_params::coalesce_params_tracked`. Parameters
have no source entries, so shrinking the argument list leaves every
operation and exit at its original source position.

## Guarantees and limits

- The first occurrence keeps its position relative to the other retained
  parameters. The pass renumbers local uses and removes the corresponding
  duplicate arguments on every incoming edge. All nodes, including calls
  and stores, stay in execution order.
- Block zero keeps its full external signature, including on backedges.
  Blocks without incoming edges keep all parameters. Both branch arms,
  loop edges and edges from unreachable blocks participate in the check.
- The pass compares IDs on the original edges once. It deliberately
  skips equal constants from distinct nodes and equalities that would
  require reasoning through a loop. A merge can expose duplicates at a
  downstream block for another invocation. Use
  `dead::remove_dead_values` separately to remove unused parameters.
- The first incoming edge groups positions by argument ID. Later edges
  split those groups using lists indexed by local ID. No pairwise
  parameter comparisons or fixed-point iteration are needed. Time is
  linear in graph size including edge arguments. Temporary storage
  scales with the block and parameter counts plus the largest block.
