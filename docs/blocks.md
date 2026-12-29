# Typed branches and loops

Use `armature::graph` when a function has several possible paths or a loop.
Each block contains [typed nodes](typed.md), then one exit. The first
block receives the C arguments. Other blocks receive values from jumps.
There is no implicit fallthrough.

## Example

This complete program builds `uint64_t distance(uint64_t a, uint64_t b)`.
The entry block sends the larger value first. Both paths share the same
subtraction. The result is a linkable AArch64 object in memory.

```coil
use armature::Target;
use armature::ir::{Width, Node, Binary};
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::reachability::remove_unreachable;
use armature::elf::graph_object;

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let smaller = entry.push(Node::Apply(Binary::LtU, 0, 1));
    entry.exit = Exit::Branch(smaller, new Edge(1, [1, 0]), new Edge(1, [0, 1]));

    let diff = Block::new([w, w]);
    let value = diff.push(Node::Apply(Binary::Sub, 0, 1));
    diff.exit = Exit::Return(value);

    let graph = new Graph([entry, diff], w);
    let compact = transform_graph(graph, remove_unreachable)?;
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
   transfer or `Exit::Branch(condition, yes, no)` for a choice. The
   condition must be I32. Zero selects `no`, any other I32 selects `yes`.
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

## Validation, passes and emission

`verify_graph(g)` returns a width vector for each block. It checks every
block, even when the entry cannot reach it. In addition to [node errors](typed.md),
it reports the following errors from `armature::ir::Error`.

| Error | Meaning |
| --- | --- |
| `EmptyGraph`, `MissingExit(block)` | Entry or terminator is missing |
| `InvalidLocal(block, id)` | An exit reads an unknown value |
| `InvalidCondition(block)` | The condition has the wrong width |
| `InvalidTarget(source, destination)` | A destination block is missing |
| `EdgeArity(source, destination)` | The argument count differs |
| `EdgeWidth(source, destination, index)` | Argument at this position has the wrong width |
| `JumpRange(block)` | Encoded displacement is out of range |

`transform_graph(g, pass)` runs a `Graph -> Graph` pass and verifies both
sides, including signature preservation. The optional
`armature::reachability::remove_unreachable` pass walks from block zero,
removes disconnected blocks and updates edge destinations.

`generate_graph(backend, g)` returns raw code. Use `new SystemV()` from
`armature::x64` or `new Aapcs()` from `armature::a64` or
[`new Lp64d()`](riscv64.md) from `armature::rv64`. All three targets accept up to
256 parameters per block. The first six (x86-64) or eight (AArch64 and RV64) travel
in registers. Wider edges share one stack area sized for the widest edge,
rounded up to 16 bytes. Each block can [spill values](typed.md#stack-use)
in its own frame. Transfers read the old values before overwriting their
destinations, so swaps and repeated IDs work across the register boundary.
Loops reuse the same space, including jumps back to block zero. See
[wide_graph](../examples/pressure.coil) for a 19-word rotation.
Use `armature::elf::graph_for(format, name, g)` with a descriptor from
`armature::builtins::linux_elf` for an ELF64 object.

For another target, implement `GraphBackend` with
`emit_graph(T backend, Graph g, Vec<Vec<Width>> types) -> Result<Artifact, Error>`.
Use `generate_graph_artifact` to keep [relocations](modules.md#code-and-relocation-records).
The hook receives verified widths indexed by block and local ID. Read
all edge sources before overwriting registers, including cycles such
as the swap in the example.

## Comparison branches

Use any [integer comparison](typed.md#integer-comparisons) and pass its result to
`Exit::Branch`. When the branch is the comparison's only consumer, native
lowering keeps its operands live until the exit and tests them there.
A comparison passed as a call argument, consumed by another instruction
or forwarded on either edge still produces an I32 value. If extending
the operand lifetimes exceeds the spill limit, allocation retries with
the Boolean result.

When an edge needs no copies or frame adjustment, the branch can jump
directly to the destination. Lowering can invert the condition so the
next block is reached by fallthrough. It preserves the meaning of the
true and false argument lists. AArch64 and RV64 retry with longer
branches when a short displacement cannot reach its destination.
