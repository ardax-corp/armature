# Forwarding loads in graphs

Use `armature::graph_forward::forward_graph_loads` with `transform_graph`
or `transform_graph_many`. The [standard scalar pipeline](pipeline.md)
already includes this pass, in turns with value reuse. It reuses an earlier
load or a full-width store result in the same block. It can also reuse
an existing block parameter when every incoming edge supplies a
matching value. One predecessor can supply a load and another a store.

Here the entry block passes the stored value and address in reverse
order. The second block can return parameter zero without reading memory.
The store remains observable to the caller.

```coil
use tests::assert;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::graph_forward::forward_graph_loads;
use armature::ir::{Node, Width};

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let stored = entry.push(Node::StoreAt(0, 8, 1));
    entry.exit = Exit::Jump(new Edge(1, [stored, 0]));
    let end = Block::new([w, w]);
    let read = end.push(Node::LoadAt(w, 1, 8));
    end.exit = Exit::Return(read);
    let g = new Graph([entry, end], w);
    let out = match transform_graph(g, forward_graph_loads) {
        Ok(result) => result,
        Err(_) => { raise "invalid graph"; },
    };
    assert!(out.blocks[0].nodes.len() == 1);
    assert!(out.blocks[1].nodes.len() == 0);
    if let Exit::Return(id) = out.blocks[1].exit {
        assert!(id == 0);
    } else {
        assert!(false);
    }
}
```

## Pass a read to a successor

For example, suppose one branch reads a field and another updates it.
Pass the current field value and the base pointer to the join in the
same order on both paths. Here the entry block receives the base pointer,
a replacement value and a flag that selects the read path.

```coil
use tests::assert;
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::graph_forward::forward_graph_loads;
use armature::ir::{Node, Width};

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w, Width::Bool]);
    entry.exit = Exit::Branch(2, new Edge(1, [0]), new Edge(2, [0, 1]));
    let read = Block::new([w]);
    let old = read.push(Node::LoadAt(w, 0, 8));
    read.exit = Exit::Jump(new Edge(3, [old, 0]));
    let write = Block::new([w, w]);
    let updated = write.push(Node::StoreAt(0, 8, 1));
    write.exit = Exit::Jump(new Edge(3, [updated, 0]));
    let end = Block::new([w, w]);
    end.exit = Exit::Return(end.push(Node::LoadAt(w, 1, 8)));
    let g = new Graph([entry, read, write, end], w);
    let out = match transform_graph(g, forward_graph_loads) {
        Ok(result) => result,
        Err(_) => { raise "invalid graph"; },
    };
    assert!(out.blocks[3].nodes.len() == 0);
    assert!(out.blocks[3].exit == Exit::Return(0));
}
```

Block 3 can reuse parameter zero for `Node::LoadAt(Width::I64, 1, 8)`.
The read path accesses the field once. The write path never needs a
read. If either path calls a function after accessing the field, the join
must read it again. The pass leaves the parameter list unchanged, so
passing a value solely for this optimization can increase register pressure.

## Keep source positions

Use `armature::graph_forward::forward_graph_loads_tracked` with the
[tracked pipeline](pipeline.md#preserve-source-positions-through-optimization).
A forwarded load loses its source key. The earlier load or store keeps
its own key. When a parameter replaces the load, no new source position
is needed. In the example above, passing rows `[[10, 11], [20, 21]]`
to `armature::places::transform(g, rows, [forward_graph_loads_tracked])?`
returns the optimized graph and `[[10, 11], [21]]`. Both exits retain
their original keys.

## Safety and cost

- The [memory access rules](memory.md#access-rules) apply. The base ID,
  byte displacement and type must all match. Ordinary accesses have
  displacement zero. Narrow reads also require the same byte count,
  extension and result type. A signed and an unsigned byte read can
  produce different values even when the address is identical. Narrow
  writes invalidate overlapping bytes but never supply a cached value.
- Writes preserve disjoint byte ranges on the same base. Different
  bases may alias unless both are distinct direct stack slot definitions
  in this block and both ranges are within bounds. A call, atomic helper
  or buffer kernel clears the cache.
- Each incoming edge must pass the base and the load result, full-width
  store result or stored input in matching parameter positions. Both arms of a branch
  count, even with a common target. Only accesses in the immediate
  predecessor qualify. Block zero has an external caller, so it never
  inherits facts from backedges.
- The pass skips the incoming edge table when only the entry block
  reads memory. With no incoming facts, a block needs a load following
  another load or a full-width store to start the rewrite.
- Each block tracks up to eight accesses. Eviction or duplicated edge
  arguments can cost a match. With this fixed bound, time scales linearly
  with graph size including edge arguments. Temporary storage scales with
  the block count and the largest block. Only blocks with a replacement
  rebuild their node list and renumber local IDs.

The pass preserves the CFG, parameter lists and all writes. Run
`armature::dead::remove_dead_values` afterwards to trim unused parameters
and computations. For straight-line functions, see
[`forward_loads`](memory.md#forward-repeated-loads).
