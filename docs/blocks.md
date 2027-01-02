# Typed branches and loops

Use `armature::graph` when a function has several possible paths or a loop.
Each block contains [typed nodes](typed.md), then one exit. The first
block receives the C arguments. Other blocks receive values from jumps.
There is no implicit fallthrough. For direct references across blocks,
see [function-wide value IDs](#function-wide-value-ids).

For a multiway exit, [build an integer switch](switches.md) from
case keys and existing destination edges. The builder emits ordinary
branches, so it works with the same graph passes and backends.

## Example

This complete program builds `uint64_t distance(uint64_t a, uint64_t b)`.
The entry block sends the larger value first. Both paths share the same
subtraction. A separate return block demonstrates how to merge a common
epilogue into its only predecessor. The result is a linkable AArch64 object in memory.

```coil
use armature::Target;
use armature::ir::{Width, Node, Binary};
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::simplify::simplify_branches;
use armature::merge::merge_blocks;
use armature::dead::remove_dead_values;
use armature::elf::graph_object;

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let smaller = entry.push(Node::Apply(Binary::LtU, 0, 1));
    entry.exit = Exit::Branch(smaller, new Edge(1, [1, 0]), new Edge(1, [0, 1]));

    let diff = Block::new([w, w]);
    let value = diff.push(Node::Apply(Binary::Sub, 0, 1));
    diff.exit = Exit::Jump(new Edge(2, [value]));

    let end = Block::new([w]);
    end.exit = Exit::Return(0);

    let graph = new Graph([entry, diff, end], w);
    let simplified = transform_graph(graph, simplify_branches)?;
    let merged = transform_graph(simplified, merge_blocks)?;
    let compact = transform_graph(merged, remove_dead_values)?;
    let object = graph_object(Target::Aapcs64, "distance", compact)?;
}
```

Save this as `demo.coil` in the checkout and run
`coil --root ../coil-stdlib/src demo.coil`. For an executable example
that writes an object to disk, [examples/blocks.coil](../examples/blocks.coil)
compiles a loop that repeatedly swaps two values.

```sh
coil --root ../coil-stdlib/src examples/blocks.coil -- x86_64 > swaps.o
readelf -Ws swaps.o
```

## Building a graph

1. Construct each block with `Block::new(parameter_widths)`. Use
   `Vec::new()` for an empty list. Within each block, parameter IDs start
   at zero. Each `push` returns the next local ID.
2. Set `block.exit` before inserting the block into the graph. Use
   `Exit::Return(id)` for a result, `Exit::Jump(edge)` for an unconditional
   transfer or `Exit::Branch(condition, yes, no)` for a choice. Use
   [`Exit::Tail(id)`](#tail-calls) to end with a call. The
   condition must be [Bool](typed.md#booleans) or I32. False or zero selects `no`.
   True or any nonzero I32 selects `yes`.
3. Build each edge with `new Edge(destination, ids)`. The destination is
   an index into the final block vector. The IDs are local to the source.
   Each ID must match the corresponding destination parameter's width.
   An edge can repeat, reorder or omit values. All arguments are read
   before any destination parameter changes. An edge back to the same
   block is a loop. Loops may run forever.
4. Use `new Graph(blocks, result_width)`. The parameters of block zero
   and the common return width form the public signature. Only values
   received or defined in a block are available there. To carry a value
   across several blocks, pass it through each intervening edge.

## Floating-point branches

Use F32 and F64 in parameters, nodes, calls and return values just as
in [scalar functions](floating.md). Convert precision explicitly before
an edge. Use `Node::CompareFloat` to produce the Bool for a branch.
A floating value by itself is an invalid branch condition.

This example returns the first argument when it is strictly less than
the second. It returns the second argument on ties and whenever either
input is NaN. That choice matters for signed zero and NaN payloads.

```coil
use armature::graph::{Block, Edge, Exit, Graph};
use armature::ir::{FloatCmp, Node, Width};
use armature::elf::graph_object;
use armature::Target;

fn main() {
    let d = Width::F64;
    let entry = Block::new([d, d]);
    let less = entry.push(Node::CompareFloat(FloatCmp::Lt, 0, 1));
    entry.exit = Exit::Branch(less, new Edge(1, [0]), new Edge(1, [1]));
    let end = Block::new([d]);
    end.exit = Exit::Return(0);
    let g = new Graph([entry, end], d);
    let object = graph_object(Target::SystemV64, "choose_double", g)?;
}
```

See [the floating-point example](../examples/floating.coil) for a bounded
loop with a named call and a rotation of two arrays. A jump to block zero
replaces its parameter values without reloading the original C arguments.
The same rules apply to [scheduled graphs](#function-wide-value-ids).

## Function-wide value IDs

Use `armature::ssa` when a definition should be available later without
a parameter on every intervening block. A value is available if its
definition **dominates** the use. Every path from entry to the use must
pass through the definition. Within a block the definition must come
first. Keep explicit parameters for values that change across paths,
such as a loop counter.

This example emits an object for `uint64_t add_if_set(uint64_t x, uint64_t y)`.
Both successors can read the original inputs. Neither edge passes arguments.

```coil
use armature::ssa::{Builder, analyze, localize};
use armature::graph::{Exit, Edge};
use armature::ir::{Node, Binary, Width};
use armature::elf::graph_object;
use armature::Target;

fn main() {
    let w = Width::I64;
    let b = Builder::new([w, w]);
    let zero = b.push(Node::Const(w, 0));
    let set = b.push(Node::Apply(Binary::Ne, 0, zero));
    b.end(Exit::Branch(set, new Edge(1, []), new Edge(2, [])));

    let _ = b.begin(Vec::new());
    let sum = b.push(Node::Apply(Binary::Add, 0, 1));
    b.end(Exit::Return(sum));

    let _ = b.begin(Vec::new());
    b.end(Exit::Return(1));

    let p = b.finish(w);
    let facts = analyze(p)?;
    let g = localize(p)?;
    let object = graph_object(Target::SystemV64, "add_if_set", g)?;
}
```

`Builder::new(params)` starts block zero. Call `end(exit)` to terminate
the current block, then `begin(params)` to start the next one. Its return
value is the first parameter ID, or the next available ID for an empty
parameter list. Each `push` returns the new function-wide value ID.
Edge targets always refer to **block indices** in insertion order. Check
edge arguments at the source exit. A parameter of the destination cannot
supply its own initial value.

For a frontend that knows all blocks in advance, construct
`new Procedure(blocks, result)` directly. Number definitions densely from
zero in block order, parameters first, followed by nodes. A dominating
block can appear later in layout than its uses. `Block.push` returns a
local ID, so use `Builder.push` or add the block's base when assigning
function-wide numbers.

### Analysis and conversion

| API in `armature::ssa` | Result |
| --- | --- |
| `analyze(p)?` | Verified widths, definition blocks, uses and control flow |
| `number_graph(g)?` | A verified block-local graph converted to a procedure, preserving explicit parameters and block order |
| `transform(p, pass)?` | A verified `Procedure -> Procedure` rewrite with an unchanged entry signature and result |
| `localize(p)?` | A validated block-local graph for `generate_graph`, `graph_for` or any `GraphBackend` |

Call `localize` directly for emission. It runs its own checks. Use
`analyze` separately when a pass needs the information. Recompute facts
after editing a procedure. Inserting a definition shifts subsequent IDs.

- `facts.base[b]` through `facts.base[b + 1] - 1` belong to block b.
  `owner[v]`, `widths[v]` and `uses[v]` give the defining block, type
  and syntactic read count. Repeated call or edge arguments count separately.
- `facts.live_inputs()` lists additional values needed on entry to each
  block, including those passed through to later uses. Each list is in
  ascending ID order and excludes explicit block parameters.
- `facts.flow.order` lists reachable blocks in reverse postorder.
  `rank[b]` gives a block's position, or −1 for an unreachable block.
  `parent[b]` gives its immediate dominator, with zero for entry and −1
  for unreachable blocks. `dominates(a, b)` includes a reachable block
  dominating itself. It returns false for invalid or unreachable indices.
- Predecessors of b occupy `flow.predecessors` from `starts[b]` up to
  `starts[b + 1]` exclusive. Parallel edges repeat the source block.
  Use `armature::flow::analyze_flow(blocks)?` to check only topology
  and compute this information without validating instructions.

`analyze` reports `InvalidValue(block, id)` for unknown values,
`NotDominating(block, id)` for unavailable cross-block definitions and
`InvalidOperand(instruction, id)` for invalid instruction operands.
Unreachable blocks must still be well typed and use only values defined
within that block. `localize` drops them and renumbers surviving targets.
It preserves the relative layout of live blocks. It appends live inputs
after explicit parameters, so the current native limit of 256 parameters
per block still applies at emission.

## Loop-aware layout

Use `scheduled_graph(p)?` from `armature::ssa` in place of `localize(p)?`
to group loops before emission. For a block-local graph, pass
`armature::loops::reorder` to `transform_graph`. Both approaches remove
unreachable blocks, remap jump targets and preserve the entry block.
Direct `generate_graph` still respects your layout. Choose that path
when you already have a block order, for example from profile data.

This example stores the return block between a loop header and its body.
The scheduled graph puts the body next to the header. The limit in
parameter zero is live across the back edge. The counter changes on
every iteration and gets a fresh value at the header.

```coil
use armature::ssa::{Builder, analyze, scheduled_graph};
use armature::graph::{Exit, Edge, generate_graph};
use armature::ir::{Node, Binary, Width};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let b = Builder::new([w]);
    let zero = b.push(Node::Const(w, 0));
    b.end(Exit::Jump(new Edge(1, [zero])));

    let counter = b.begin([w]);
    let done = b.push(Node::Apply(Binary::Eq, counter, 0));
    b.end(Exit::Branch(done, new Edge(2, [counter]), new Edge(3, [])));

    let result = b.begin([w]);
    b.end(Exit::Return(result));

    let _ = b.begin(Vec::new());
    let one = b.push(Node::Const(w, 1));
    let next = b.push(Node::Apply(Binary::Add, counter, one));
    b.end(Exit::Jump(new Edge(1, [next])));

    let p = b.finish(w);
    let facts = analyze(p)?;
    let schedule = facts.schedule();
    let carried = schedule.crosses_back_edge[0];
    let graph = scheduled_graph(p)?;
    let bytes = generate_graph(new SystemV(), graph)?;
}
```

For emission alone, call `scheduled_graph` directly. For a pass that
needs value lifetimes, call `facts.schedule()`. The schedule uses the
original IDs. Recompute it after changing the procedure.

| Field | Interpretation |
| --- | --- |
| `schedule.layout.order` | Original block indices in emission order, here [0, 1, 3, 2] |
| `layout.position[b]` | Position of original block b, or −1 if unreachable |
| `layout.depth[b]` | Number of enclosing loops, including a loop headed by b |
| `layout.header[b]` | Innermost loop header, or −1 outside loops |
| `layout.outer[b]` | Enclosing header, excluding b itself, or −1 |
| `layout.limit[h]` | Exclusive end of a loop starting at position `layout.position[h]` |
| `schedule.inputs[b]` | Additional live inputs in the same format as `facts.live_inputs()` |
| `schedule.first[v]`, `schedule.last[v]` | Inclusive layout positions from definition through last use or live predecessor exit, both −1 for unreachable definitions |
| `schedule.crosses_back_edge[v]` | The same value ID must survive an edge to an equal or earlier position |

`facts.uses[v]` still counts syntactic reads. An edge argument counts
as a use at the source. Its destination parameter has a separate ID,
so passing an argument alone does not extend the source ID's lifetime.
These ranges can contain gaps. They do not prove a value is live at
every intervening instruction.

For control flow alone, use `armature::loops::layout(facts.flow)`.
A multi-entry cycle is one flat region. `layout.irreducible[h]` is
true at its first block h. Here h is a layout representative. Use
`facts.flow.dominates` for actual dominance queries.

## Runtime traps

Use `Exit::Trap(reason, site)` to end a block without returning. Both
arguments are local I64 **value IDs**. Your frontend chooses their meaning.
For example, use a small reason code and an index into a source location
table. Use an I64 constant of zero for an unknown site.

```coil
use armature::graph::{Block, Exit};
use armature::ir::{Node, Width};

fn failure_block() -> Block {
    let fail = Block::new(Vec::new());
    let reason = fail.push(Node::Const(Width::I64, 7));
    let site = fail.push(Node::Const(Width::I64, 42));
    fail.exit = Exit::Trap(reason, site);
    return fail;
}

fn main() {
    let _ = failure_block();
}
```

Append this block to the graph and send the failing branch to it with an
empty argument list. To report the failure first, insert
`let _ = fail.push(Node::Direct("report", [reason, site], Width::I64));`
before setting the exit. Emit an ELF object and link your own
`uint64_t report(uint64_t reason, uint64_t site)`. Armature ignores the
return value. If the handler returns, execution still traps. The bare exit
requires no runtime symbol and works in raw code.

To track the emitted instruction, create a fresh
`let log = new TrapLog(Vec::new());` from `armature::graph` per function.
Use `Exit::TrapAt(reason, site, key, log)` with a frontend integer key.
Include this variant when matching exits exhaustively. After successful
emission, read `log.sites` in layout order. Each pair holds the key and
function-relative byte offset immediately after the trap. For built-in
targets use `spec.trap_offset(end)` to get the instruction start.
Custom machines define their own trap encoding. Failed branch layout
attempts leave no entries.

At a trap, Linux targets restore the entry stack pointer. [Windows x64](modules.md#windows-x64-stack-walking) and
[macOS compact unwind](modules.md#macos-compact-unwind) keep the frame
record for stack walking. The first two integer argument registers hold the reason and site,
respectively. The instructions are UD2 on x86-64, BRK #0 on AArch64 and
EBREAK on RV64. Treat the fault as terminal. Resuming past it is unsupported.

[The checked shift example](../examples/traps.coil) uses one unsigned
comparison against 64 to reject both negative and oversized I64 counts.
Ordinary shifts still mask the count. Keep the guard even when the shift
result goes unused. A pass can remove a proven unreachable failure path,
but must preserve the order of reachable traps, calls and stores.

## Tail calls

Use `Exit::Tail(id)` to end a graph with a call that takes the place of
the current function. Push the call as the last node of its block and
pass its ID. The function restores its registers, removes its stack frame
and jumps to the callee, which returns straight to the original caller. A
chain of such calls runs in constant stack space.

This module defines two functions that call each other. Each returns
after `n` steps without using more stack than a single call.

```coil
use armature::graph::{Block, Edge, Exit, Graph};
use armature::ir::{Binary, Node, Prototype, Width};
use armature::tail_calls::tail_fits;
use armature::targets::{PlatformAbi, TargetSpec};

fn parity(string other, int answer) -> Graph {
    let w = Width::I64;
    let entry = Block::new([w]);
    let zero = entry.push(Node::Const(w, 0));
    let more = entry.push(Node::Apply(Binary::Ne, 0, zero));
    entry.exit = Exit::Branch(more, new Edge(1, [0]), new Edge(2, []));

    let next = Block::new([w]);
    let one = next.push(Node::Const(w, 1));
    let less = next.push(Node::Apply(Binary::Sub, 0, one));
    next.exit = Exit::Tail(next.push(Node::Direct(other, [less], w)));

    let done = Block::new(Vec::new());
    done.exit = Exit::Return(done.push(Node::Const(w, answer)));
    return new Graph([entry, next, done], w);
}

fn main() {
    let spec = TargetSpec::baseline(PlatformAbi::LinuxAapcs64);
    let sig = new Prototype([Width::I64], Width::I64);
    if !tail_fits(spec, sig, sig) {
        raise "use an ordinary call";
    }
    let m = spec.open(false)?;
    for step in [("even", "odd", 1), ("odd", "even", 0)] {
        let (name, other, answer) = step;
        if let Err(e) = m.graph(name, parity(other, answer)) {
            raise e.show();
        }
    }
    let object = m.finish();
}
```

- Use `Node::Direct`, `Node::Call`, `Node::Indirect` or `Node::IndirectAt`.
  Variadic calls and packed vector calls are rejected.
- The call must have the same result width as the graph. Otherwise
  validation reports `WrongResult`. A function that returns Void can end
  with a Void call.
- The stack arguments of the callee must fit where this function received
  its own. Ask `armature::tail_calls::tail_fits(spec, caller, callee)` with
  both prototypes before building the graph. If it returns false, make an
  ordinary call and return its ID. Emission returns `Error::Unsupported`
  for a tail call that does not fit.
- **Never pass the address of a local slot.** The frame is gone when the
  callee starts. Armature does not check this. On Windows x64, vectors,
  I128 and two-word records are themselves passed as the address of a copy
  in the frame, so `tail_fits` returns false for them. Ask with the original
  types: after `PairPlan.lower_call` such a struct is only an I64, the address
  of a slot.
- For an [indirect result](calls.md#indirect-struct-results), pass the
  result address that this function received as the first argument.
- A call with a [cleanup action](modules.md#protect-a-direct-graph-call)
  needs its frame and cannot be a tail call. Other calls of the same graph
  can have one.
- The result is exactly what the callee returns. C leaves the upper bits of
  a returned `_Bool` undefined on x86-64 and AArch64. If your callers read
  a wider integer, normalize the result after an ordinary call.

WebAssembly needs no room for arguments, so `tail_fits` does not apply
there: every call with the right result can end a graph. It becomes
`return_call` or `return_call_indirect`, which
[need an engine with tail calls](wasm.md#control-flow-and-locals).

Debuggers and profilers see the callee as called by the original caller.
For `Node::IndirectAt` the log gets the offset of the jump. Passes treat
the call as an ordinary node and keep it last. [Inlining](#inlining-direct-calls)
replaces a tail call to the inlined function with its body. Tail calls
inside the body stay tail calls only in that case, and become ordinary
calls everywhere else.

`scripts/check-graph-runtime.sh tail_calls --cross` runs chains of ten
million calls with stack arguments, pairs, floats, buffers and saved
registers. The [random graphs](differential.md#mixed-types-traps-and-rounding)
also end with calls and check the unwind information at each instruction.

## Validation, passes and emission

`verify_graph(g)` returns a width vector for each block. It checks every
block, even when the entry cannot reach it. Use `validate_graph(g)?`
when you only need to check the graph. It performs the same checks and
reuses one width vector across blocks. In addition to [node errors](typed.md),
both report the following errors from `armature::ir::Error`.

| Error | Meaning |
| --- | --- |
| `EmptyGraph`, `MissingExit(block)` | Entry or terminator is missing |
| `InvalidLocal(block, id)` | An exit reads an unknown value |
| `InvalidTrapOperand(block, id)` | A reason or site is not I64 |
| `InvalidCondition(block)` | The condition has the wrong width |
| `InvalidTail(block, id)` | The ID is not that of the last node, or that node is not a call that [can end a graph](#tail-calls) |
| `InvalidTarget(source, destination)` | A destination block is missing |
| `EdgeArity(source, destination)` | The argument count differs |
| `EdgeWidth(source, destination, index)` | Argument at this position has the wrong width |
| `JumpRange(block)` | Encoded displacement is out of range |

`transform_graph(g, pass)` runs a `Graph -> Graph` pass and verifies both
sides, including signature preservation. For a sequence, use
`transform_graph_many(g, passes)?` from `armature::graph` as in the
[branch propagation example](#propagating-branch-conditions-across-blocks).
Each pass receives the preceding result in list order. The input and
each result are validated once. Four passes require five checks. The first
error stops execution, even if a later pass could remove the invalid block.
An empty list validates and returns the input. The batch reuses one
scratch row for inferred widths across blocks and passes. To apply a list
to a whole module, [wrap the emitter](pipeline.md).

For a custom pass that only needs the current block's types, allocate
a separate `Vec<Width>` once and call
`armature::ir::fill_widths(scratch, block.params, block.nodes)?` on each
block. A successful call replaces the row with parameter widths followed
by node widths in local ID order. Never use the row as the parameter
vector itself. Discard partial results on error. The next call clears
the row before checking any operands. Use `verify_graph` when the pass
needs all rows at once or must also validate exits and edges.

The optional
`armature::reachability::remove_unreachable` pass walks from block zero,
removes disconnected blocks and updates edge destinations.

### Simplifying branches

Run `transform_graph(g, simplify_branches)?` from
`armature::simplify` before merging blocks. This optional pass replaces
a branch with a jump in three cases.

- The condition is a Bool or I32 literal. Only the low 32 bits of an I32
  count, so `4294967296` takes the false edge.
- The condition compares two integer literals or compares an integer
  value to itself. Signed and unsigned comparisons follow the operand
  width. Floating-point self-comparisons stay dynamic because of NaNs.
- Both edges have the same destination and the same argument IDs in the
  same order. A branch that sends different values to a shared block
  still selects between those values.

For dynamic conditions, the pass also bypasses redundant Bool conversions.
For example, if `cmp` is the I32 result of an integer comparison, a
branch on `Node::Convert(Conversion::ToBool, cmp)` can test `cmp` directly.
The same applies to I32 parameters and literals. A branch on
`Conversion::BoolToI32` can test the original Bool. I64 and I128 inputs
still need a full-width nonzero test.

Follow this pass with `remove_dead_values` to discard conversions that
have no remaining uses. This lets a target combine the comparison and
branch. If you also pass the Bool to a function or another block, that
use keeps its declared type and value.

The pass examines local definitions only. It keeps block and value IDs,
calls, stores and all nodes in place. It returns the input graph if no
branch changes. After a change it shares the existing node lists.
The [example](#example) shows the pass order. Its comparison depends on
two arguments, so it stays dynamic. If both operands were the same ID,
the less-than test would always take the false edge.

### Propagating branch conditions across blocks

Choose `propagate_branches` in place of `simplify_branches` to include
constants passed through block parameters. It performs the local checks
too. A parameter is constant when every executable incoming edge supplies
the same value. Different parameters of the same block can have different
answers. For example, both paths here send a true flag, but the caller
chooses which integer to return.

```coil
use armature::graph::{Block, Edge, Exit, Graph, transform_graph_many};
use armature::ir::{Node, Width};
use armature::simplify::propagate_branches;
use armature::jumps::bypass_jumps;
use armature::merge::merge_blocks;
use armature::dead::remove_dead_values;
use armature::graph::generate_graph;
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let entry = Block::new([Width::Bool, w, w]);
    let flag = entry.push(Node::Const(Width::Bool, 1));
    entry.exit = Exit::Branch(0, new Edge(1, [flag, 1]), new Edge(1, [flag, 2]));
    let join = Block::new([Width::Bool, w]);
    join.exit = Exit::Branch(0, new Edge(2, [1]), new Edge(3, [1]));
    let done = Block::new([w]);
    done.exit = Exit::Return(0);
    let fail = Block::new([w]);
    fail.exit = Exit::Trap(0, 0);
    let g = new Graph([entry, join, done, fail], w);
    let passes: Vec<Graph -> Graph> = [propagate_branches, bypass_jumps, merge_blocks, remove_dead_values];
    let compact = transform_graph_many(g, passes)?;
    let code = generate_graph(new SystemV(), compact)?;
}
```

The join becomes a jump. Bypassing it sends each selected integer directly
to the return block. Merging removes the unreachable trap and dead value
elimination drops the flag. The entry branch still selects the data.
Entry parameters always represent unknown caller inputs, even with jumps
back to entry. A loop that first supplies true and later false keeps its
dynamic test.

The worklist tracks literals, forwarded parameters and integer comparisons
of known operands. To evaluate arithmetic on literals, run
[`fold_graph_constants`](typed.md#integer-constant-folding) first.
Loads and calls do not produce known values.
The pass rewrites only exits and waits for all reachable paths to agree.
Storage scales with the number of blocks and reachable parameters. Use
the local pass to skip the worklist when compile time matters most.

### Bypassing empty jumps

Use `transform_graph(g, bypass_jumps)?` from `armature::jumps` to skip
blocks containing just a jump. This works even when multiple branches
enter the same block. For example, an incoming edge carrying `[5, 6, 7]`
followed by a jump carrying `[2, 0, 0]` becomes one edge carrying
`[7, 5, 5]`. If both sides of a branch then have the same destination
and identical arguments, the branch becomes a jump.

The pass keeps the entry signature, all instructions and one block per
cycle of eligible jumps. It skips jumps that send more arguments than
the block received, bounding the cost of rewriting shared paths. It walks
chains iteratively and caches each resolved path. Surviving blocks retain
their order and local value IDs. Block numbers can change.

Run it after branch propagation and before merging as in the example
above. Use `merge_blocks` afterward to remove unreachable blocks and
combine instructions along the newly exposed straight-line paths.

### Merging blocks and removing dead values

Use `transform_graph(g, merge_blocks)?` to remove unreachable blocks and
combine straight-line paths. If A jumps directly to B and that jump is the
only way to enter B, the pass appends B's operations to A. For example,
a jump with arguments `[1, 0]` turns a subtraction of B's first two
parameters into a subtraction of A's value 0 from its value 1. No edge copies are needed.
Branches, joins and the entry point remain block boundaries. The pass
preserves operation order, including calls and stores, and keeps the
relative order of surviving block heads. Block and value IDs can change,
so run it before building analyses or indexing metadata by ID.

Use `transform_graph(g, remove_dead_values)?` from the [example](#example)
to prune unused internal parameters and their incoming arguments. For
example, a loop that carries a counter and an accumulator can drop the
accumulator and its updates if nothing ever reads it outside those updates.
The pass traces uses back from returns, branch conditions, trap metadata,
calls, stores and vector writes. A pure `Node::Map` can disappear when
its result is unused. The pass keeps the entry signature, including
arguments on jumps back to entry. Ordinary loads with unused results can
disappear. Represent observable reads with calls.

Run this optional pass after inlining or removing unreachable blocks and
before target lowering. Block indices stay stable, but local value IDs can
change. Recompute liveness after the rewrite. On small graphs, a
[bounded check](design.md#compilation-cost-per-function) can return
the original graph without allocating a worklist when every value is
live. Otherwise the worklist visits each live value once, including
values in loops. Skip this pass to avoid the extra graph traversal
and storage when compilation latency matters most.

`generate_graph(backend, g)` returns raw code. Use `new SystemV()` from
`armature::x64` or `new Aapcs()` from `armature::a64` or
[`new Lp64d()`](riscv64.md) from `armature::rv64`. All three targets accept up to
256 parameters per block. At function entry the first six (x86-64) or
eight (AArch64 and RV64) integer arguments arrive in registers. The rest
come from the caller's stack. For mixed signatures, see the
[register and stack conventions](floating.md#register-and-stack-conventions),
including RV64 overflow into spare integer registers. Internal edges copy directly to the live
registers and spill slots selected for their destination. You can pass
the same argument several times or permute arguments in a cycle.
For single-word arguments, edges with at most two actual copies
[skip the temporary source list](design.md#sparse-block-transfers).
The number of unchanged parameters does not affect this shortcut.
Pass loop-invariant values directly as edge arguments.
The allocator [keeps them in one register across blocks](design.md#register-assignments-across-blocks)
where it can, even when their parameter positions differ. If the values spill, the
allocator also tries to [match integer spill slots across forward edges](design.md#matching-spill-slots-across-blocks).
Pass values in the order your destination block needs them. Both
optimizations run during allocation, including without graph passes.

One [spill frame](typed.md#stack-use) covers the largest block spill requirement
plus [local objects](memory.md#local-stack-storage) from all blocks.
It stays in place across jumps. Back edges to block zero skip the prologue,
so they cannot overwrite or reload the caller's arguments. Calls can still
use temporary space. Returns restore the entry stack pointer. See
[wide_graph](../examples/pressure.coil) for a 19-word rotation.
Use `armature::elf::graph_for(format, name, g)` with a descriptor from
`armature::builtins::linux_elf` for an ELF64 object.

For another target, implement `GraphBackend` with
`emit_graph(T backend, Graph g, Vec<Vec<Width>> types) -> Result<Artifact, Error>`.
Use `generate_graph_artifact` to keep [relocations](modules.md#code-and-relocation-records).
The hook receives verified widths indexed by block and local ID. Read
all edge sources before overwriting registers, including cycles such
as the swap in the example.

## Inlining direct calls

Use `armature::inlining::inline_calls(caller, name, body)?` when you control
the definition of `name` and it cannot be replaced at link or load time.
This optional pass returns a verified graph. It expands all matching
`Node::Direct` calls in the original caller once. Calls inside the supplied
body keep their symbols, including recursive calls. Run this pass before
loop layout and register allocation.

For example, the following caller returns the byte count after performing
an [overlap-safe move](memory.md#overlap-safe-copies). Inlining removes
the need to link a definition of `move`.

```coil
use armature::copy::{Access, move_bytes};
use armature::graph::{Block, Exit, Graph, generate_graph};
use armature::inlining::inline_calls;
use armature::ir::{Node, Width};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let block = Block::new([w, w, w]);
    let _ = block.push(Node::Direct("move", [0, 1, 2], w));
    block.exit = Exit::Return(2);
    let caller = new Graph([block], w);
    let body = move_bytes(Access::AlignedWords);
    let expanded = inline_calls(caller, "move", body)?;
    let bytes = generate_graph(new SystemV(), expanded)?;
}
```

The pass checks the argument and result widths at each matching call.
A mismatch returns `Error::SignatureMismatch(name)`. The callee can have
loops, multiple returns and traps. It needs a reachable return, a scalar
or [void result](calls.md#calling-and-defining-void-functions) and no local
stack slots. Inlining a void call preserves the effects and replaces its
ID with an I64 zero. Inlining a local slot would change its
lifetime. Values live across the call become extra block parameters where
needed. Values that nothing uses are removed first, so the expanded blocks
do not pass them on. Use `inline_recorded(caller, name, body, None)?`
instead if you attach uses to existing values after the expansion. The
usual target limits on block parameters still apply.

Each site duplicates the body. Prefer a shared definition for large or
frequently repeated routines when code size matters. Keep the original
caller available if you want to fall back to a normal call.

### Choose small callees by size

`armature::inline_small::inline_small(functions, size)?` takes the named
graphs of a module and expands every call to a function of at most `size`
operations. Callees come before their callers, so a chain of small
functions ends up in one. A function that calls itself takes one level of
those calls. Literals don't count as operations, and each block counts as
one. Start with a size of 16.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::inline_small::inline_small;
use armature::ir::{Binary, Node, Width};

fn main() {
    let w = Width::I64;
    let square = Block::new([w]);
    square.exit = Exit::Return(square.push(Node::Apply(Binary::Mul, 0, 0)));
    let sum = Block::new([w, w]);
    let x = sum.push(Node::Direct("square", [0], w));
    let y = sum.push(Node::Direct("square", [1], w));
    sum.exit = Exit::Return(sum.push(Node::Apply(Binary::Add, x, y)));
    let module = match inline_small(
        [("square", new Graph([square], w)), ("sum", new Graph([sum], w))],
        16,
    ) {
        Ok(functions) => functions,
        Err(_) => { raise "cannot inline"; },
    };
    let (_, g) = module[1];
    for b in g.blocks {
        for node in b.nodes {
            if let Node::Direct(_, _, _) = node {
                raise "expected no call";
            }
        }
    }
}
```

Only pass functions whose definition cannot be replaced at link or load
time. All of them stay in the result, as other modules may call them.
Calls to names outside the list don't change, and neither do calls to
functions that `inline_calls` cannot expand. A caller grows by at most 256
operations. Run an [optimization level](pipeline.md) afterwards, which
merges the blocks.

`plan_inlining(functions, size)` only returns the choices, as pairs of
caller and callee in the order to expand them. Use it to expand with
[source positions](#preserve-source-locations-through-inlining).

Measured on three [cost workloads](costs.md) with `Level::Full` and a size
of 16:

| Workload | Executed, x86-64 | Executed, AArch64 | Executed, RV64 | Code bytes, x86-64 | Compile work |
| --- | ---: | ---: | ---: | ---: | ---: |
| `tiny`, 64 functions called once each | −76% | −69% | −67% | −20% | +9% |
| `calls`, one function called in a loop | −58% | −60% | −68% | −20% | +18% |
| `recursion`, two calls to itself | −33% | −34% | −34% | +81% | +134% |

### Preserve source locations through inlining

For graphs on Linux, macOS and Windows x64, use `armature::inline_debug`.
The [worked example](../examples/inline_graph.coil) expands two calls,
including a callee with two returns. You can stop in either branch and
see all three logical functions in GDB.

1. Call `mapped(graph, positions)?` for each input. Visit blocks in graph
   order. Supply one `new Source(path, line, column)` for every node,
   followed by one for the block exit. Skip parameters. Include unreachable
   blocks in this input. The mapper removes them together with their source
   positions. Use a nonempty path, one-based lines and column zero when
   the column is unknown. Optionally [optimize each mapped graph](pipeline.md#preserve-source-positions-through-optimization)
   before attaching watches or expanding calls.
2. Call `expand(caller, "scaled_score", callee)?` for each fixed definition.
   The same [inlining rules](#inlining-direct-calls) apply. You can expand
   calls in the callee first or expand them in the combined graph later.
   Each occurrence gets a separate range. The source of the original
   direct call supplies the caller location for its inline frame.
   Unused values keep their positions here. Optimize the mapped graphs in
   the first step to drop them.
3. Pass the resulting map to `compile(spec, input)?`. Keep the map and
   graph together. Independent edits or passes that reorder nodes require
   rebuilding the map. The compiler resolves addresses after branch layout.
   Folded nodes and empty inline bodies have no separate instruction to
   break on. A fused branch uses the exit position.
4. Define `output.artifact` in your object module. Use the returned
   function ID for `output.rows(id)`, `output.scopes(id)` and
   `output.sites(id)`. On ELF and Mach-O, pass those vectors in that order to
   [`finish_debug_inline`](modules.md#inspect-inline-calls). For a Linux
   JIT image, pass the same tables to
   [`load_debug_inline`](jit.md#inspect-suspended-jit-callers).
   On Windows x64, use the [COFF inline frame API](modules.md#windows-x64-inline-frames)
   with the same rows, scopes and sites.

For a custom target, use `compile_with(profile, input)?` with
an `armature::inspect_target::Profile` whose machine and scalar calling
convention cover any remaining calls. This entry point lowers vector
kernels to scalar operations. For a target with a packed emitter, use
`compile_with_kernels(profile, input, policy)?`. The
`armature::inspect_target::kernels(spec)` helper returns the built-in
policy. For a custom policy, construct `new Kernels(packing, unshared)`
from the same module. Set `packing` to the target's
`armature::vector_packed::Packing`. Supply an optional integer range
emitter for blocks where vector operations can borrow the whole register
bank. With `None`, the ordinary emitter must support every kernel
accepted by the policy.

Consecutive nodes with identical
coordinates in one block share a single line entry unless a requested stop
needs a distinct address. With `mapped`, source positions add no marker
instructions and `output.scopes(id)` is empty.
For custom passes that already know their final byte ranges, supply
[`InlineSite` records directly](modules.md#inspect-inline-calls).
Run `scripts/check-inline-graph.sh --cross` to check both paths through
the example, including the source lines after each return.

### Map pair results and vector kernels

Both `compile` and `compile_unwind` accept physical functions and
retained calls that return register pairs or use a result buffer.
For example, give `Node::Direct("receive", [0], Width::I64Pair)` one
source position and each subsequent `Node::Word` projection its own.
Watch a scalar projection once it is live. The debugger's scalar
watch types do not describe the pair itself. Keep calls returning
records or buffers as calls when using `expand`, which still requires
a scalar or void callee result.

Supply one source position per `Node::Vector`, regardless of lane
count. When the target expands the kernel, its lane operations inherit
that position. Continue to use the original graph IDs for stops and
watches. A watch on the kernel result follows the destination pointer.
The [watch example](../tests/inline_kernel_watches.coil) covers stops
on both sides of a kernel. You can reuse the input map across targets.

On x86-64 and AArch64 the compiler selects SSE2 or NEON when the kernel
and available registers allow it. For plain compilation, use
`TargetSpec::parse("riscv64+v")?` to enable RVV. Baseline RV64 and
`compile_unwind(Native::Lp64d, input)` use scalar fallback.

### Debug wide integers and first-class vectors

Supply positions on the original graph, including one for each I128
or vector operation and one for each block exit. Use `mapped`, then
`compile` or `compile_unwind` as above. Armature splits values into
words for the selected ABI and tracks the source through those rewrites.
The same map can be compiled for several targets. The target must
support the requested [I128 calling convention](calls.md#128-bit-integer-arguments).
Windows x64 requires explicit ABI adaptation for wide arguments.

The [division example](../examples/debug_wide.coil) uses three source
lines for a division, a call and the return expression. Instructions in the
generated division loop point to the division. The continuation resumes
at the call's position. If the division was inlined, its new blocks
remain inside that inline frame. Instructions that assemble a return
value or pad an outgoing edge use the exit position. A fused vector
load, map and store take the first load's position.

Use `output.slot(block, id)` with IDs from the mapped graph, even when
division splits that block. Compiler scratch slots are omitted.

Use `watched`, `statements` or `call_statements` with the original
block and value IDs to inspect live values alongside wide operations.
The division example watches the parameter and the unsigned quotient
while the caller is suspended.

```coil excerpt
let bias = new Watch(0, "bias", Scalar::U64);
let quotient = new Watch(q, "quotient", Scalar::U128);
let call = new Statement(0, result, result + 1, [bias, quotient]);
```

Here `q` is the division's result ID and `result` is the call ID.
Armature follows both values into the continuation block and tracks
each word as the caller saves registers. Argument padding and unpacking
the returned pair fall outside the call's scope.

Use `Scalar::I128` for signed display and `Scalar::U128` for unsigned
display. Both require an I128 value. DWARF accepts constant pieces.
[Windows CodeView](modules.md#windows-x64-wide-integer-locations)
requires both words in registers or memory. A watch doesn't
keep a value alive. If only the high word survives, watch the ID returned
by `block.push(Node::Word(pair, 1))` at a later use.

For a first-class vector, import `Lane` from `armature::dwarf`. Pass
the ID of the vector itself, such as a load or a materialized map result.
The second function in the example saves four signed 32-bit lanes across
a callback that overwrites the input buffer.

```coil excerpt
let lanes = new Watch(loaded, "lanes", Scalar::Vector(Lane::I32));
let callback = new Statement(0, status, status + 1, [lanes]);
```

Use the lane type matching the graph value. Integer signedness affects
only debugger display. For example, `Lane::U32` also matches an
`I32x4`, while `Lane::F32` requires an `F32x4`. The other choices are
`I8`, `U8`, `I16`, `U16`, `I64`, `U64` and `F64`. Each vector occupies
16 bytes. In GDB, `print lanes[0]` reads the first element in memory
order. Both words must still be live. A fused kernel's intermediate steps
have no independent locations. [Windows CodeView](modules.md#windows-x64-vector-locations)
shows vectors as typed arrays. As with I128, CodeView requires each word
in a register or memory.

Choose a point with a surviving instruction or a block exit. An alias
that emits no code and the interior of a fused operation have no separate
breakpoint. Split statement ranges around division and calls. Remove
unreachable blocks before mapping watches on graphs with division loops.

Run `scripts/check-debug-wide.sh --cross` to link the example with its
[C callbacks](../tests/debug_wide.c) on Linux x86-64, AArch64 and RV64.
Set `CHECK_GDB=1` to verify the x86-64 backtrace and inspect the saved
`bias` and full `quotient` on two successive callbacks. This also checks
each lane of the saved vector in the `preserve` frame.

### Watch variables through inlining

Use `armature::inline_debug::watched(graph, positions, stops)?` in place
of `mapped` on any caller or callee that needs locals. The other steps
stay the same. In the [example](../examples/inline_graph.coil) the caller
adds its original input to the result of an inlined call. At the addition,
GDB can show both values even though the inliner moved them into a new
block and changed their IDs.

1. Before expansion, collect one `new Stop(block, before, values)` for
   each breakpoint. Import `Stop` from `armature::inline_debug`. Use the
   original block index and the value ID returned by `block.push` for
   the operation about to execute. For the terminator use
   `block.params.len() + block.nodes.len()`. Order stops by block and
   then strictly increasing ID. Combine all watches at one stop.
2. Each stop takes one or more
   [`armature::inspect::Watch`](modules.md#inspect-allocated-values) values.
   For example, `new Watch(0, "original", Scalar::I64)` describes the
   first I64 block parameter. Names must be unique within a stop. Each
   value must already be defined, have the specified type and remain live
   at the stop. Watches do not extend lifetimes. Invalid stops are checked
   even in unreachable blocks, then discarded with those blocks.
3. Expand and compile. A stop before an expanded call belongs to the caller,
   just before control enters the callee. Each copy of the callee gets
   its own stops. To inspect a result, request it at the next operation
   or the caller's exit. Armature follows live values into the continuation
   and reports an error if it cannot recover a requested location.
4. Use `output.scopes(id)` to find the marker's function-relative byte
   offset. Each stop emits one target NOP and locations cover only that
   instruction. A source line can also include other instructions. In GDB,
   use `break *observed_score+OFFSET` with the actual offset, then
   `info locals`. To inspect another inline frame's locals, stop in that
   frame. The [integration script](../scripts/check-inline-graph.sh)
   illustrates how to find the same offsets in a DWARF dump.

### Step through an inlined statement

For a local that should stay visible through several instructions, use
`armature::inline_debug::statements(graph, positions, ranges)?`. Import
`Statement` from `armature::inline_debug`. Each
`new Statement(block, before, until, values)` uses the same block,
start and watches as a `Stop`. The last position is **exclusive**.
For example, the [nested graph](../examples/inline_graph.coil) watches
the first block argument with
`new Statement(0, zero, negative + 1, [local(0, "scaled")])`.
The value remains visible through the comparison and disappears before
the branch. Run this example from the repository root.

```sh
mkdir -p target
coil package --fold-calls off --root src --root ../coil-stdlib/src \
  examples/inline_graph.coil -o target/inline-graph
target/inline-graph x86_64 --statements > target/inline-statements.o
llvm-dwarfdump --debug-info --debug-line target/inline-statements.o
```

- Use the original graph's local IDs. For the end of a block use
  `block.params.len() + block.nodes.len()`. To mix point watches and
  ranges, set `until` equal to `before` for a point.
- Keep ranges ordered and disjoint within a block. Adjacent ranges can
  share an endpoint. A value must already exist at the start and stay
  live at the end. Stop before the last use. Follow the
  [stable operation rules](modules.md#step-through-a-statement) and
  split at calls, even calls you intend to inline.
- Call `expand` and `compile` as for point watches. Each copy receives
  its own ranges. Changes of source line or column inside a range are
  preserved. The start emits a marker and the end adds no instruction.
  When an immediate folds into the next operation, a range may cover
  only its marker.
- `watched` still accepts `Vec<Stop>`. The resulting `Mapped.stops`
  now holds `Statement` records, including point watches. Code that
  constructs `Mapped` directly or annotates the vector type must use
  `Vec<Statement>`. Prefer the factories so the graph and positions
  are validated together.

Run `scripts/check-inline-graph.sh --cross` to check the DWARF scopes
on Linux and macOS targets and step through the Linux x86-64 example
in GDB. At the exclusive endpoint GDB should no longer list the local.

### Unwind an expanded graph

Use `armature::inline_debug::compile_unwind(cpu, expanded)?` to compile
a mapped graph with Linux unwind information. The physical frame and the
inline source ranges come from the same final machine layout, including
any retries for long branches. The returned `FramedOutput` works with
both ELF objects and JIT images on x86-64, AArch64 and RV64.

1. To inspect a caller inside a callee, use
   `armature::inline_debug::call_statements(graph, positions, ranges)?`.
   It accepts the same stable ranges as `statements` plus ranges covering
   exactly one retained call. If `call` is the call node's local
   ID, use `new Statement(block, call, call + 1, watches)`. Each value
   must be live after the call. To inspect a value only before the call,
   use a point ending at `call`.
2. Expand other functions as usual. The inliner rejects expansion of
   a call covered by a call range. For a call you plan to expand, put
   the range on a retained call inside the callee instead. The
   [JIT example](../examples/jit_inspect.coil) expands `forward_probe`
   while keeping its call to the native `probe`. The watch on
   `input_value` belongs to `forward_probe`.
3. Compile the expanded graph and pass `result.body` to
   `define_framed` on a matching `Module::unwind(cpu)`. Use the returned
   definition ID for `result.rows(id)`, `result.scopes(id)` and
   `result.sites(id)`. A single call can produce several scopes as
   registers are saved and the stack pointer changes. Keep all three
   lists independent.
   To describe an initialized local, look up its
   [stack slot](modules.md#locate-a-stack-variable) with
   `result.slot(block, id)` and include the variable in the appropriate
   scope. The framed location remains valid across outgoing stack changes.
4. For [ELF](modules.md#inspect-a-suspended-caller), pass the three
   lists to `finish_debug_inline`. For a [JIT image](jit.md#inspect-suspended-jit-callers),
   use `load_debug_inline` with the module's debug plan. Only physical
   frames are registered with the system unwinder. The debugger uses
   the inline sites to reconstruct the logical call chain.

## Passing private fields to a fixed callee

Use `armature::field_calls::FieldCall` when you control both ends of a
direct call and the definition cannot be interposed. This optional
transformation keeps a shared callee body for specialized calls. It can
remove the need to build a temporary record even if you choose to keep
the call. The original definition remains available for C, indirect
calls, recursion and callers that still pass an address.

```coil
use armature::field_calls::FieldCall;
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Error, Node, Width, FloatOp};
use armature::targets::open_target;

fn main() {
    let s = Width::F32;
    let read = Block::new([Width::I64]);
    let x = read.push(Node::Load(s, 0));
    let y = read.push(Node::LoadAt(s, 0, 4));
    read.exit = Exit::Return(read.push(Node::Float(FloatOp::Sub, x, y)));
    let body = new Graph([read], s);
    let plan = FieldCall::new("difference", body, 0, "difference_fields")?;

    let b = Block::new([s, s]);
    let pair = b.push(Node::StackSlot(8));
    let _ = b.push(Node::Store(pair, 0));
    let _ = b.push(Node::StoreAt(pair, 4, 1));
    b.exit = Exit::Return(b.push(Node::Direct("difference", [pair], s)));
    let (compact, changed) = plan.rewrite_and_promote(new Graph([b], s))?;
    let module = match open_target("x86_64", false) {
        Ok(writer) => writer,
        Err(message) => { raise Error::Unsupported(message); },
    };
    let _ = module.graph("difference", body)?;
    if changed > 0 {
        let _ = module.graph("difference_fields", plan.body())?;
    }
    let _ = module.graph("run", compact)?;
    let bytes = module.finish()?;
}
```

Pass the original name and graph, the zero-based pointer parameter and
a fresh symbol reserved by the driver. The writer emits ordinary symbols,
so use your project's naming and link visibility rules. The variant drops
that I64 parameter and appends the loaded fields in instruction order
after the remaining parameters. The target classifies both signatures
using its normal ABI. Keep the same plan for all callers and emit the
variant once if any calls changed.

The callee must begin with one to sixteen unconditional reads through
the selected parameter at nonnegative offsets. `Load` and `LoadAt` support
Bool, I32, I64, F32 and F64. `LoadNarrow` and `LoadNarrowAt` read a byte
or halfword. The caller sign-extends or zero-extends each narrow read to
the requested I32 or I64 argument width. Repeated reads of the same byte
with different extensions produce separate arguments in the original order.
For example, an unsigned halfword at offset 4 passed as I64 requires six
bytes of storage. A five-byte slot keeps the original call.

The pointer cannot be the hidden result buffer, have later uses or reach
a terminator. No edge may branch back to the callee entry. Unsupported
bodies return an error so a driver can keep the original calls.

`rewrite` checks matching signatures and rewrites direct calls only when
the argument is a sufficiently large stack slot defined in the same
block. The driver must provide initialized, correctly aligned storage
as for the original call. Each rewritten call reads the fields immediately
before the call.

Use `rewrite_and_promote` to follow a successful rewrite with
[slot promotion](typed.md#promoting-stack-fields-to-ssa) throughout the
caller. This checks the intermediate graph once. Both methods return
the number of rewritten calls, including calls whose storage must stay
in memory. If no calls change, both return the original caller and zero.
Use `rewrite` alone to apply several plans before one promotion pass.

Measure both code size and argument traffic before applying this to large
records. Keeping both definitions can increase total object size.

## Comparison branches

Use any [integer comparison](typed.md#integer-comparisons) and pass its result to
`Exit::Branch`. When the branch is the comparison's only consumer, native
lowering keeps its operands live until the exit and tests them there.
This also works in graphs with floating-point values, calls and local
stack storage. Floating-point comparisons still produce a Boolean first.
A comparison passed as a call argument, consumed by another instruction
or forwarded on either edge still produces an I32 value. If extending
the operand lifetimes exceeds the spill limit, allocation retries with
the Boolean result.

When an edge needs no copies, the branch can jump
directly to the destination. Lowering can invert the condition so the
next block is reached by fallthrough. It preserves the meaning of the
true and false argument lists. AArch64 and RV64 retry with longer
branches when a short displacement cannot reach its destination.
For a short conditional branch on either target, `Machine.resolve`
can retarget the same site after layout changes. It replaces the
displacement while preserving the condition and registers. A misaligned
or out-of-range destination returns `false` and leaves the instruction
unchanged.
