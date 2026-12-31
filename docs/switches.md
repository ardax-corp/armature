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

## Unsigned switches

Use `armature::switches::lower_unsigned(graph, source, selector, cases, fallback)`
with the same `Case` and `Edge` types. The selector width determines how to
write a key.

| Selector | `lower` | `lower_unsigned` |
| --- | --- | --- |
| I32 | −2147483648 through 2147483647 | 0 through 4294967295 |
| I64 | Signed Coil `int` | All 64 bits of a Coil `int`, interpreted as unsigned |

For example, to dispatch on unsigned I32 in the example above, import and
call `lower_unsigned` and replace −2 and −1 with 4294967294 and 4294967295.
Those two cases form one run. Zero remains separate. For unsigned I64,
`new Case(-1, hit)` matches 18446744073709551615. The selector passed as an
edge argument always retains its original bits.

## Lowering several switches

Use `lower_many(graph, sites)` to fill several unset exits together. Each
`Dispatch` gives the source block, local selector ID, cases, fallback and
a Boolean that selects unsigned ordering. This example tests a signed
tag and an unsigned index. It returns the third input when the tag is
−1 and the index is 4294967295. Otherwise it returns the fourth input.

```coil
use armature::graph::{Block, Edge, Exit, Graph, validate_graph};
use armature::ir::Width;
use armature::switches::{Case, Dispatch, lower_many};
use tests::assert;

fn main() {
    let w = Width::I32;
    let entry = Block::new([w, w, w, w]);
    let check = Block::new([w, w, w]);
    let end = new Block([w], Vec::new(), Exit::Return(0));
    let g = new Graph([entry, check, end], w);
    let next = new Edge(1, [1, 2, 3]);
    let hit = new Edge(2, [1]);
    let sites: Vec<Dispatch> = [
        new Dispatch(0, 0, [new Case(-1, next)], new Edge(2, [3]), false),
        new Dispatch(1, 0, [new Case(4294967295, hit)], new Edge(2, [2]), true),
    ];
    let out = match lower_many(g, sites) {
        Ok(result) => result,
        Err(_) => { raise "invalid switch batch"; },
    };
    assert!(validate_graph(out).is_ok());
}
```

All sources and targets refer to the **original** graph. A switch can
target any original block, including itself, another switch in the batch
or a block whose exit is still unset. A nonempty batch also checks existing
jump and branch destinations. This prevents a dangling edge from landing
in a newly generated decision tree. A repeated source produces
`AlreadyTerminated`. An empty batch returns the input unchanged.

The builder appends trees in site order to a single output vector. It
checks original block destinations once and processes each site's cases
independently. The input graph remains unchanged even if a later site
fails. Validate the complete graph after filling any remaining exits.

## Validation

All three builders return `Result<Graph, SwitchError>`. The source must exist
(`InvalidBlock`) and have an unset exit (`AlreadyTerminated`). The selector
must be an existing I32 or I64 value (`InvalidSelector`).
Out-of-range I32 keys produce `KeyRange`. Repeated keys produce
`DuplicateKey`, even when they have identical edges or match the fallback.
Both errors report the key as supplied.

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
using the selected ordering. For unsigned switches, the builder biases the
keys by the sign bit during construction so runs can span the sign-bit
boundary. It restores the constants and emits unsigned comparisons directly.
This avoids extra runtime instructions and extra block parameters for the bias.

Leaves use equality for a single key. A closed range uses a wrapping
subtraction followed by one unsigned comparison `(key - low) <= (high - low)`.
Known bounds from earlier splits and type limits can simplify the test or
eliminate it entirely.

Run `coil test --root src --root ../coil-stdlib/src tests/switches.coil`
for validation and tree shape tests. Run `scripts/check-switches.sh --cross`
to emit all target objects and execute the Linux fixtures against a C
oracle. Omit `--cross` to execute only x86-64 Linux. Set
`ARMATURE_GRAPH_FIXTURES` to retain macOS and Windows objects as
`<target>-switch.o` for native testing.
