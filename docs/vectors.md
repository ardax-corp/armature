# Vector kernels

Use a `Kernel` to compile a straight-line expression over 16-byte buffers.
For example, the following kernel adds two groups of four 32-bit integers
and reverses the order of the four sums. This program generates x86-64
machine code on any build host.

```coil
use armature::builtins::Native;
use armature::ir::Binary;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_native::{Linux, Mode};

fn main() {
    let k = Kernel::new(Shape::I32x4, 2);
    let sum = k.push(Step::Apply(Binary::Add, 0, 1));
    k.output = k.push(Step::Permute(sum, [3, 2, 1, 0]));
    let bytes = generate(new Linux(Native::SystemV64, Mode::Auto), k)?;
}
```

The two inputs have IDs 0 and 1. Each `push` returns the next ID, so
`sum` is 2. Choose any input or step as the output. Forward references
are invalid. A kernel has one shape throughout.

| Shape | Lane count | C element |
| --- | ---: | --- |
| `Shape::I8x16` | 16 | `uint8_t` |
| `Shape::I16x8` | 8 | `uint16_t` |
| `Shape::I32x4` | 4 | `uint32_t` |
| `Shape::I64x2` | 2 | `uint64_t` |
| `Shape::F32x4` | 4 | `float` |
| `Shape::F64x2` | 2 | `double` |

For [DWARF and CodeView watches](blocks.md#debug-wide-integers-and-first-class-vectors),
choose the lane type independently of the C storage spelling. For
example, `Scalar::Vector(Lane::I16)` displays eight signed lanes and
`Scalar::Vector(Lane::U16)` displays the same bits as unsigned values.

For integer shapes, `Step::Apply` takes `Binary::Add`, `Sub`, `Mul`, `And`, `Or`,
`Xor`, [comparisons](#comparisons-and-lane-masks) or [per-lane shifts](#per-lane-integer-shifts). Use
[`Step::Shift`](#shift-all-lanes-by-one-count) for a count that is the same in every lane. Arithmetic wraps
independently in each lane. For example,
`Step::Apply(Binary::Mul, 0, 1)` on `Shape::I16x8` keeps the low 16 bits
of each of eight products. Signed and unsigned inputs give the same low bits.

For floating-point shapes, use `Step::Float` with `FloatOp::Add`, `Sub`,
`Mul` or `Div`. Each step rounds at the selected precision using the
target's [scalar floating-point rules](floating.md#operations). Use
the default floating-point environment with exceptions masked. NaN payloads
after arithmetic can differ between targets. The following example computes
four single-precision ratios, one per lane. It preserves the separate
rounding of the numerator and denominator.

```coil
use armature::builtins::Native;
use armature::ir::FloatOp;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_native::{Linux, Mode};

fn main() {
    let k = Kernel::new(Shape::F32x4, 2);
    let sum = k.push(Step::Float(FloatOp::Add, 0, 1));
    let difference = k.push(Step::Float(FloatOp::Sub, 0, 1));
    k.output = k.push(Step::Float(FloatOp::Div, sum, difference));
    let bytes = generate(new Linux(Native::Aapcs64, Mode::RequireSimd), k)?;
}
```

For all shapes, `Step::Permute(source, order)` reads
one vector. Element `i` of the result is element `order[i]` of the source.
Supply exactly one index per lane. Repeated indices are allowed and
indices start at zero. Lane zero occupies the lowest memory address.
Permutations copy bits, including the sign of zero and NaN payloads.

### Comparisons and lane masks

Use `Step::Apply` with `Binary::Eq`, `Ne`, `LtS`, `LeS`, `GtS`, `GeS`,
`LtU`, `LeU`, `GtU` or `GeU` on integer lanes. The suffix selects signed
or unsigned order at the lane width. For floating-point lanes use
`Step::CompareFloat(predicate, a, b)` with `FloatCmp::Eq`, `Ne`, `Lt`,
`Le`, `Gt`, `Ge`, `Ordered` or `Unordered`. When either input is NaN
only `Ne` and `Unordered` are true. Positive and negative zero compare equal.

Each true lane contains all one bits. A false lane contains zero bits.
Combine comparisons of any shape with `And`, `Or` and `Xor`. A true floating
lane has a NaN bit pattern, so extract the mask before doing arithmetic.

To return packed bits from a kernel, set `k.output = k.push(Step::Mask(id))`.
This step must be the result and cannot feed another step. It extracts
the high bit of each lane, even for raw data such as negative zero. Lane
zero contributes bit zero. For example, matches in lanes 0 and 7 produce
129. The destination is still **16 bytes**. The low I32 holds the bits
and all unused bits are zero.

For scalar users, `vector_search::mask(sink, k, inputs)?` accepts an
ordinary kernel **without** a terminal mask. It appends a private 16-byte
slot, a masked copy of the kernel and an I32 load to a function, block
or SSA builder. Supply one address ID per input. Use `any(sink, bits)`
for I32 zero or one, or `Node::Unary(Unary::Ctz, bits)` for the first
matching index. A zero mask gives 32 for I32 trailing zeros.

This example builds an object containing two C-callable functions.
`uint32_t any_equal(const void *a, const void *b)` requires 16 readable
bytes at each pointer and tests corresponding positions.
`uint64_t find_byte(const void *p, uint64_t length, uint32_t needle)`
searches for the low byte of the needle. It returns the first matching
index or the length on a miss. The graph tests 64 bytes at a time while
that many remain, then 16, and scans the tail one byte at a time. It never
reads outside the given length. To vectorize existing loops of this kind,
use [the pass for search loops](search-loops.md).

```coil
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Error, Binary, Kernel, Shape, Step, Width};
use armature::targets::open_target;
use armature::vector_search::{any, find_byte, mask};

fn main() {
    let module = match open_target("x86_64", true) {
        Ok(writer) => writer,
        Err(message) => {
            raise Error::Unsupported(message);
        },
    };
    let k = Kernel::new(Shape::I8x16, 2);
    k.output = k.push(Step::Apply(Binary::Eq, 0, 1));
    let b = Block::new([Width::I64, Width::I64]);
    let bits = mask(b, k, [0, 1])?;
    b.exit = Exit::Return(any(b, bits));
    let _ = module.graph("any_equal", new Graph([b], Width::I32))?;
    let _ = module.graph("find_byte", find_byte())?;
    let object = module.finish()?;
}
```

SSE2 uses `pcmpeqb` and `pmovmskb` for byte equality and extraction.
NEON uses `cmeq` and combines sign bits in progressively wider lanes.
RVV can pack a comparison predicate directly. Scalar expansion implements
the same bit order on baseline RV64 and when registers are scarce.
See [the guard-page test](../tests/vector_search.c) and
[the comparison matrix](../tests/vector_compare.c).

### Shift all lanes by one count

Use `Step::Shift(op, values, count)` when every lane moves by the same
number of bits, known when you build the kernel. `op` is `Binary::Shl`,
`Binary::ShrU` or `Binary::ShrS`, and `count` is a plain number from 0 to
one less than the lane's bits. The verifier rejects any other count with
`Error::InvalidOperand`, and a floating-point shape with
`Error::MixedWidths`.

This kernel swaps the two bytes of eight 16-bit words:

```coil
use armature::builtins::Native;
use armature::ir::Binary;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_native::{Linux, Mode};

fn main() {
    let k = Kernel::new(Shape::I16x8, 1);
    let high = k.push(Step::Shift(Binary::Shl, 0, 8));
    let low = k.push(Step::Shift(Binary::ShrU, 0, 8));
    k.output = k.push(Step::Apply(Binary::Or, high, low));
    let bytes = generate(new Linux(Native::SystemV64, Mode::RequireSimd), k)?;
}
```

Prefer it to a vector of equal counts. NEON shifts any lanes with one
instruction, RISC-V V with one for each 31 bits, and SSE2 with one for 16-,
32- and 64-bit lanes. On SSE2, bytes need up to six instructions and a
64-bit right shift with sign fill needs five. Those two also need one
scratch register. WebAssembly has one instruction for every width. Kernels
with this step stay packed in `Mode::Auto`.

[This test](../tests/vector_shift.c) compares every count at every width
with C. The [lowering](design.md#packed-integer-shifts) has the sequences.

### Per-lane integer shifts

Use `Step::Apply(op, values, counts)` with two vectors of the same integer
shape. Each lane uses its own count modulo the lane width in bits, including
counts with the high bit set. `Binary::Shl` shifts left, `Binary::ShrU`
shifts right with zero fill and `Binary::ShrS` shifts right with sign fill.
Only the lane's bits participate, even after an overflowing addition.

For example, shifting the four 32-bit words `[8, 8, 8, 0x80000000]`
right with sign fill using counts `[0, 1, 33, 63]` produces
`[8, 4, 4, 0xffffffff]`. The effective counts are `[0, 1, 1, 31]`.

```coil
use armature::builtins::Native;
use armature::ir::Binary;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_native::{Linux, Mode};

fn main() {
    let k = Kernel::new(Shape::I32x4, 2);
    k.output = k.push(Step::Apply(Binary::ShrS, 0, 1));
    let bytes = generate(new Linux(Native::Aapcs64, Mode::Auto), k)?;
}
```

SSE2, NEON and RISC-V V support all three shifts at all four integer
lane widths. On x86-64, SSE2 uses three, four or five masked steps
for 8-, 16- or 32-bit lanes. For 64-bit lanes it shifts two copies
of the vector with different counts and joins the results. Each
sequence reserves three scratch registers. Inline kernels sharing the
SIMD bank with scalar floating-point code fall back to scalar shifts.

For standalone x86-64 pointer kernels, `Mode::Auto` keeps scalar lowering
when a live shift uses 32- or 64-bit lanes. This saves code space and
was faster in the measured kernels. Use `Mode::RequireSimd` to force
the packed sequence. The x86-64 [by-value interface](#passing-vectors-by-value)
also supports every shift width. See the [lowering and measurements](design.md#packed-integer-shifts).

## Calling from C

Use `Module.define` with the generated bytes in a [module](modules.md)
for the same target. Use `m.declare(name, k.signature(), Width::I64)?`
to check named callers against the pointer signature. The example above
has this C declaration when exported as `reverse_sum`.

```c
#include <stdint.h>
uint32_t *reverse_sum(uint32_t *dst, const uint32_t *a, const uint32_t *b);
```

The destination comes first, followed by 1 to 255 input pointers. Each
pointer must cover 16 bytes aligned for the lane type. The kernel reads
all required inputs before writing any result, so the destination can
overlap any input. The return value is the destination pointer. There
are no implicit loops, bounds checks or tail operations. For an array,
call once per full vector and handle remaining elements separately.

[examples/vector.coil](../examples/vector.coil) exports the same operations
in automatic and scalar modes. Generate a linkable object with this command,
changing the last argument to `aarch64` or `riscv64` for cross-compilation.

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/vector.coil -- x86_64 > vector.o
```

## Passing vectors by value

For a standalone function that accepts and returns C vectors, choose
`ByValue` for a Linux ABI or [`PlatformValue`](#selecting-the-platform-vector-abi)
for any built-in platform. All inputs and the single result have the kernel's
shape. This example exports a function that subtracts two groups of four
floats and reverses the lanes.

```coil
use armature::Target;
use armature::builtins::Native;
use armature::elf::Module;
use armature::ir::FloatOp;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_native::ByValue;

fn main() {
    let k = Kernel::new(Shape::F32x4, 2);
    let delta = k.push(Step::Float(FloatOp::Sub, 0, 1));
    k.output = k.push(Step::Permute(delta, [3, 2, 1, 0]));
    let m = Module::new(Target::SystemV64);
    let _ = m.define("value_reverse", generate(new ByValue(Native::SystemV64), k)?)?;
    let object = m.finish();
}
```

With GCC or Clang, use the matching 16-byte vector type. For example,
the call below returns `{-9, -1, -5, -1}`.

```c
typedef float singles __attribute__((vector_size(16)));
extern singles value_reverse(singles, singles);

singles example(void) {
    return value_reverse((singles){1,-2,3,-4}, (singles){2,3,4,5});
}
```

For AArch64 Linux, use `Target::Aapcs64` and `Native::Aapcs64` together.
Both ABIs accept 1 to 255 vector inputs. The first eight occupy XMM0–7
or V0–7, with further arguments in consecutive 16-byte stack slots.
The result occupies XMM0 or V0. Unused inputs keep their ABI positions.
See [the C tests](../tests/vector_value.c) for all six shapes.
When a by-value call can throw, see how to
[release local handles during unwinding](modules.md#protect-a-packed-simd-call).

On these two targets the kernel must fit the [packed operations](#selecting-a-lowering)
and available volatile registers. Only live inputs need registers, including
those loaded from the stack. Unsupported operations and excessive register
pressure return `Error::Unsupported`. To use the portable pointer
interface instead, generate a separate function and change the C prototype.

Use `Module.define` to export these bytes. Leave off `k.signature()`, which
describes the pointer interface. Use `Node::Vector` for inline kernels.

For fixed-size vectors on RV64 Linux, use `new ByValue(Native::Lp64d)`
for baseline bytes. The first four vectors occupy pairs of integer
registers a0–a7. Later vectors occupy consecutive 16-byte stack slots.
The result arrives in a0 and a1, even for floating-point lanes. Each
input uses two of the 256 scalar argument slots, allowing up to 128
inputs subject to the frame limit. To enable RVV, use the typed form below.

Compile the C side of this fixed-vector interface with
`-march=rv64gc -mabi=lp64d` when using GCC, even for an Armature
`riscv64+v` object. With `-march=rv64gcv`, GCC 15.2 can pass stack
vectors by reference. Mixing the two conventions can cause invalid
memory accesses. If the C side requires V, use the buffer interface
or wrap the call in a separate baseline translation unit.

### Selecting the platform vector ABI

Use `armature::vector_abi::PlatformValue` with the same target description
you use to open the object writer. The following program creates the
bytes of a Windows object exporting `add4`. Substitute `x86_64-macos`,
`aarch64-macos`, `x86_64`, `aarch64` or `riscv64` to cross-compile it.

```coil
use tests::assert;
use armature::ir::{Binary, Error};
use armature::targets::{ObjectWriter, PlatformAbi, TargetSpec};
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_abi::PlatformValue;

fn build(ObjectWriter writer, PlatformAbi abi) -> Result<Vec<byte>, Error> {
    let k = Kernel::new(Shape::I32x4, 2);
    k.output = k.push(Step::Apply(Binary::Add, 0, 1));
    let bytes = generate(new PlatformValue(abi), k)?;
    let _ = writer.define("add4", bytes)?;
    return writer.code.finish();
}

fn main() {
    let target = TargetSpec::parse("x86_64-windows")?;
    let writer = target.open_object(false)?;
    match build(writer, target.abi) {
        Ok(object) => {
            assert!(object.len() > 0);
        },
        Err(_) => {
            raise "vector emission failed";
        },
    }
}
```

Declare the function with the default C convention in Clang.

```c
typedef unsigned int words4 __attribute__((vector_size(16)));
extern words4 add4(words4, words4);
```

- Linux uses the conventions above. Both RISC-V target names use the
  baseline LP64D implementation for this API.
- Intel and Apple Silicon Macs use XMM0–7 and V0–7 respectively, then
  consecutive 16-byte stack slots. This applies to homogeneous vector
  signatures only.
- Windows x64 passes pointers to caller-provided vector copies in RCX,
  RDX, R8 and R9, then on the stack after the 32-byte home area. The
  result is in XMM0. Use the default convention, leaving `__vectorcall`
  off the declaration. No additional pointer indirection is needed in C.

Windows leaf kernels use the six volatile registers XMM0–5. All four
integer lane widths support wrapping multiplication. I16x8 uses
`PMULLW` directly. Live I8x16, I32x4 or I64x2 products reserve XMM4
and XMM5 for intermediate results, leaving four registers for inputs
and other values. Per-lane shifts reserve XMM3–5, leaving
three registers for live values. A shift of all lanes by one count
reserves at most XMM4. Unused inputs and dead steps do not consume registers.
A mixed-half I16x8 permutation reserves XMM4. Other I16x8
permutations need no scratch register. Byte permutations use up to
three scratch registers (XMM3–5). The scheduler rejects by-value
kernels that exceed the available registers.
The generated leaf keeps the stack and nonvolatile registers unchanged. See the
[generator](../testing/platform_vectors.coil) and [C caller](../tests/platform_vectors.h)
for an example with 17 arguments and unused positions.

### Mixing vectors and floating-point scalars

Use `BroadcastValue` to export a standalone kernel such as
`x * scale + bias` with ordinary scalar arguments for the two coefficients.
The caller can pass a different scale and bias on every call.

```c
typedef float singles4 __attribute__((vector_size(16)));
extern singles4 affine(singles4 x, float scale, float bias);
```

Supply one type per kernel input in declaration order. The generated
function broadcasts each scalar across all lanes before running the
kernel. The following example emits the body for Apple Silicon.

```coil
use armature::ir::{FloatOp, Width};
use armature::targets::PlatformAbi;
use armature::vector::{Kernel, Shape, Step, generate};
use armature::vector_abi::BroadcastValue;

fn main() {
    let params: Vec<Width> = [Width::F32x4, Width::F32, Width::F32];
    let abi = new BroadcastValue(PlatformAbi::AppleArm64, params);
    let k = Kernel::new(Shape::F32x4, 3);
    let scaled = k.push(Step::Float(FloatOp::Mul, 0, 1));
    k.output = k.push(Step::Float(FloatOp::Add, scaled, 2));
    let bytes = generate(abi, k)?;
}
```

To export the function, use `writer.define("affine", bytes)?` as in the
[object example](#selecting-the-platform-vector-abi). Select the ABI from
the same target as the writer. Each scalar occupies a position even
when unused. The caller supplies the original scalar, with no explicit
packing or temporary vector required.

| Kernel shape | Accepted argument types | Result |
| --- | --- | --- |
| F32x4 | `Width::F32x4` or `Width::F32` | F32x4 |
| F64x2 | `Width::F64x2` or `Width::F64` | F64x2 |

Broadcasting copies bits, including signed zeros and NaN payloads.
Arithmetic uses the kernel's ordinary floating-point rules. There is
no implicit promotion or demotion. Integer kernels accept vector
arguments only. Use fixed signatures with the default C convention.

On System V AMD64 and both Arm64 ABIs, scalars and vectors share
eight register positions. Windows x64 uses four positions, with
scalars in XMM registers and pointers to vector copies in integer
registers. These targets require a volatile register schedule. If
generation fails under register pressure, use a buffer kernel.
Linux RV64 uses LP64D scalar arguments and two integer words per
vector. Its ordinary scalar argument and frame limits apply.

Run `scripts/check-vector-abi.sh` with the Coil toolkit, Clang, LLD and
QEMU user emulators installed to exercise the Linux profiles. The
[shared C fixture](../tests/platform_vectors.h) also runs on macOS and
Windows. To call a vector function from typed IR, use the call plan below.

### Calling a C function pointer with vectors

Use `armature::vector_calls::plan` once per fixed C signature in a
module. Reuse its `CallPlan` for named functions and function pointers
with that signature. Give each plan a unique fallback symbol. Armature
defines it only on targets that need a separate adapter. The example
below generates a caller with this C interface.

```c
typedef float singles4 __attribute__((vector_size(16)));
typedef singles4 (*scale_fn)(singles4, float);
extern singles4 *apply_scale(scale_fn fn, singles4 *inout, float factor);
```

```coil
use armature::ir::{Error, Function, Node, Prototype, Width, infer};
use armature::targets::{FramedWriter, TargetSpec};
use armature::vector_calls::plan;

fn build(FramedWriter writer) -> Result<Vec<byte>, Error> {
    let v = Width::F32x4;
    let w = Width::I64;
    let sig = new Prototype([v, Width::F32], v);
    let scale = plan(writer, "invoke_scale", sig)?;
    let f = Function::new([w, w, Width::F32], w);
    let x = f.push(Node::Load(v, 1));
    let widths = infer(f.params, f.nodes)?;
    let y = scale.invoke(f, widths, 0, [x, 2])?;
    let _ = f.push(Node::Store(1, y));
    f.output = 1;
    let _ = writer.object.code.function("apply_scale", f)?;
    return writer.object.code.finish();
}

fn main() {
    let spec = TargetSpec::parse("aarch64")?;
    let writer = spec.open_framed(true)?;
    if build(writer).is_err() {
        raise "callback emission failed";
    }
}
```

- Open one `FramedWriter` with `spec.open_framed(true)?` to include
  unwind information. Use its `object` for all other definitions,
  including the caller. Keep the plan with this writer and target.
- The prototype lists the actual C parameters. Each may be any of the
  six vector widths, F32 or F64. The result must be one vector.
  Scalar arguments keep their original precision. The callback decides
  what to do with them. Use the platform default, nonvariadic convention.
- `invoke(sink, widths, pointer, args)?` takes the current value widths,
  the I64 ID of the function pointer, and the argument IDs in order.
  It checks the IDs, arity and types before appending nodes and returns
  a vector ID. Use `infer` on a function or block, or maintain a current
  width table alongside an SSA builder to avoid rescanning long bodies.
  The caller is responsible for a valid function pointer with the exact
  declared ABI and signature.
- To [record the callback location](calls.md#record-callback-locations),
  import `armature::CallLog`, create `let log = new CallLog([]);` once
  per function emission and use
  `let y = scale.invoke_at(f, widths, 0, [x, 2], 42, log)?;`.
  After emitting `apply_scale`, read `log.sites` for the frontend key
  (42 here) and the byte offset of the indirect call from the start
  of the function. This works on the packed and RV64 routes.
  When `needs_adapter()` is true, the indirect instruction belongs to
  the adapter. In that case `invoke_at` returns `Error::Unsupported`
  before appending nodes. Use `invoke` and look up the named adapter
  in `lines.call_sites(caller_id)?` to map the caller's instruction.
- For a named function, replace the invocation in the example with
  `let y = scale.direct(f, widths, "scale4", [x, 2])?;`. The C symbol
  `scale4` must match `scale_fn`. It can be defined in this module or
  supplied by the linker. The pointer parameter is then unused and can
  be removed if you also renumber the inputs. When `needs_adapter()` is
  false, named calls use a direct call relocation. Use
  `lines.call_sites(caller_id)?` to find the instruction for a
  [source map](modules.md#linux-source-maps). For these direct calls on
  x86-64 and Arm64, the module checks the full vector prototype across
  all callers.
  On RV64, the module checks the lowered I128 signature.
- On both RV64 targets, `needs_adapter()` returns false. The plan checks
  the original vector types, reinterprets each vector as I128, and emits
  an ordinary direct or indirect call. The result is reinterpreted back
  to its declared shape. FP scalars keep their own ABI slots. This path
  uses two of the 256 scalar argument slots per vector, plus any required
  stack padding. It emits no adapter or input cells.
- On x86-64 System V and Arm64 (Linux and macOS), `needs_adapter()`
  returns false for up to 256 operand slots. Count two per vector and
  one per F32 or F64. The first eight parameters each occupy one SIMD
  register. Later arguments go straight to the outgoing stack area,
  with vectors aligned to 16 bytes. F32 occupies four bytes on Apple
  Arm64 and eight elsewhere. No input cells are needed. Values live
  across the call may still require saves or spills.
- On Windows x64, `needs_adapter()` also returns false through 256
  operand slots. Each vector gets a private 16-byte aligned copy in
  the outgoing frame. The first four parameters use the corresponding
  integer register for a vector pointer or XMM register for a scalar.
  Later pointers and scalars follow the 32-byte home area. The vector
  result arrives in XMM0.
- Above 256 operand slots on x86-64 or Arm64, `needs_adapter()`
  returns true. A named call passes the
  [symbol address](modules.md#take-the-address-of-a-symbol) to the adapter.
  Each plan checks its own inputs. The module cannot compare prototypes
  across calls through symbol addresses.
  Each invocation reserves one aligned 16-byte cell per argument, with
  a minimum of one. The result reuses cell zero after all inputs have
  been read. The adapter receives the function pointer, destination and
  cell base as three I64 values and returns the destination address.
  Scalar cells use the first four or eight bytes. No heap is involved.
- On x86-64 and Arm64 the outgoing adapter fits all 256 parameters,
  including Windows x64 private copies. Large allocations use the
  target's [stack probes](memory.md#large-frames-and-guard-pages). LP64D uses Armature's ordinary scalar and I128 call lowering,
  including its limits on expanded argument slots. Large signatures or
  callers can also reach the target's local frame limit.

To export a three-pointer adapter unconditionally, use
`armature::vector_calls::define(writer, name, sig)?` instead. Its
`Callback` provides the same `invoke` method and the adapter function
ID in `id`. This is useful for hosts that already supply packed cells.

See the [C integration tests](../tests/platform_vectors.h) for stack
arguments and overlapping buffers. Run `scripts/check-vector-abi.sh --cross`
to include libgcc stack walks on AArch64 and RV64 with the cross GCC
toolchains and QEMU. The Linux host check walks through both the adapter
and the generated typed caller. The Windows integration tests overwrite
the home area and private copies, and use `RtlVirtualUnwind` to walk
through a mixed vector and scalar call.

## Calling a kernel with I128 values

Use `vector::as_i128(k)?` to obtain a verified kernel wrapped in an
ordinary `Function` with one `Width::I128` per input and an I128 result.
The least significant bits hold lane zero. This interface works with
`Node::Direct`, typed indirect calls and graph edges. Declare the matching
C type as `unsigned __int128` on all three Linux targets. On RV64 LP64D
it also matches the fixed-size C vector convention above. On x86-64 and
AArch64 use `ByValue` for the C vector convention instead.

This example exports a four-lane addition for the V profile. Change
`Rv64::with_v()` to `Rv64::baseline()` to use the same signature on
a machine without the vector extension.

```coil
use armature::builtins::riscv64_elf;
use armature::elf::typed_for;
use armature::ir::Binary;
use armature::rv64::Rv64;
use armature::vector::{Kernel, Shape, Step, as_i128};

fn main() {
    let k = Kernel::new(Shape::I32x4, 2);
    k.output = k.push(Step::Apply(Binary::Add, 0, 1));
    let f = as_i128(k)?;
    let object = typed_for(riscv64_elf(Rv64::with_v()), "add_words", f)?;
}
```

### Applying a kernel to existing I128 values

Use `apply_i128(sink, kernel, inputs)?` with a `Function`, `Block` or
`ssa::Builder`. Supply one existing I128 value ID per input, in kernel
order. The returned ID belongs to the enclosing body. This example adds
two pairs of 64-bit integers independently, swaps the sums and combines
the result with an I128 mask.

```coil
use armature::ir::{Binary, Function, Node, Width, generate};
use armature::vector::{Kernel, Shape, Step, apply_i128};
use armature::x64::SystemV;

fn main() {
    let w = Width::I128;
    let f = Function::new([w, w, w], w);
    let k = Kernel::new(Shape::I64x2, 2);
    let sum = k.push(Step::Apply(Binary::Add, 0, 1));
    k.output = k.push(Step::Permute(sum, [1, 0]));
    let swapped = apply_i128(f, k, [0, 1])?;
    f.output = f.push(Node::Apply(Binary::Xor, swapped, 2));
    let bytes = generate(new SystemV(), f)?;
}
```

The helper checks the kernel and argument count before appending nodes.
Verify or generate the completed body to check IDs and types. When the
kernel selects an input directly, the helper returns its ID unchanged.

Both `apply_i128` and `as_i128` operate directly on pairs of words for
I64x2 arithmetic, bitwise operations and permutations of complete 64-bit
halves. For instance, F32x4 order `[2, 3, 0, 1]` exchanges halves and
preserves the original bits. Order `[3, 2, 1, 0]` also reverses lanes
inside each half, so it uses the ordinary inline kernel path.

If any live step requires the inline path, the whole kernel uses one
16-byte aligned slot per live input and reuses the first slot for the
result. These slots leave the volatile SIMD registers available for
packed execution. Register pressure may still cause spills. See
[`integer_products` and `integer_products_blocks`](../examples/vector.coil)
for the same I32x4 operation on four I128 arguments in a function and
in a graph. Both compute `x*y + z*w` modulo 2³² per lane. On x86-64
System V the fourth I128 arrives on the stack. On AArch64 Linux the
eight argument words arrive in registers.

## Automatic straight-line vectorization

If your frontend emits independent scalar operations on adjacent elements,
use `armature::slp::vectorize` on a function or `vectorize_graph` on a
graph. This optional pass recognizes groups of operations within a block
and replaces each matching group with one `Node::Vector`. For example,
the following code subtracts two arrays of four I32 values into a third
and returns the destination pointer.

```coil
use armature::ir::{Binary, Function, Node, Width, transform};
use armature::slp::vectorize;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w, w], w);
    let differences: Vec<int> = Vec::new();
    for i in 0..4 {
        let x = f.push(Node::LoadAt(Width::I32, 1, i * 4));
        let y = f.push(Node::LoadAt(Width::I32, 2, i * 4));
        differences.push(f.push(Node::Apply(Binary::Sub, x, y)));
    }
    for i in 0..4 {
        let _ = f.push(Node::StoreAt(0, i * 4, differences[i]));
    }
    f.output = 0;
    let packed = transform(f, vectorize)?;
}
```

For a graph use `transform_graph(g, vectorize_graph)?` from
`armature::graph`. Run the pass after removing dead calculations and
before lowering to a target. It operates on verified IR and uses the
same [target fallback rules](#inline-operations-in-functions-and-graphs)
as handwritten kernels. It does not unroll loops.

Use `armature::slp::vectorize_graph_tracked` in a
[source-mapped pipeline](pipeline.md#preserve-source-positions-through-optimization).
The fused kernel takes the first scalar load's source position. To step
through each original lane separately, omit this pass. Surrounding
operations and the block exit keep their own source positions.

The pass looks for two 16-byte input regions and one 16-byte result.
All three pointers must be available before the group. Each lane needs
two loads and the same binary operation with the same operand order.
Use I32 or I64 for wrapping add, subtract, multiply, AND, OR or XOR.
Use F32 or F64 for add, subtract, multiply or divide. The pass does
not reassociate expressions. Use ordinary memory and the default
floating-point environment.

The stores must come last in increasing lane order starting at offset
zero. This preserves the snapshot even when buffers partially overlap.
Interleaved reads and writes stay scalar. A later use of any individual
load, calculation or store result also keeps the group scalar, including
uses in calls, returns and outgoing edges. The pass scans each block
in linear time and allocates one last-use and remapping table only
after finding a candidate. See [the full example](../examples/vector.coil)
and [its C caller](../tests/vector_value.c).

## Selecting a lowering

`Mode::Auto` uses the requested target's baseline, independent of the host.
`Mode::Scalar` always uses scalar instructions. Use
`Mode::RequireSimd` to get `Error::Unsupported` when the entire live
expression cannot use the packed implementation.

| Linux target | Packed operations | Packed input limit |
| --- | --- | ---: |
| `Native::SystemV64` | SSE2 arithmetic, logic, comparisons, masks, shifts and all permutations | 5 |
| `Native::Aapcs64` | NEON arithmetic, logic, comparisons, masks, shifts and all permutations | 7 |
| `Native::Lp64d` | Scalar only | — |

For [RISC-V V 1.0](riscv64.md#opting-into-the-vector-extension), pass
`Rv64::with_v()` directly to `vector::generate`. This separate profile
supports all six shapes and all permutations with up to 29 simultaneously
live vector registers. It uses the ordinary pointer ABI and accepts stack
arguments.

On SSE2, `Step::Permute` accepts any eight I16x8 lane indices in
0–7, including duplicates. If each output half reads a single input
half, Armature can swap or duplicate the halves with `pshufd`, then
reorder words with `pshuflw` and `pshufhw`. For example,
`[7, 6, 5, 4, 3, 2, 1, 0]` reverses the vector in three instructions.

If either output half mixes lanes from both input halves, as in
`[0, 4, 1, 5, 2, 6, 3, 7]`, Armature builds the two halves separately
and joins them with `shufps`. This takes seven shuffles and one scratch
register. It preserves the exact lane bits. See `weave16` in the
[vector example](../examples/vector.coil) for a chain that keeps the
input live across the first permutation.

For I8x16, supply 16 indices in 0–15. The x86-64 implementation
uses baseline SSE2 on Linux, macOS and Windows. No SSSE3 feature
check or constant pool is needed.

| Byte order | SSE2 scratch registers |
| --- | ---: |
| Broadcast one byte to all lanes | 0 |
| Reorder intact pairs, optionally swapping bytes in every pair | 0 or 1 |
| Repeat the same arbitrary eight selections twice | 2 |
| Any other order | 3 |

The first matching row applies. For example, reversing all 16 bytes
reverses eight words and swaps their bytes using one temporary.
For a general order Armature gathers the containing words for eight
bytes at a time. Each word is multiplied by 1 or 256 to place the
requested byte in the high position. A logical shift and an unsigned
pack then join the two halves without saturating any byte. See
`weave8` in the [vector example](../examples/vector.coil) for repeated
indices and a source used again after the permutation.

All four integer widths support packed wrapping multiplication.
The same lowering applies to standalone kernels and inline regions.

| Target | Lane bits | Packed instructions |
| --- | --- | --- |
| SSE2 | 8 | `pmullw` on separate even and odd bytes, then shifts and `por` |
| SSE2 | 16 | `pmullw` |
| SSE2 | 32 | Two `pmuludq` operations with shuffles and `punpckldq` |
| SSE2 | 64 | Three `pmuludq` operations with shifts and addition |
| NEON | 8, 16, 32 | `mul` |
| NEON | 64 | `mul` and `uaddlp` for cross products, then `umull` and `add` |
| RISC-V V 1.0 | 8, 16, 32, 64 | `vmul.vv` |

For 64-bit products on SSE2 and NEON, splitting each operand into two
32-bit halves lets the compiler omit the high-by-high product. It would
contribute only bits above bit 63.

For a standalone pointer kernel consisting of one multiplication,
`Mode::Auto` keeps 64-bit products scalar on SSE2 and NEON. It also
keeps 32-bit products scalar on SSE2 to avoid the shuffle chain.
Use `Mode::RequireSimd` to force the packed sequence. This choice
does not apply to by-value vectors, larger expressions or inline regions.
See [product measurements](design.md#packed-integer-multiplication) for
code sizes and a reproducible latency benchmark.

A live multi-instruction product reserves two scratch registers. This
leaves room for up to 14 simultaneous vector values on SSE2 or 22 on
NEON in a standalone kernel. Unused products reserve nothing. Inline
regions sharing registers with scalar values can run out sooner and
use the scalar fallback.

Armature can place a result in the register of an input used for the
last time. For example, in `a - (a + b)` with I16x8 lanes, `a` must
survive the addition. SSE2 adds `a` into `b` and subtracts the sum
from `a`. This fits even when inline code has only two XMM registers
available. The [vector example](../examples/vector.coil) uses the same
strategy for the product in `reuse32`.

NEON and RISC-V V can reuse either input register without changing
operand order. SSE2 can swap integer additions, products, bitwise
operations and equality tests, plus floating-point equality, inequality,
ordered and unordered tests. Floating-point arithmetic keeps the
original operand order to preserve NaN payload selection.

The SSE2 and NEON leaf paths use volatile vector registers and no stack space.
When inputs exceed the register argument limit, a live operation is
unsupported or vector registers run out, automatic mode lowers the
whole kernel through the scalar allocator. Its usual frame limits apply.
The mode controls code generation and makes no execution speed guarantee.

## Vector values

Use a vector width when a 16-byte snapshot needs its own ID, for
example when memory may change between a load and the use of its value.
The widths are `Width::I8x16`, `I16x8`, `I32x4`, `I64x2`, `F32x4` and
`F64x2`. Given a kernel, `armature::ir::vector_width(k.shape)` returns
the corresponding width. All six types are distinct.

The following program compiles a function with the C signature
`uint32_t *difference(uint32_t *dst, const uint32_t *x, const uint32_t *y)`.
Each array covers four elements. The destination can overlap either input.

```coil
use armature::ir::{Binary, Function, Node, Width, generate};
use armature::vector::{Kernel, Shape, Step};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w, w], w);
    let x = f.push(Node::Load(Width::I32x4, 1));
    let y = f.push(Node::Load(Width::I32x4, 2));
    let k = Kernel::new(Shape::I32x4, 2);
    k.output = k.push(Step::Apply(Binary::Sub, 0, 1));
    let difference = f.push(Node::Map(k, [x, y]));
    let _ = f.push(Node::Store(0, difference));
    f.output = 0;
    let bytes = generate(new SystemV(), f)?;
}
```

- `Load` and `LoadAt` read 16 bytes. Lane zero starts at the lowest
  address. Use ordinary memory with sufficient alignment for the
  chosen target. `Store` and `StoreAt` return the stored vector ID's value.
- `Node::Map(k, inputs)` takes one value ID per input and returns a new
  vector ID of the same shape. It has no memory effects. The inputs may
  repeat. Use a single kernel with multiple steps to share intermediates
  and keep them available for packed scheduling.
- `Node::Reinterpret(width, id)` preserves all 128 bits between vector
  shapes or between a vector and I128. For example, reinterpret a
  `Node::WideConst(low, high)` as a vector to provide literal bits.
  `Node::Word(id, 0)` and `Node::Word(id, 1)` read the low and high 64 bits
  of a vector. To build one from two I64 values, reinterpret
  `Node::Words(low, high)`.
- Internal [block arguments](blocks.md) must match exactly on every edge.
  A vector may remain live across a call. See `snapshot_map` in
  [examples/vector.coil](../examples/vector.coil) for a callback that
  chooses the next block after the first input has been loaded.

On Linux a vector width can also appear directly in a
[function or call signature](#vectors-in-ordinary-signatures). Elsewhere
use pointers, [explicit I128 carriers](#calling-a-kernel-with-i128-values)
where supported, a [call plan](#calling-a-c-function-pointer-with-vectors)
or the [platform vector ABI](#selecting-the-platform-vector-abi) for
standalone kernels. The C input format exposes both
[vector values](handoff.md#vector-values-119) and
[buffer kernels](handoff.md#vector-kernels-115).

The built-in targets recognize consecutive loads in kernel input order
followed immediately by a map and a store with no other uses. This
sequence emits the buffer kernel directly. For existing snapshots, maps
that only permute whole 64-bit halves, operate bitwise or compute on
I64x2 lanes can use the two words directly. More general maps can use
private stack storage. See [vector value lowering](design.md#vector-value-lowering)
for the costs and target integration steps.

## Vectors in ordinary signatures

On x86-64 System V, AArch64 Linux and RV64 Linux, use the six vector
widths as parameters and results of a `Function`, `Graph`, named call or
callback prototype. They can appear in any position beside integers,
floats, I128, `Void` and [result buffers](calls.md). Pass one value ID
per vector.

This function has the C signature
`singles4 blend(singles4 (*fn)(double, singles4, int64_t), singles4 x, int64_t n, double k)`.
It calls `fn` and adds `x` to the result. `x` stays live across the call.

```coil
use armature::ir::{FloatOp, Function, Node, Prototype, Width};
use armature::targets::open_target;
use armature::vector::{Kernel, Shape, Step};

fn main() {
    let v = Width::F32x4;
    let w = Width::I64;
    let d = Width::F64;
    let f = Function::new([w, v, w, d], v);
    let sig = new Prototype([d, v, w], v);
    let y = f.push(Node::Indirect(0, [3, 1, 2], sig));
    let add = Kernel::new(Shape::F32x4, 2);
    add.output = add.push(Step::Float(FloatOp::Add, 0, 1));
    f.output = f.push(Node::Map(add, [1, y]));
    for arch in ["x86_64", "aarch64", "riscv64"] {
        let m = open_target(arch, true)?;
        if m.function("blend", f).is_err() {
            raise "could not emit " + arch;
        }
    }
}
```

In C, declare `typedef float singles4 __attribute__((vector_size(16)));`.
The six lane types are distinct, so a module rejects a call whose lane
type differs from the declaration.

Armature follows the C ABI of each target.

| ABI | Argument | Result |
| --- | --- | --- |
| x86-64 System V, Intel macOS | The next of XMM0–7, in one sequence with F32 and F64 arguments. Then a stack slot aligned to 16 bytes. | XMM0 |
| AArch64 Linux (AAPCS64) | The next of V0–7, in one sequence with F32 and F64 arguments. Then a stack slot aligned to 16 bytes. | V0 |
| RV64 Linux (LP64D) | The same as `__int128`: the next two of a0–a7, even for floating lanes and without skipping a register. With one register left, the high half goes to the stack. Then a stack slot aligned to 16 bytes. | a0 and a1 |
| Apple Arm64 | The same as AAPCS64, but stacked scalars keep their natural size: an F32 after a stacked vector takes four bytes. | V0 |
| Windows x64 | A pointer to a private copy aligned to 16 bytes, made by the caller. The pointer takes the integer register or stack slot of the argument's position. | XMM0 |

- A stacked vector can leave a gap after an eight-byte argument. Later
  scalars do not fill it. An integer that follows a stacked vector on
  System V and AAPCS64 still takes a free integer register.
- On Windows x64, each argument of each call gets its own copy, even if two
  arguments are the same value. A callee can write to its copy, so the next
  call stores the value again. A generated function reads its vectors at
  entry and never writes to them.
- [Call plans](#calling-a-c-function-pointer-with-vectors) and
  [platform kernels](#selecting-the-platform-vector-abi) also work on every
  target, with a narrower set of scalar types.
- To add struct arguments, use the vector width as a scalar entry in a
  [record plan](calls.md#planning-fixed-pairs-as-single-values) or in
  `Argument::Scalar`. A struct that contains a vector returns
  `LayoutError::WideMember`.
- [Variadic calls](calls.md) reject vectors in the fixed part, the tail
  and the result.
- Exceptions can pass through these frames. To release handles when a call
  with a vector argument or result throws, attach
  [cleanup actions](modules.md#protect-a-call-that-takes-or-returns-a-vector)
  as for any other call.
- On RV64 a call plan declares its symbol with I128 in place of each
  vector. Do not mix a call plan and an ordinary signature for the same
  symbol in one module.
- Compile the C side for RV64 with `-march=rv64gc -mabi=lp64d`, as
  described [above](#passing-vectors-by-value).

Run `scripts/check-vector-abi.sh --cross` for the C round trips. They mix
vectors with every scalar type, I128, small structs and result buffers in
[57 signatures](../testing/vector_signature.coil), with and without unwind
tables. `scripts/export-vector-signatures.sh` writes the same signatures for
macOS and Windows, with I64 in place of I128 on Windows, which does not pass
it by value. It links the macOS objects to a Clang caller and runs them in an
emulator. `scripts/run-graph-fixtures.sh` links and runs all of them with
Clang on a Mac or Windows, or with MinGW under Wine.

## Inline operations in functions and graphs

Use `Node::Vector(kernel, addresses)` anywhere you can append an IR node,
including a [function](typed.md), [graph block](blocks.md) or
[SSA builder](blocks.md#function-wide-value-ids). Each address is an I64
value ID from the enclosing body. Put the destination first, then one
address for each input. IDs inside the kernel are local to the kernel.

This example multiplies two pairs of doubles in place and returns the
destination pointer. The first pointer is both destination and input.

```coil
use armature::a64::Aapcs;
use armature::ir::{FloatOp, Function, Node, Width, generate};
use armature::vector::{Kernel, Shape, Step};

fn main() {
    let k = Kernel::new(Shape::F64x2, 2);
    k.output = k.push(Step::Float(FloatOp::Mul, 0, 1));
    let w = Width::I64;
    let f = Function::new([w, w], w);
    f.output = f.push(Node::Vector(k, [0, 0, 1]));
    let bytes = generate(new Aapcs(), f)?;
}
```

The result is the destination address, unchanged. The write remains
observable even when the result ID is unused. A kernel reads its inputs
before writing its destination. A subsequent operation sees the updated
memory. No kernel symbol or runtime helper is required.

For complete loops with scalar tails, see
[automatic loop vectorization](#automatic-loop-vectorization).

Inline operations use automatic lowering. Their pointers can come from
registers or stack slots, so the standalone packed input limits above
do not apply. Packed intermediates stay within a single node.
On x86-64 and AArch64, scalar floating-point values and
records that share the SIMD bank limit each vector operation to
two scratch registers. Local storage and indirect result buffers alone
leave the full volatile bank available. So does a final `Node::Words`
that builds an I64Pair after the last kernel, as in an I128 return.
An incoming pair or an intermediate pair still reserves registers.
Armature expands each unsupported kernel to scalar IR and keeps other kernels packed
where possible. Expanding floating-point lanes can reduce the available
vector registers across the entire function, including earlier blocks.
Baseline RV64 expands all kernels. The V profile has a separate vector
register file.

Windows x64 inline kernels can use XMM0–5 when scalar code leaves
the bank available. For example,
[`inline_words`](../testing/platform_vectors.coil) takes a destination
and four input pointers. It reads all four vectors before writing the
result, even when the last input aliases the destination. The I32x4
products use XMM4 and XMM5 for scratch. The fifth pointer arrives on
the stack, so the kernel still follows the standard Win64 frame layout.

If the scalar allocator needs the floating-point bank, inline kernels
can use only XMM4 and XMM5. For example, the
[`inline_product` fixture](../testing/platform_vectors.coil) keeps an
F64 argument live across two I32x4 operations. Its two-input add uses
`PADDD`. The following multiply needs more registers and expands to four
scalar products. The scalar argument returns unchanged.

Enabling unwind tables on Linux or macOS also retains the full volatile
SIMD bank for integer-only bodies. A frame pointer alone places no
restriction on the SIMD registers.

For example, `mul_then_add` and `mul_then_add_blocks` in
[examples/vector.coil](../examples/vector.coil) multiply two pairs of
64-bit integers into the destination, then add the second input in place.
On Linux, SSE2, NEON and RISC-V V pack both operations. If the destination is the second
input, the add reads the product twice. Use a distinct destination when
you need the original second input.

The same example exports `double dot_pairs(const double *x, const double *y,
uint64_t pairs)`. It multiplies two doubles per iteration, writes them
to a reusable 16-byte local and adds the products in order to a scalar
accumulator. Each input must contain `2 * pairs` doubles. Passing zero
pairs returns positive zero without reading either input. The packed
multiply preserves the separate rounding of each product and addition.

## Automatic loop vectorization

For loops with an index, bounds checks, narrow elements or several
results, see [counted loops](counted-loops.md). This section describes an
earlier pass for one fixed form, whose guard is smaller.

Use `armature::vector_loops::vectorize_loops` to optimize a counted
forward loop over one or more arrays. The pass generates a one-time
overlap check, a loop over 16-byte groups and a scalar path for the
remainder. It does not need pointer alias annotations. Run it before
block layout, for example with the following pipeline.

```coil
use armature::graph::{Graph, transform_graph_many};
use armature::ir::Error;
use armature::loops::reorder;
use armature::vector_loops::vectorize_loops;

fn prepare(Graph g) -> Result<Graph, Error> {
    return transform_graph_many(g, [vectorize_loops, reorder]);
}

fn main() {}
```

See `array_loop`, `update_loop` and `mix_loop` in
[examples/vector.coil](../examples/vector.coil) for the scalar input
graphs. They generate these C functions.

```c
uint32_t *array_add(uint32_t *dst, const uint32_t *a, const uint32_t *b, uint64_t n);
double *array_delta(double *dst, const double *a, const double *b, uint64_t n);
double *array_update(double *dst, const double *src, uint64_t n);
uint32_t *array_mix(uint32_t *dst, const uint32_t *a, const uint32_t *b,
                    const uint32_t *c, uint64_t n);
```

Pass a count of **elements**. Each function returns the advanced pointer
`dst + n`.

| Function | Per-element calculation |
| --- | --- |
| `array_add` | Wrapping sum of `a[i]` and `b[i]` |
| `array_delta` | `a[i] - b[i]` |
| `array_update` | Compute `d = dst[i] - src[i]`, then store `d * d + dst[i]` with separate rounding for multiplication and addition |
| `array_mix` | `(a[i] + b[i]) ^ c[i]` with wrapping addition |

A zero count touches no array memory. Each buffer must
otherwise cover at least `n` naturally aligned elements. Use ordinary
memory and the default floating-point environment.

Overlapping arrays behave like the original scalar loop, which reads
the inputs and then writes one result, in increasing index order.
If `dst` starts one element after `a`, iteration 1 must read the
value written by iteration 0. The guard keeps the whole loop scalar
when the destination starts 1 to 15 bytes ahead of any input.
Exact aliasing, writes behind an input, and forward distances of at
least 16 bytes are safe within a group. Later groups still observe all
previous writes. There is no temporary array or read past the last
element.

### Recognized loop form

- Use two blocks with the same I64 parameters in any order. Give each
  advancing pointer one parameter, plus one unsigned remaining count.
  For an in-place operation use the same parameter to load and store.
- In the header define an I64 zero followed by an `Eq` or `Ne` comparison
  against the count. Branch to the body for a nonzero count, passing
  the parameters unchanged. The other edge exits the loop.
- Load each input once and store one output. Use `Load` and `Store` or
  their zero-offset `At` forms. All elements must have one common type
  from I32, I64, F32 and F64.
- Combine the loaded IDs using [supported binary operations](#automatic-straight-line-vectorization).
  An ID may be used more than once. Loads can occur between operations.
  Every load and arithmetic step must contribute to the store.
- Define an I64 byte stride of 4 or 8 and an I64 one. Add the stride
  to each pointer once, subtract one from the count, then jump back
  with the updated values in the original order. Put the constant
  on the right of each arithmetic operation.

Additional instructions, calls, checks, reductions, unequal strides and
other loop forms stay unchanged. This optional pass trades a larger
function and an entry check for fewer loop iterations. For short arrays
or targets that scalarize the kernel, measure both versions before
enabling it.

### Preserve loop source positions

For [source-mapped graphs](pipeline.md#preserve-source-positions-through-optimization),
run `vectorize_loops_tracked` before `reorder_tracked`. The entry checks
use the loop comparison's position. The packed kernel uses the first
scalar load's position. Pointer advances and the count decrement keep
their individual positions, even if the scalar loop computes them in
a different order. The scalar remainder keeps the original body positions
and repeats the header test at the end of each iteration.

A target policy can use `vectorize_loops_if_tracked(g, select, places)`
in a custom tracked pass. Forward the supplied `Option<Places>` unchanged.
Rejecting a candidate leaves its source rows intact. The same pipeline
can also [track integer reductions](vector-reductions.md#debug-a-vectorized-reduction).

### Selecting loops by target

`vectorize_loops_if(g, select)` calls a `Kernel -> bool` policy once for
each legal loop. The proposed kernel exposes the number of inputs and
the entire sequence of steps, so your policy can take register pressure
and instruction support into account. Return false to keep the scalar loop.
For instance, this policy only allows four-lane I32 kernels. A frontend
can instead use its target's instruction support or code size budget.
The default `vectorize_loops` accepts all recognized loops.

```coil
use armature::graph::{Graph, transform_graph};
use armature::ir::Error;
use armature::vector::{Kernel, Shape};
use armature::vector_loops::vectorize_loops_if;

fn prefer_words(Kernel k) -> bool {
    return k.shape == Shape::I32x4;
}

fn select_loops(Graph g) -> Graph {
    return vectorize_loops_if(g, prefer_words);
}

fn prepare(Graph g) -> Result<Graph, Error> {
    return transform_graph(g, select_loops);
}

fn main() {}
```

See [guarded array loop measurements](design.md#guarded-array-loops)
for code sizes and a reproducible benchmark.

## Optimization and new targets

`vector::transform(k, pass)?` accepts a `Kernel -> Kernel` rewrite.
It verifies both versions and rejects changes to the shape or input
count. `vector::scalarize(k)?` produces an ordinary `Function` for scalar
passes or another backend. Narrow lanes use I32 intermediates. Each
supported operation preserves the required low bits until the final store.

Implement `vector::VectorBackend` to consume the vector expression directly.
`generate` verifies every step and calls `emit_vector(backend, k, last)`
with a last-use table indexed by value ID. Dead values have entry −1.
The output stays live through the store at ID `k.inputs + k.steps.len()`.
Return relocation-free machine code and document the calling convention
for your backend. The default `Linux` backend uses the pointer signature.
See [tests/vector.coil](../tests/vector.coil) for a minimal test backend.

For a backend that consumes ordinary IR, use
`armature::vector_lower::expand_function(f)?` or `expand_graph(g)?` to
replace inline kernels with ordinary loads, operations and stores.
Verify the result again to rebuild type information before allocation.
This is also the portable route for the integer-only `GraphCompiler`
when the expanded graph uses only integers.

For a target with partial SIMD support, pass **verified** IR to
`armature::vector_lower::lower_function(f, packing, shared_fp)?` or
`lower_graph(g, packing, shared_fp)?`. A `None` result lets you keep the
original body and its type information. For `Some(body)`, verify the new
body before allocating registers. Unchanged blocks can be shared with the
input. Treat both bodies as immutable.

Use `armature::vector_packed::Packing::Custom(supports)` for a new target.
The callback `supports(readonly Kernel k, bool shared_fp) -> bool` returns true
when the emitter can handle the complete kernel with the available
registers. Set `shared_fp` if the surrounding code already requires scalar
floating-point allocation. The callback may run again with `shared_fp`
set to true after a floating-point fallback. Keep it deterministic and
allow only the same or fewer kernels in that mode. A target with independent
vector registers can ignore the flag, as in
[the RISC-V implementation](../src/armature/rvv.coil).
