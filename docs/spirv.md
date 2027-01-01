# Compute shaders

`armature::spirv` is an experiment. It compiles an integer
[graph](blocks.md) to a SPIR-V compute shader for Vulkan 1.2. It is a
separate backend and does not affect native code. It has run on Mesa's CPU
driver (lavapipe) only, not on a GPU.

## Example

This program builds a shader that stores `id * 3 + base` in element `id` of
a `uint32_t` array. Each invocation handles one element, and invocations
past `count` do nothing.

```coil
use armature::graph::{Block, Edge, Exit, Graph, generate_graph};
use armature::ir::{Binary, Conversion, Node, Width};
use armature::spirv::{ComputeShader, Input};

fn fill() -> Graph {
    let entry = Block::new([Width::I32, Width::I64, Width::I32, Width::I32]);
    let inside = entry.push(Node::Apply(Binary::LtU, 0, 2));
    entry.exit = Exit::Branch(inside, new Edge(1, [0, 1, 3]), new Edge(2, Vec::new()));

    let body = Block::new([Width::I32, Width::I64, Width::I32]);
    let wide = body.push(Node::Convert(Conversion::ZeroExtend, 0));
    let four = body.push(Node::Const(Width::I64, 4));
    let offset = body.push(Node::Apply(Binary::Mul, wide, four));
    let address = body.push(Node::Apply(Binary::Add, 1, offset));
    let three = body.push(Node::Const(Width::I32, 3));
    let scaled = body.push(Node::Apply(Binary::Mul, 0, three));
    let value = body.push(Node::Apply(Binary::Add, scaled, 2));
    let _ = body.push(Node::Store(address, value));
    body.exit = Exit::Jump(new Edge(2, Vec::new()));

    let end = Block::new(Vec::new());
    end.exit = Exit::Return(end.push(Node::Const(Width::I64, 0)));
    return new Graph([entry, body, end], Width::Void);
}

fn main() {
    let inputs: Vec<Input> = [Input::GlobalId(0), Input::Push, Input::Push, Input::Push];
    let shader = new ComputeShader((64, 1, 1), inputs);
    let module = generate_graph(shader, fill())?;
}
```

`module` holds little-endian SPIR-V 1.5 words. Write it to a file for
`spirv-val --target-env vulkan1.2` or `spirv-dis`, or pass it to
`vkCreateShaderModule`. The entry point is named `main`.

## Inputs

The first field of `ComputeShader` is the workgroup size along x, y and z.
The second names the source of each graph parameter, in order.

| Input | Width | Value |
| --- | --- | --- |
| `Input::GlobalId(axis)` | I32 | `gl_GlobalInvocationID` along axis 0, 1 or 2 |
| `Input::Push` | I32 or I64 | The next field of the push constants |

Push constants have the layout of a C struct with the same fields. For the
example this is

```c
struct Push { uint64_t data; uint32_t count; uint32_t base; };
```

`data` is an address from `vkGetBufferDeviceAddress`. Enable the device
features `shaderInt64` and `bufferDeviceAddress`. Vulkan guarantees only
128 bytes of push constants, and devices limit the workgroup size. Check
both against the device, because the compiler does not. It rejects only
more than 16383 push constants, the limit of SPIR-V itself.

## What a shader can contain

- I32, I64 and Bool values, block parameters and constants.
- Integer arithmetic, comparisons, shifts, rotations, division, `Select`
  and integer conversions. Results match the native targets, including
  division by zero and shift counts beyond the width.
- Loads and stores of I32 and I64 at naturally aligned addresses.
- A `Void` result.

Everything else returns `Error::Unsupported`. This includes calls, traps,
symbols, stack slots, floats, vectors, I128, 8- and 16-bit memory, high
products and bit counts.

Accesses are neither atomic nor ordered between invocations. Let each
invocation write its own elements.

## Control flow

SPIR-V requires each branch and loop to declare where its paths meet.
Armature finds that block and does not restructure the graph. A graph is
accepted when

- each loop has one entry and leaves to one block, from any number of places
- the arms of a branch meet in one block, return, or go to the next
  iteration or the exit of the innermost loop
- no path leaves two nested branches at once, or two nested loops
- at most 1023 constructs are nested.

An early return inside a loop is a second way out, so it is rejected. Carry
a flag to the loop's exit and branch on it there.

## Checks

```sh
scripts/check-spirv.sh
```

This needs the packages `spirv-tools`, `libvulkan-dev` and
`mesa-vulkan-drivers`, but no GPU. It validates each module, runs it from
the [C host](../tests/spirv_run.c) and compares the whole buffer with a
native x86-64 function compiled from the same graph. The fill kernel is also
compared with plain C. The cases are every integer operation on boundary
values, 150 nested programs and several hundred random graphs.
