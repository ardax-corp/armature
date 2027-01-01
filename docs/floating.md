# Scalar floating point

Use `Width::F32` for C `float` and `Width::F64` for C `double`. The built-in
targets compile [functions](typed.md) and [graphs](blocks.md#floating-point-branches) that return one
scalar value or a [supported struct](calls.md#floating-point-structs). A function may take a mixture of scalar parameters
and use I64 pointer parameters to read and write memory.

## Generate a function

This example computes `double scale(double x, double factor, double bias)`.
Save it as `scale.coil` and run `coil --root src --root ../coil-stdlib/src scale.coil`
from the checkout. It builds an object in memory.

```coil
use armature::Target;
use armature::elf::typed_object;
use armature::ir::{FloatOp, Function, Node, Width};

fn main() {
    let d = Width::F64;
    let f = Function::new([d, d, d], d);
    let scaled = f.push(Node::Float(FloatOp::Mul, 0, 1));
    f.output = f.push(Node::Float(FloatOp::Add, scaled, 2));
    let object = typed_object(Target::Aapcs64, "scale", f)?;
}
```

For a complete object writer, [examples/floating.coil](../examples/floating.coil)
exports nineteen functions. Compile it for the host and run the C checks with

```sh
arch=$(uname -m)
coil --fold-calls off --root src --root ../coil-stdlib/src examples/floating.coil -- "$arch" > floating.o
cc -std=c11 -O2 -DNATIVE_TEST tests/floating.c floating.o -o floating
./floating
```

Use `x86_64`, `aarch64` or `riscv64` in place of `"$arch"` to cross-compile.
For other targets, use the cross-link and emulation checks described below.

## Operations

- `Node::Float(op, left, right)` accepts `FloatOp::Add`, `Sub`, `Mul` and
  `Div`. Both operands and the result have the same type. Each node emits
  a separate scalar operation, so the example rounds the product before
  adding the bias. No reassociation or multiply-add contraction occurs.
- `Node::Unary(Unary::FloatNeg, x)` flips the sign bit.
  `Node::Unary(Unary::FloatAbs, x)` clears it. Both preserve the remaining
  bits, even for signaling NaNs. Negating positive zero gives negative zero.
- `Node::Unary(Unary::Sqrt, x)` computes the square root at the input
  precision using the caller's rounding mode. The square root of negative
  zero is negative zero. Negative nonzero inputs produce NaN with exceptions
  masked. Import `Unary` from `armature::ir`. See `root_and_signs` in the
  [object writer](../examples/floating.coil) for all three operations.
- `Node::Convert(Conversion::Promote, x)` widens F32 to F64. Every finite
  F32 is exactly representable. `Node::Convert(Conversion::Demote, x)` rounds
  F64 to F32 using the caller's rounding mode. Widening the result again
  cannot recover discarded bits. Import `Conversion` from `armature::ir`.
  To add F32 and F64, promote the F32 operand before the addition. Demote
  the sum only if the caller needs F32.
- `Node::Const(width, bits)` uses the low 32 or 64 bits as an IEEE 754
  encoding. For example, `Node::Const(Width::F32, 0x3f800000)` is 1.0,
  `Node::Const(Width::F32, 0x80000000)` is negative zero and
  `Node::Const(Width::F64, 0x4000000000000000)` is 2.0. Passing the integer
  1 produces the smallest positive subnormal of the requested type.
- Use `Load`, `LoadAt`, `Store` and `StoreAt` with an I64 address.
  F32 occupies four bytes and F64 occupies eight. A store returns the
  original value. Follow the [memory rules](memory.md#access-rules).
- The caller supplies the floating-point environment. Generated code rounds in
  the caller's mode and leaves it unchanged. [Random graphs](differential.md#mixed-types-traps-and-rounding)
  cover nearest, toward zero, down and up on all three targets.
  Other tests use rounding to nearest, ties to even. All of them assume
  gradual underflow and masked exceptions.
  Arithmetic follows target NaN propagation rules. Loading, copying and
  storing preserve the bits of a valid input. Unused arithmetic may be
  removed, so do not depend on observing exception flags from dead results.

### What a pass may change

The rounding mode is unknown at compile time and the input may be any bit
pattern. The existing passes stay within these limits, and a new one must too.

- Folding is safe for sign changes and bit casts of constants because they
  do not round. Fold arithmetic, a square root, a demotion or an integer
  conversion only if its result is exact in every rounding mode. An exact
  sum of zero does not qualify, because its sign depends on the mode.
- Do not reassociate, distribute or contract operations. Vectorize
  independent lanes only. A floating-point reduction needs its original order.
- Do not replace `x + 0.0` or `x * 1.0` with `x`, or `x - x` with zero, unless
  NaNs and signed zeros are excluded. `x == x` is false for a NaN.

Relaxing a rule needs an explicit request in the IR, per node or function.
Include that request in the [cache key](cache.md) and teach it to the matrix
interpreter before any pass uses it.

The verifier rejects implicit precision changes and integer operations on floats.
Use [mixed scalar calls](calls.md#mixed-scalar-calls) to call C functions
by symbol or pointer. For loops and conditionals, carry floats as
[block parameters](blocks.md#floating-point-branches). The experimental
[Coil adapter](coil.md#compile-a-floating-point-loop) imports a subset
of scalar F64 instructions. Use the typed API directly for F32.

## Converting integers to floats

Use `Conversion::ToF32` or `Conversion::ToF64` with `Extension::Signed` or
`Extension::Unsigned` from `armature::ir`. Both accept I32, I64 and I128. The
signedness tells Armature how to interpret the input bits. For example,
the I32 value `0xffffffff` becomes −1.0 or 4294967295.0 in F64.

```coil
use armature::ir::{Conversion, Extension, Function, Node, Width, verify};

fn main() {
    let f = Function::new([Width::I64], Width::F32);
    f.output = f.push(Node::Convert(Conversion::ToF32(Extension::Unsigned), 0));
    let _ = verify(f)?;
}
```

Choose the final precision directly. With round-to-nearest, converting
2⁶³ + 2³⁹ + 1 directly to F32 rounds up. Converting through F64 loses
the last bit, producing an exact halfway case that rounds down to 2⁶³.
The `unsigned_singles` example exercises both cases under register pressure.
To convert a Bool, use `Conversion::BoolToI32` first.

For I128, use the same operations on a single ID. This example builds
`float unsigned_single(uint64_t low, uint64_t high)` with a scalar
interface that also works on Win64 when using that target's backend.

```coil
use armature::ir::{Conversion, Extension, Function, Node, Width, generate};
use armature::x64::SystemV;

fn main() {
    let f = Function::new([Width::I64, Width::I64], Width::F32);
    let value = f.push(Node::Join(0, 1));
    f.output = f.push(Node::Convert(Conversion::ToF32(Extension::Unsigned), value));
    let code = generate(new SystemV(), f)?;
}
```

With round-to-nearest, ties-to-even, `high = 2^36 + 2^12` and `low = 0`
give exactly 2¹⁰⁰ as the rounded F32 result. Set `low = 1` and the result
is the next larger F32. Converting the high and low words separately
would lose that distinction. The [wide conversion](design.md#rounding-i128-to-floating-point)
handles both cases without an external helper. The largest unsigned I128
rounds to positive infinity in F32 and to 2¹²⁸ in F64.

## Converting floats to integers

Use `Conversion::SaturateI32`, `SaturateI64` or `SaturateI128` with either
F32 or F64 input. Choose `Extension::Signed` for the two’s complement
range or `Extension::Unsigned` for the nonnegative range. The result is
an I32, I64 or I128 bit pattern. Select signed or unsigned operations separately
when comparing or dividing the result.

The conversion truncates toward zero regardless of the rounding mode.
It clamps overflow and infinities to the nearest endpoint and maps NaN
to zero. As with arithmetic, keep hardware floating-point exceptions
masked. Exception flags may vary across targets.

| Input | Signed I32 | Unsigned I32 |
|---|---:|---:|
| −3.75 | −3 | 0 |
| 4.5 | 4 | 4 |
| +∞ | 2147483647 | 4294967295 |
| −∞ | −2147483648 | 0 |
| NaN | 0 | 0 |

For a 128-bit result, use a single value ID. For example, this function
returns the upper 64 bits of a saturated unsigned integer. It returns
zero for negative inputs, one for 2⁶⁴ and all ones for 2¹²⁸.
The [wide expansion](design.md#saturating-floating-point-to-i128) works
on every target, including those without a native I128 calling convention.

```coil
use armature::ir::{Conversion, Extension, Function, Node, Width, verify};

fn main() {
    let f = Function::new([Width::F64], Width::I64);
    let x = f.push(Node::Convert(Conversion::SaturateI128(Extension::Unsigned), 0));
    f.output = f.push(Node::Word(x, 1));
    let _ = verify(f)?;
}
```

This function implements the numeric behavior of Coil’s `float as int`.

```coil
use armature::ir::{Conversion, Extension, Function, Node, Width, verify};

fn main() {
    let f = Function::new([Width::F64], Width::I64);
    f.output = f.push(Node::Convert(Conversion::SaturateI64(Extension::Signed), 0));
    let _ = verify(f)?;
}
```

See `clamp_doubles` in the [object writer](../examples/floating.coil) for
both signed and unsigned conversions of the same inputs.

## Reading and writing raw bits

Use `Node::Convert(Conversion::Bitcast, value)` to switch between I32 and
F32 or between I64 and F64. The input type determines the result. Every
bit survives, including the sign of zero and the payload and quiet bit of
a NaN. For example, bitcasting I32 `0x3f800000` yields F32 `1.0`.
A Bool input produces `Error::InvalidConversion`.

For a custom bit mask, first reinterpret the input as an integer.
This example uses the sign mask to demonstrate how `Unary::FloatNeg`
behaves. The [object writer](../examples/floating.coil) applies the same
operation to an array of 32 doubles in place.

```coil
use armature::ir::{Binary, Conversion, Function, Node, Width};

fn main() {
    let f = Function::new([Width::F64], Width::F64);
    let bits = f.push(Node::Convert(Conversion::Bitcast, 0));
    let sign = f.push(Node::Const(Width::I64, 1 << 63));
    let flipped = f.push(Node::Apply(Binary::Xor, bits, sign));
    f.output = f.push(Node::Convert(Conversion::Bitcast, flipped));
}
```

## Comparisons

Use `Node::CompareFloat(predicate, left, right)` with two F32 or two F64
values. It returns [Bool](typed.md#booleans). Positive and negative zero
compare equal. Infinities follow numeric order. A pair is unordered when
either operand is NaN, even when both IDs refer to the same value.

| Predicate | True for ordered inputs when | Either input is NaN |
| --- | --- | --- |
| `FloatCmp::Eq` | left equals right | false |
| `FloatCmp::Ne` | left differs from right | true |
| `FloatCmp::Lt`, `Le` | left is less than, or less than or equal to, right respectively | false |
| `FloatCmp::Gt`, `Ge` | left is greater than, or greater than or equal to, right respectively | false |
| `FloatCmp::Ordered` | always | false |
| `FloatCmp::Unordered` | never | true |

For example, the following implements `uint32_t in_range(double x,
double lo, double hi)`. An unordered comparison makes the result false.

```coil
use armature::ir::{Binary, FloatCmp, Function, Node, Width, generate};
use armature::x64::SystemV;

fn main() {
    let d = Width::F64;
    let f = Function::new([d, d, d], Width::Bool);
    let above = f.push(Node::CompareFloat(FloatCmp::Ge, 0, 1));
    let below = f.push(Node::CompareFloat(FloatCmp::Le, 0, 2));
    f.output = f.push(Node::Apply(Binary::And, above, below));
    let bytes = generate(new SystemV(), f)?;
}
```

To test for NaN, use `FloatCmp::Unordered` with the same operand twice.
For ordered inequality, combine `Ordered` and `Ne` with `Binary::And`.
Negating `Lt` with `Unary::Not` also accepts unordered inputs, while
`Ge` rejects them. Optimizers must preserve that distinction.

A function can interleave integer and floating-point instructions and
return either kind of value. The `count_below` example writes a boolean
byte for each of 32 comparisons, converts each flag to I32 and then
zero-extends it to I64 for an integer sum.

## Register and stack conventions

For both incoming and outgoing calls, the first eight floating parameters share one sequence across F32 and F64.
Integer and pointer parameters advance a separate sequence. Declaration
order determines which values overflow. All stack arguments occupy eight-byte
slots. The limit is 256 total parameters and 96 KiB of local spills.

| Linux target | Required instructions for floats | Floating arguments | Floating result | After eight floats |
| --- | --- | --- | --- | --- |
| x86-64 System V | SSE2 | XMM0–7 | XMM0 | Stack |
| AArch64 AAPCS64 | Scalar FP | V0–7 | V0 | Stack |
| RV64 LP64D | F and D | fa0–7 | fa0 | Remaining a0–7, then stack |

On x86-64, a scalar occupies its own XMM register. Armature uses
`MOVAPS` for F32 and F64 register copies so the next operation can
start without waiting for the destination's previous upper lanes.
Only the low scalar bits carry the value. Loads and stores still use
`MOVSS` or `MOVSD` and access exactly four or eight bytes. No additional
alignment is required. See [issue #45](https://github.com/ardax-corp/armature/issues/45)
for the division loop that motivated this change.

Legacy SSE conversions and square roots preserve the upper lanes of
the destination. If the previous iteration left a division result there,
the processor may wait for that result even when the new inputs are
independent. Armature emits `XORPS dst, dst` before integer-to-float
conversions, and before precision changes and square roots when the XMM
registers differ. In-place operations keep their source intact. Each
clear costs three bytes, or four for XMM8–15. The emitter omits a
redundant one-byte REX prefix when the conversion or square root uses
only low registers and does not need a 64-bit integer operand.

To measure the effect on an x86-64 Linux host, compile the
[dependency benchmark](../benchmarks/xmm_dependencies.c) with GCC or Clang.

```sh
cc -std=c11 -O2 benchmarks/xmm_dependencies.c -o xmm-dependencies
./xmm-dependencies
```

Each row times an instruction followed by `DIVSD` on the same destination,
with independent inputs across iterations. The benchmark checks the
result and reports the best of seven runs in nanoseconds per iteration.
These are isolated instruction timings. Application gains depend on
register allocation, processor model and the surrounding instructions.

On RV64, single-precision register inputs follow the LP64D NaN-boxing
rule. Bits 63 through 32 of a floating register holding F32 must be ones.
The backend also handles F32 bits arriving in integer registers or memory.
Target selection is explicit and independent of the host.

To check the boundary against a real C compiler, run `scripts/test.sh --cross`
then `scripts/check-link.sh`. The [C caller](../tests/floating.c) mixes
20 arguments, checks signed zeros, infinities, NaNs, subnormals, halfway rounding and overflow,
and exercises register pressure with 32 integers and 32 floats live
across two calls. The `reverse_delta` wrapper swaps the two floating-point
argument registers before a named call. `invoke_mixed` also tests repeated
arguments, a discarded result and integer and floating return values.

The `bounded_delta` graph calls another function in a loop and stops on
unordered inputs. The `rotate_arrays` graph moves 32 integers and 32 floats
simultaneously. The emulator checks 0 through 33 rotations per target with
seeded values, signed zero, subnormals and both kinds of NaN.

After the linked C tests, [the emulator](../tests/linked.py) runs
`call_pressure` on 64 seeded arrays per target. In a separate emulator
instance, both callbacks overwrite all volatile scalar registers before
returning. This checks live values, stack alignment, spilled call arguments
and results, and the low 64 bits of callee-saved floating registers.

For raw arithmetic checks, install the [test dependencies](differential.md)
and run `scripts/check-encodings.sh`. The [floating-point runner](../testing/floating_check.py)
executes 63,088 scalar cases per target, including 19,200 comparisons, 4,800 bitcasts,
9,720 integer-to-float conversions, 10,144 float-to-integer conversions
and 7,224 unary operations. A further 11,564 cases per target check
signed and unsigned I128 conversions at both precisions, including
the neighbors of ties and overflow. Another 22,720 check saturation to
I128 across every exponent, both signs and the adjacent bit patterns
at the integer boundaries. The runner tests both operand orders using signed
zeros, infinities, NaNs, subnormals, maximum finite values and seeded random
bit patterns. It compares all result bits at the requested precision except
for NaNs produced by arithmetic or precision conversion, where any NaN is accepted.
Bitcasts and sign operations require an exact match even for NaNs. Tests use Python binary64
arithmetic and round F32 results to binary32. For integer inputs the
reference rounds using integer division and remainders at the requested
precision.

Unicorn 2.1.4 clears the upper word of RV64 floating-point registers after
single-precision arithmetic, even for an isolated FADD.S. The runner checks
the low 32 bits and independently disassembles the RISC-V instructions to
verify precision. Checking NaN boxing of the high word requires a conforming
emulator or hardware.

With `qemu-riscv64` on PATH, `scripts/check-link.sh` additionally runs the
linked C suite and [an assembly caller](../tests/boxing.S) under QEMU.
The caller reads all 64 bits of fa0 after F32 division, F64 demotion and
a NaN constant return. Exit statuses 201, 202 and 203 respectively identify
a bit mismatch. Lower positive statuses identify a failed C source line.
To repeat this check on RV64 Linux hardware, copy the static executable
`target/riscv64-boxing` from that run and execute it directly.
