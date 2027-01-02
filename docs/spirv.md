# Compute shaders

`armature::spirv` is an experiment. It compiles a [graph](blocks.md) of
integers, floats and vectors to a SPIR-V compute shader for Vulkan 1.2. It is a
separate backend and does not affect native code. Its tests run on Mesa's CPU
driver (lavapipe). They have also run once on a GPU, a Radeon RX 7900 XT with
Mesa 26.3, where all but the inexact operations matched native code.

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
| `Input::LocalId(axis)` | I32 | `gl_LocalInvocationID`, the position in the workgroup |
| `Input::GroupId(axis)` | I32 | `gl_WorkGroupID` |
| `Input::Push` | I32, I64, F32 or F64 | The next field of the push constants |
| `Input::Buffer(set, binding)` | I64 | The start of a [storage buffer](#storage-buffers) |
| `Input::Workgroup(width, count)` | I64 | The start of memory that a [workgroup](#workgroups) shares |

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

- I32, I64, F32, F64 and Bool values, block parameters and constants.
- Every integer operation, including high products, bit counts, rotations
  and byte swaps, `Select` and integer conversions. Results match the native
  targets, including division by zero and shift counts beyond the width.
- F32 addition, subtraction, multiplication, comparisons, sign changes
  and conversions. Division, square roots and arithmetic on F64 need
  consent. See [floating point](#floating-point).
- Loads and stores of I32, I64, F32, F64, bytes and halves at naturally aligned
  addresses, which may lie in [storage buffers](#storage-buffers).
- [Vectors](#vectors) of integers and floats, and I128 values without
  arithmetic.
- [Calls](#calls) of other graphs.
- A `Void` result.

Everything else returns `Error::Unsupported`. This includes traps,
symbols, stack slots and I128 arithmetic.

Bytes need the device feature `storageBuffer8BitAccess`, and halves
`storageBuffer16BitAccess`. `compile` lists either in `features` only if the
shader uses it. Arithmetic on these values needs no further feature, because
it happens in I32 or I64.

Loads and stores are neither atomic nor ordered between invocations. Let each
invocation write its own elements, or see [workgroups](#workgroups).

## Storage buffers

A shader can reach memory through descriptors as well as through addresses.
`Input::Buffer(set, binding)` gives the graph the start of the buffer bound
there. Add offsets to it and load and store as usual.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Binary, Conversion, Node, Width};
use armature::spirv::{ComputeShader, Input, Options};

fn main() {
    let b = Block::new([Width::I32, Width::I64, Width::I64]);
    let wide = b.push(Node::Convert(Conversion::ZeroExtend, 0));
    let offset = b.push(Node::Apply(Binary::Mul, wide, b.push(Node::Const(Width::I64, 4))));
    let from = b.push(Node::Apply(Binary::Add, 1, offset));
    let to = b.push(Node::Apply(Binary::Add, 2, offset));
    let _ = b.push(Node::Store(to, b.push(Node::Load(Width::I32, from))));
    b.exit = Exit::Return(b.push(Node::Const(Width::I64, 0)));

    let inputs: Vec<Input> = [Input::GlobalId(0), Input::Buffer(0, 0), Input::Buffer(0, 1)];
    let shader = new ComputeShader((64, 1, 1), inputs);
    let module = shader.compile(new Graph([b], Width::Void), Options::new())?;
}
```

The graph still runs as native code, where both parameters are ordinary
addresses. In the shader they are offsets into different buffers, so the
compiler has to know which buffer each access reaches. It follows addresses
through additions, subtractions, `Select`, block parameters and calls, and
rejects a graph that

- combines two buffers in one address, or may choose between them
- stores, returns or converts the address of a buffer, or does other
  arithmetic with it.

Comparing two addresses, or taking their difference, works within one
buffer. A function that gets addresses into different buffers appears in the
module once for each of them. A shader that accesses memory only through
storage buffers does not need `bufferDeviceAddress`. Several inputs may name
the same buffer, and buffers may overlap.

## Workgroups

The invocations of a workgroup can share memory and wait for each other. In
this example each workgroup adds up 64 numbers. `Input::Workgroup` gives the
graph an array of its own, and `options.provide` names two functions that
only a shader has.

```coil
use armature::graph::{Block, Edge, Exit, Graph};
use armature::ir::{Binary, Conversion, Node, Width};
use armature::spirv::{ComputeShader, Input, Operation, Options};

fn element(Block b, int base, int index) -> int {
    let wide = b.push(Node::Convert(Conversion::ZeroExtend, index));
    let offset = b.push(Node::Apply(Binary::Mul, wide, b.push(Node::Const(Width::I64, 4))));
    return b.push(Node::Apply(Binary::Add, base, offset));
}

fn sums() -> Graph {
    // Global position, position in the group, group, numbers, sums, shared.
    let (i, p) = (Width::I32, Width::I64);
    let b = Block::new([i, i, i, p, p, p]);
    let wait = Node::Direct("barrier", Vec::new(), Width::Void);
    // Workgroup memory starts with any contents.
    let _ = b.push(Node::Direct("atomic_and", [5, b.push(Node::Const(i, 0))], i));
    let _ = b.push(wait);
    let n = b.push(Node::Load(i, element(b, 3, 0)));
    let _ = b.push(Node::Direct("atomic_add", [5, n], i));
    let _ = b.push(wait);
    b.exit = Exit::Branch(1, new Edge(2, Vec::new()), new Edge(1, [2, 4, 5]));

    let first = Block::new([i, p, p]);
    let _ = first.push(Node::Store(element(first, 1, 0), first.push(Node::Load(i, 2))));
    first.exit = Exit::Jump(new Edge(2, Vec::new()));

    let end = Block::new(Vec::new());
    end.exit = Exit::Return(end.push(Node::Const(Width::I64, 0)));
    return new Graph([b, first, end], Width::Void);
}

fn main() {
    let options = Options::new();
    options.provide("barrier", Operation::Barrier);
    options.provide("atomic_add", Operation::AtomicAdd);
    options.provide("atomic_and", Operation::AtomicAnd);
    let inputs: Vec<Input> = [
        Input::GlobalId(0),
        Input::LocalId(0),
        Input::GroupId(0),
        Input::Push,
        Input::Push,
        Input::Workgroup(Width::I32, 1),
    ];
    let module = new ComputeShader((64, 1, 1), inputs).compile(sums(), options)?;
}
```

| Operation | Arguments | Result | Effect |
| --- | --- | --- | --- |
| `Barrier` | none | `Void` | Wait for the whole workgroup, then see its writes to workgroup memory |
| `AtomicLoad` | address | the value | Read |
| `AtomicStore` | address, value | `Void` | Write |
| `AtomicExchange` | address, value | the old value | Write |
| `AtomicCompareExchange` | address, expected, value | the old value | Write if the old value is as expected |
| `AtomicAdd`, `AtomicAnd`, `AtomicOr`, `AtomicXor` | address, value | the old value | Combine |
| `AtomicMinS`, `AtomicMinU`, `AtomicMaxS`, `AtomicMaxU` | address, value | the old value | Keep the smaller or larger one, signed or unsigned |

These are not the [atomic helpers](memory.md#atomic-word-operations) of the
native targets, and their contract is weaker:

- An atomic operation orders no access to other memory. Use a barrier for
  that.
- A barrier orders workgroup memory only. Do not pass data between
  invocations through ordinary loads and stores of a buffer.
- Every invocation of the workgroup has to reach the same barrier, or none.
  The compiler does not check this.
- Atomic operations work on I32 and I64, in buffers and in workgroup memory.
  I64 needs the device feature `shaderBufferInt64Atomics` or
  `shaderSharedInt64Atomics`, which `features` lists.

Workgroup memory holds I32, I64, F32 or F64, and each access must have the size of
an element. Vectors may cover several elements. Each such input is memory of
its own. The rules for [addresses in storage buffers](#storage-buffers) apply
here too. Devices guarantee only 16 KiB in total, so check
`maxComputeSharedMemorySize`.

To run the same graph as native code, link functions with these names and
pass ordinary memory. [The tests](../tests/spirv_native.c) do this with one
coroutine per invocation.

## Vectors

[Vector kernels](vectors.md) work in shaders, both as `Node::Map` on values
and as `Node::Vector` on memory. This
shader doubles four words and replaces those above a limit by all ones.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Binary, Kernel, Node, Shape, Step, Width};
use armature::spirv::{ComputeShader, Input, Options};

fn main() {
    let k = Kernel::new(Shape::I32x4, 2);
    let doubled = k.push(Step::Apply(Binary::Add, 0, 0));
    let above = k.push(Step::Apply(Binary::GtU, doubled, 1));
    k.output = k.push(Step::Apply(Binary::Or, doubled, above));

    let b = Block::new([Width::I64, Width::I64]);
    let values = b.push(Node::Load(Width::I32x4, 0));
    let limits = b.push(Node::Load(Width::I32x4, 1));
    let _ = b.push(Node::Store(0, b.push(Node::Map(k, [values, limits]))));
    b.exit = Exit::Return(b.push(Node::Const(Width::I64, 0)));

    let shader = new ComputeShader((1, 1, 1), [Input::Push, Input::Push]);
    let module = shader.compile(new Graph([b], Width::Void), Options::new())?;
}
```

- Vector and I128 memory must be aligned to four bytes at least, also for
  lanes of one or two bytes.
- Lanes of one byte need the device feature `shaderInt8`, and lanes of two
  bytes `shaderInt16`. They become SPIR-V vectors of four components each.
- Float lanes follow the same [rules](#floating-point) as single values.
- I128 and pairs of I64 or F64 can be loaded, stored, selected, split and passed
  around. Arithmetic on I128 returns `Error::Unsupported`.

One invocation of a shader usually runs on one lane of the device. A vector
kernel therefore saves no time by itself. Use it to share a graph with native
code, and prefer one element per invocation in graphs written for a shader.

## Floating point

By default Vulkan lets a device round results to nearest or toward
zero, replace subnormal numbers by zero and ignore NaN, infinities and the
sign of zero. Armature asks for the results of the native targets instead.
A device that cannot guarantee them rejects the shader, so compile with
`compile` and turn off what yours does not support.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{FloatOp, Node, Width};
use armature::spirv::{ComputeShader, Input, Options};

fn main() {
    let b = Block::new([Width::I64, Width::F32]);
    let x = b.push(Node::Load(Width::F32, 0));
    let ratio = b.push(Node::Float(FloatOp::Div, x, 1));
    let _ = b.push(Node::Store(0, ratio));
    b.exit = Exit::Return(b.push(Node::Const(Width::I64, 0)));

    let options = Options::new();
    options.floats.subnormal = false;
    options.floats.approximate = true;
    let shader = new ComputeShader((1, 1, 1), [Input::Push, Input::Push]);
    let module = shader.compile(new Graph([b], Width::Void), options)?;
    for feature in module.features {
        let name = feature.vulkan();
    }
}
```

`module.bytes` is the SPIR-V module. `module.features` lists what the
device must support, here `shaderInt64`, `bufferDeviceAddress`,
`shaderRoundingModeRTEFloat32` and `shaderSignedZeroInfNanPreserveFloat32`.
The first two are features to enable. The others are members of
`VkPhysicalDeviceFloatControlsProperties` to check.

| Field of `options.floats` | Default | Without it |
| --- | --- | --- |
| `nearest` | on | The last bit may differ from native code, and between devices |
| `special` | on | A shader that meets NaN or infinity has undefined results, and zeros may change sign |
| `subnormal` | on | The device may treat F32 below 2⁻¹²⁶ and F64 below 2⁻¹⁰²² as zero |
| `approximate` | off | Division, square root and F64 arithmetic return `Error::Unsupported` |

Vulkan does not round division and square root correctly. A quotient may be
off by 2.5 units in the last place, and a square root by slightly more. Set
`approximate` if the client can live with that. Some devices need the same
controls for all float widths. Armature declares them only for the widths that
a shader uses, so check that `denormBehaviorIndependence` and `roundingModeIndependence` are
not `VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE`.

F64 needs the device feature `shaderFloat64` and has the same controls, with
names that end in `Float64`. Vulkan promises only the precision of F32 for
F64 arithmetic and conversions, although devices usually round F64 correctly.
These operations therefore need `approximate` too. Moves, comparisons, sign
changes and `Conversion::Promote` do not. Few consumer GPUs compute F64
quickly, and many phones lack it.

These hold with any of the options:

- No multiplication and addition are fused.
- Loads, stores, `FloatNeg` and `FloatAbs` work on the bits.
- `Ordered` and `Unordered` recognize every NaN.
- Conversions to I32 and I64 saturate, and NaN becomes zero.

A NaN produced by arithmetic may have any payload. An integer shader has no
float controls and needs only the first two features.

## Control flow

SPIR-V requires each branch to declare one block where its paths meet, and
each loop one block where it continues. Armature finds that block. Where a
graph has none, it adds one. The paths meet there with a number that says
where each of them goes next. This covers early returns inside loops,
`break` and `continue` across nested loops, and short-circuit conditions
with a shared `else`. Graphs that do not need it get no extra blocks.

A graph is rejected when

- a loop has several entries
- more than 1023 constructs are nested. Each of a long row of early returns
  nests the rest of the shader one level deeper.

## Calls

`Node::Direct` calls another graph. Give each one a name before compiling.

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Binary, Node, Width};
use armature::spirv::{ComputeShader, Input, Options};

fn square() -> Graph {
    let b = Block::new([Width::I32]);
    b.exit = Exit::Return(b.push(Node::Apply(Binary::Mul, 0, 0)));
    return new Graph([b], Width::I32);
}

fn main() {
    let b = Block::new([Width::I64]);
    let x = b.push(Node::Load(Width::I32, 0));
    let _ = b.push(Node::Store(0, b.push(Node::Direct("square", [x], Width::I32))));
    b.exit = Exit::Return(b.push(Node::Const(Width::I64, 0)));

    let options = Options::new();
    options.define("square", square());
    let shader = new ComputeShader((1, 1, 1), [Input::Push]);
    let module = shader.compile(new Graph([b], Width::Void), options)?;
}
```

The module contains each function that the shader reaches, usually once.
[Storage buffers](#storage-buffers) can need more copies. Functions
can call each other, but not themselves, because SPIR-V has no recursion.
Parameters and results are I32, I64, F32, F64, Bool, I128 or vectors, and a
result can be `Void`. Calls by address and calls of unknown names are rejected.

## Checks

```sh
scripts/check-spirv.sh
```

This needs the packages `spirv-tools`, `libvulkan-dev`,
`mesa-vulkan-drivers` and `vulkan-validationlayers`, but no GPU. It validates
each module, runs it from the [C host](../tests/spirv_run.c) and compares the
whole buffer with a native x86-64 function compiled from the same graph. The
validation layer checks that the host enables each feature a module needs.
A fill, a matrix product, a blur with early exits and a prefix sum over a
workgroup are also compared with plain C. The cases are every integer and float operation on
boundary values, the same for each vector shape, 500 nested programs, 90 with
calls, and several hundred random graphs with any control flow that has
single-entry loops. Part of them use bytes and halves, carry a float or
vector, or use storage buffers in place of addresses. Kernels with barriers and atomic
operations run natively as coroutines, in two orders. A workgroup has 32
invocations there, because the driver runs up to 16 in lockstep, which would
hide a missing barrier.
Arithmetic NaNs are replaced before the comparison. The driver does not
promise to keep subnormals, so modules that ask for it are only validated.
The others must match native code that either keeps all subnormals or
treats them all as zero.

To try a GPU, `scripts/check-spirv.sh --bundle DIR` also leaves the shaders
and the host in `DIR`. On an x86-64 Linux machine with a Vulkan driver,
`DIR/run.sh` runs them on the first GPU, or on the one whose name contains
its argument. It skips shaders that need a missing feature and lists each
difference. Kernels named `float_ratios`, `float_quotients` and `double_` may
differ in the last bits, because Vulkan allows that.
