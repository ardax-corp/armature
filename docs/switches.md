# Integer switches

Use `armature::switches::lower(graph, source, selector, cases, fallback)` to
fill one unset [block exit](blocks.md). This example emits a function with
C signature `int64_t route(int32_t key, int64_t left, int64_t right)`. Keys
−2 through 0 and 42 return `left`. All other keys return `right`.

```coil
use armature::graph::{Block, Edge, Exit, Graph};
use armature::ir::Width;
use armature::switches::{Case, lower};
use armature::targets::open_target;

fn main() {
    let w = Width::I64;
    let entry = Block::new([Width::I32, w, w]);
    let end = Block::new([w]);
    end.exit = Exit::Return(0);
    let g = new Graph([entry, end], w);
    let hit = new Edge(1, [1]);
    let cases: Vec<Case> = [
        new Case(42, hit),
        new Case(-2, hit),
        new Case(-1, hit),
        new Case(0, hit),
    ];
    let dispatch = match lower(g, 0, 0, cases, new Edge(1, [2])) {
        Ok(graph) => graph,
        Err(_) => {
            raise "invalid switch";
        },
    };
    let writer = open_target("x86_64", true)?;
    if writer.graph("route", dispatch).is_err() {
        raise "emission failed";
    }
    let object = writer.finish().unwrap_or(Vec::new());
    if object.len() == 0 {
        raise "empty object";
    }
}
```

The selector and all edge arguments are value IDs local to the source
block. Arguments can include computed values and may repeat or change order.
Targets must already exist, including loop headers. Other blocks can still
have unset exits. The returned graph preserves existing block and value IDs
and appends any new blocks. Check the finished graph with `verify_graph` or
a [target writer](targets.md).

## Validation

`lower` returns `Result<Graph, SwitchError>`. The source must exist
(`InvalidBlock`) and have an unset exit (`AlreadyTerminated`). The selector
must be an existing I32 or I64 value (`InvalidSelector`). Express keys as
signed integers of that width. For example, use −1 for the all-ones I32
bit pattern. Out-of-range I32 keys produce `KeyRange`. Repeated keys produce
`DuplicateKey`, even when they have identical edges or match the fallback.

`InvalidGraph(Error)` carries errors from source type inference, edge checks
or generated block parameter limits. Each generated block accepts at most
256 distinct inputs, including the selector. A child receives only values
needed in its subtree, each passed once. Final edges restore the original
argument order and multiplicity.

## Generated code

Sorted input skips sorting. The builder drops cases identical to the
fallback and merges consecutive keys only when the target and ordered
arguments match. Zero remaining runs yield a jump. For `r` remaining runs,
a balanced tree takes at most `ceil(log2(r)) + 1` comparisons per dispatch.
It uses ordinary graph operations and needs no jump table or relocations
for table entries.

Each split tests the selector against the first key in the right subtree
using signed ordering. Leaves use equality for a single key. A closed
range uses a wrapping subtraction followed by one unsigned comparison
`(key - low) <= (high - low)`. Known bounds from earlier splits and signed
type limits can simplify the test or eliminate it entirely.

Run `coil test --root src --root ../coil-stdlib/src tests/switches.coil`
for validation and tree shape tests. Run `scripts/check-switches.sh --cross`
to emit all target objects and execute the Linux fixtures against a C
oracle. Omit `--cross` to execute only x86-64 Linux. Set
`ARMATURE_GRAPH_FIXTURES` to retain macOS and Windows objects as
`<target>-switch.o` for native testing.
