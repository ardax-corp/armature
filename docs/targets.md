# Adding a native target

A frontend can keep using [functions](typed.md) and [graphs](blocks.md)
with its own implementations of `Backend` and `GraphBackend`. The two
traits accept verified IR, including widths for every value. Apply optional
passes with `transform` or `transform_graph` before generating code.

For register-based integer targets, reuse Armature's allocator, parallel
copies, stack frames and graph traversal. This lower-level interface is
experimental. The following program uses the AArch64 instruction encoder
and calls the shared graph path directly. It runs on either host.

```coil
use armature::a64::{machine, emit_nodes};
use armature::branches::GraphCompiler;
use armature::graph::{Block, Exit, Graph, generate_graph};
use armature::ir::{Binary, Node, Width};

fn main() {
    let w = Width::I64;
    let entry = Block::new([w, w]);
    let sum = entry.push(Node::Apply(Binary::Add, 0, 1));
    entry.exit = Exit::Return(sum);
    let g = new Graph([entry], w);
    let compiler = GraphCompiler::new(machine(), emit_nodes);
    let bytes = generate_graph(compiler, g)?;
}
```

Keep the compiler across functions to amortize target setup. Each call to
`generate_graph` verifies its input and creates fresh per-function state.
Treat the descriptor as immutable while in use.

For a new encoder, replace the two imports from `a64` with your own.
The built-in `Target` enum is only needed by the convenience APIs and
the legacy postfix compiler. Custom targets can stay in a separate package.
See the [trace target test](../tests/machine.coil) for a custom convention
with a nonzero result register.

## Register convention

Construct `armature::machine::Abi` with the following fields in order.

| Field | Meaning |
| --- | --- |
| `args` | Distinct integer argument registers in order |
| `result` | Register holding the integer return value |
| `available` | Bit mask of allocatable caller-saved registers, including the argument registers |
| `pointer` | Indirect call destination and scratch for graph transfers |
| `temporary` | Second scratch for spills and call permutations |
| `alignment` | Stack alignment in bytes, a power of two of at least eight |
| `entry_bytes` | Bytes occupied by the stacked return address, zero for a link register |
| `link` | Link register saved across calls, or -1 for a stacked return address |

Use register numbers 0 through 31. Exclude fixed registers from the mask.
Scratch registers must be distinct and outside the argument list. They may
be allocatable in a register-only function. Graph allocation always reserves
`pointer`, and the spill retry reserves both. Reserve any additional
address scratch your stack encoder needs. The shared convention uses
eight-byte stack slots, with the first overflow argument at the caller's
stack pointer. ABIs requiring shadow space or aggregate classification
will need additional rules.

## Instruction callbacks

Pass the ABI followed by these callbacks to `new Machine(...)`. They write
to `armature::Code` using `emit` for one byte and `word` for four little-endian
bytes. Register and offset arguments are Coil integers.

| Callback | Contract |
| --- | --- |
| `copy(code, dst, src)` | Copy the whole register |
| `stack(code, reg, slot, store)` | Load or store a whole word at SP + 8 × slot |
| `frame(code, bytes, enter)` | Subtract bytes from SP on entry, add them on exit |
| `jump(code, condition)` | Emit an unconditional jump for -1, otherwise jump when the low 32 bits of the register are zero. Return the patch site |
| `patch(code, site, destination)` | Resolve byte offsets within the code buffer. Return false for an unreachable destination to report `JumpRange`. Keep instruction sizes fixed |
| `ret(code)` | Return to the caller |
| `call(code, reg)` | Call the address in the supplied register |
| `fits(op, n)` | Decide whether the signed literal can be folded into this binary operation |

The node emitter takes `(code, target, nodes, widths, regs, saved)`.
It emits one block without the exit. Use `immediates::select(target.fits,
nodes, parameter_count, op, a, b)` so physical uses agree with allocation.
A location of -1 has no code to emit. A location of -2 still requires
the effect. Locations 32 and above are stack slots starting at 32.
Use `stack::reload` and `stack::access` for those locations. Pass each
call's corresponding live mask from `saved` to `calls::indirect`.
The encoder owns width conversions and instruction-specific restrictions.
Reject unsupported operations before lowering, since these callbacks
assume the IR is supported.

For straight-line functions, `registers::layout_for(target, f)` returns
locations, frame size in bytes and live masks in call order. Verify the
function first. See [x64.coil](../src/armature/x64.coil) and
[a64.coil](../src/armature/a64.coil) for complete implementations.
Package the output with [custom ELF flags](typed.md#custom-elf-flags)
or [a custom module](modules.md#custom-targets).
