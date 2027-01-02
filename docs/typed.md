# Typed integer and boolean functions

Use this API for straight-line functions, reusable intermediate values,
multiple arguments and custom targets. Use [typed blocks](blocks.md) to add branches and loops. The [postfix API](../README.md#postfix-api)
also supports structured control flow. Typed functions and blocks
support [struct results](calls.md#two-word-integer-results) in addition
to scalar results.

See [scalar floating point](floating.md) for F32 and F64 functions,
including the bit representation of constants and supported signatures.

Use [vector values](vectors.md#vector-values) for 16-byte snapshots,
typed kernel inputs and results, and values carried across blocks.

## Build a function

This program compiles `uint32_t square_sum(uint32_t x, uint32_t y)` to
raw x86-64 bytes and an AArch64 object. Save it as `demo.coil` in the
checkout and run `coil --root ../coil-stdlib/src demo.coil`. It keeps
both buffers in memory. For a CLI that writes a binary object to standard
output see [examples/typed.coil](../examples/typed.coil).

```coil
use armature::Target;
use armature::ir::{Function, Width, Node, Binary, generate, transform};
use armature::x64::SystemV;
use armature::elf::typed_object;
use armature::passes::remove_unused;

fn main() {
    let w = Width::I32;
    let f = Function::new([w, w], w);
    let sum = f.push(Node::Apply(Binary::Add, 0, 1));
    let square = f.push(Node::Apply(Binary::Mul, sum, sum));
    f.output = square;
    let g = transform(f, remove_unused)?;
    let raw = generate(new SystemV(), g)?;
    let obj = typed_object(Target::Aapcs64, "square_sum", g)?;
}
```

The first argument to `Function::new` is a vector of parameter widths.
Use `Vec::new()` for no parameters. The second argument is the result
width. Parameters have IDs starting at zero. Each `push` returns the next
ID. Set `output` to any parameter or computed value. The function initially
has no output. Keep IDs local to one function and rebuild them after edits
that change definition order.

| Expression | Result |
| --- | --- |
| `Node::Const(w, n)` | Low 32 or 64 bits for I32/I64, sign extension for [I128](#128-bit-integers), zero or one for [Bool](#booleans) |
| `Node::Unary(op, value)` | [Reverse bytes or count bits](#byte-swaps-and-bit-counts) or negate a [Bool](#booleans) |
| `Node::Select(cond, yes, no)` | [Choose one of two existing scalar values](#conditional-selection) |
| `Node::Apply(op, a, b)` | Apply `op` to earlier value IDs `a` and `b`, in that order |
| `Node::Load(w, address)` | Read a [memory value](memory.md) at an I64 address |
| `Node::Store(address, value)` | Write and return the supplied value |
| `Node::LoadNarrow(size, ext, w, address)` | Read and extend a [byte or halfword](memory.md#bytes-and-halfwords) |
| `Node::StoreNarrow(size, address, value)` | Write the low byte or halfword and return the full input |
| `Node::LoadAt(w, p, off)`, `Node::StoreAt(p, off, v)` | Access a [fixed byte offset](memory.md#constant-byte-offsets) from p |
| `Node::LoadNarrowAt(size, ext, w, p, off)`, `Node::StoreNarrowAt(size, p, off, v)` | Access a byte or halfword at a fixed offset |
| `Node::Address(name)` | Get a [global or function address](modules.md#take-the-address-of-a-symbol) as I64 |
| `Node::Direct(name, args, result)` | Call a [linker symbol](calls.md#calling-by-name) with integer arguments |
| `Node::Indirect(pointer, args, prototype)` | Invoke a [typed C callback](calls.md#calling-through-a-function-pointer) with checked argument types |
| `Node::Call(pointer, args, result)` | Invoke a [C function pointer](calls.md) with the supplied argument IDs |
| `Node::Convert(kind, value)` | Convert between integer widths or between integers and Bool |
| `Binary::Add`, `Sub`, `Mul` | Wrap at the operand width |
| [`Binary::MulHighS`, `MulHighU`](#high-half-multiplication) | Upper half of the full product |
| `Binary::And`, `Or`, `Xor` | Bitwise operations at the operand width |
| `Binary::AndNot` | `x & ~y` for I32 and I64 |
| `Binary::MinS`, `MinU`, `MaxS`, `MaxU` | Signed or unsigned minimum and maximum of I32 or I64 |
| [Division and remainder](#division-and-remainder) | Same width as both operands |
| [Shifts and rotations](#shifts-and-rotations) | Same width as both operands |
| [Integer comparisons](#integer-comparisons) | I32 zero or one |

Pass the literal directly to `Node::Const`. All three targets choose compact
encodings automatically. For example, `Node::Const(Width::I64, -1)` sets
all 64 bits, while `Node::Const(Width::I64, 0xffffffff)` sets only the
low 32 bits. Both literals produce the same I32 value.

Both operands of a binary operation must have the same width.
`Conversion::Truncate` keeps the low 32 bits of I64 or I128.
`Conversion::SignExtend` and `Conversion::ZeroExtend` widen I32 to I64
using the sign bit or zeros. Import `Conversion` from `armature::ir`.
`Conversion::Spill` and `Conversion::Reload` return their input unchanged.
The allocator inserts them to [move values](design.md#split-live-ranges)
between registers and the stack.
The IR defines the low 32 bits of an I32 result. RV64 additionally requires
sign extension through bit 63 at the ABI boundary. Match the parameter and result
widths in the calling language.

| Backend for `generate` | Object target | Register arguments |
| --- | --- | --- |
| `armature::x64::SystemV` | `Target::SystemV64` | First 6, RDI RSI RDX RCX R8 R9 |
| `armature::a64::Aapcs` | `Target::Aapcs64` | First 8, X0 through X7 |
| [`armature::rv64::Lp64d`](riscv64.md) | `linux_elf("riscv64")?` with `typed_for` | First 8, a0 through a7 |

All three targets accept up to 256 [scalar slots](calls.md#abi-contract). Declare the full signature in
order. The backend loads any additional parameters from the [caller’s stack](calls.md)
and skips unused ones. Parameter IDs work the same way in either location.

## Conditional selection

Use `Node::Select(cond, yes, no)` when both alternatives are already
available. A true Bool or a nonzero I32 selects `yes`. Zero selects
`no`. For an I64 or I128 condition, first use
`Node::Convert(Conversion::ToBool, id)` to test the full value.

The two alternatives must have the same width. Choose Bool, I32, I64
(including pointers), I128, F32 or F64. The result retains the selected
value's exact bits, including the sign of zero and NaN payloads. This
example compiles a signed minimum for two I64 values.

```coil
use armature::ir::{Binary, Function, Node, Width, generate};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let less = f.push(Node::Apply(Binary::LtS, 0, 1));
    f.output = f.push(Node::Select(less, 0, 1));
    let bytes = generate(new SystemV(), f)?;
}
```

**Both alternatives are evaluated.** To skip a call, a potentially
invalid load or a division by zero, use a [branch](blocks.md). Selecting
between two valid pointer values and loading through the selected
pointer is a way to issue just one load.

The scalar passes can fold constant choices, reuse identical selections
and remove dead values. On x86-64 the integer emitter can feed flags
from an adjacent single-use comparison directly to `CMOVcc` in a
straight-line integer function. AArch64 uses `CSEL` and `FCSEL`.
Baseline RV64 uses local branches. I128 selection chooses both
64-bit halves with the same condition. Instruction sequences can vary
with the target and available registers.

## Booleans

Use `Width::Bool` for a logical value. Construct constants with
`Node::Const(Width::Bool, 0)` or `Node::Const(Width::Bool, 1)`.
The verifier rejects other boolean literals. Block parameters and
function results must match their declared types exactly.

| Operation | Input | Result |
| --- | --- | --- |
| `Node::Convert(Conversion::ToBool, x)` | I32, I64 or I128 | Bool, true for any nonzero value |
| `Node::Convert(Conversion::BoolToI32, x)` | Bool | I32 zero or one |
| `Node::Unary(Unary::Not, x)` | Bool | Bool, logical negation |
| `Node::Apply(Binary::And, x, y)`, `Or`, `Xor` | Two Bool values | Bool, both operands evaluated |
| `Node::Apply(Binary::Eq, x, y)`, `Ne` | Two Bool values | I32 zero or one |

For short-circuit evaluation put the second operation in a separate
[block](blocks.md) and branch on the first. Both Bool and I32 can be
branch conditions. Integer comparisons still produce I32. Use `ToBool`
to pass one into a Bool parameter. When the input comes directly from an
integer comparison or `BoolToI32` in the same block, all three native
targets reuse its zero-or-one value. Other integers still require a
nonzero test. To widen a Bool to I64, first convert it to I32 and then
use `ZeroExtend`.

The following function sets a byte to one when its previous value was
zero and to zero otherwise. Its C signature is
`uint32_t toggle(uint8_t *p)`.

```coil
use armature::ir::{Function, Node, Unary, Width, generate};
use armature::x64::SystemV;

fn main() {
    let f = Function::new([Width::I64], Width::Bool);
    let old = f.push(Node::Load(Width::Bool, 0));
    let next = f.push(Node::Unary(Unary::Not, old));
    f.output = f.push(Node::Store(0, next));
    let code = generate(new SystemV(), f)?;
}
```

[Memory](memory.md#access-rules) uses one byte. All three native targets
support C `_Bool` at [function and call boundaries](calls.md#abi-contract).
The example can also be declared as `_Bool toggle(uint8_t *p)`.
Existing `uint32_t` signatures remain valid for values of zero or one.

## Byte swaps and bit counts

Use `Node::Unary(op, value)` in a function, block or procedure. The result
has the input width, including for counts. An I32 input ignores the upper
32 bits of the physical register.

| Operation | Meaning | I32 input `0x00120000` | Zero input |
| --- | --- | ---: | --- |
| `Unary::ByteSwap` | Reverse the order of bytes within the integer | `0x00001200` | 0 |
| `Unary::Clz` | Count leading zero bits | 11 | 32, 64 or 128 |
| `Unary::Ctz` | Count trailing zero bits | 17 | 32, 64 or 128 |
| `Unary::PopCount` | Count set bits | 2 | 0 |

For example, the number of bits needed to represent an unsigned I64
value is 64 minus its leading zero count. This returns 0 for zero.

```coil
use armature::ir::{Binary, Function, Node, Unary, Width, generate};
use armature::rv64::Lp64d;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let zeros = f.push(Node::Unary(Unary::Clz, 0));
    let bits = f.push(Node::Const(w, 64));
    f.output = f.push(Node::Apply(Binary::Sub, bits, zeros));
    let code = generate(new Lp64d(), f)?;
}
```

The x86-64 backend uses BSWAP, bit scans with explicit handling of zero,
and a scalar population count. It requires no POPCNT, LZCNT or BMI1
extension. AArch64 uses REV, CLZ and RBIT. Its population count requires
Advanced SIMD and uses caller-saved V16. RV64IM uses shifts and masks
for byte swaps and bounded loops for counts, with no Zbb requirement.
The loops can run up to the input width in iterations. Execution time
can depend on the input. Temporary saves can use up to 16 extra stack
bytes on x86-64 and RV64, restored before writing a spilled result.

## Checked arithmetic

Use `armature::checked::checked_arithmetic(sink, width, sign, kind, x, y)`
with a Function, Block or SSA Builder. Both inputs must have the specified
I32, I64 or I128 width. Choose `Arithmetic::Add`, `Arithmetic::Sub` or
`Arithmetic::Mul` and either `Extension::Signed` or `Extension::Unsigned`.

The two returned IDs name the wrapped result and an I32 flag. The flag
is one exactly when the mathematical result is outside the chosen range.
For example, adding one to 0xffffffff at I32 produces zero with unsigned
overflow. Signed addition sees −1 plus one and clears the flag.

For a signed I32 or I64 check, finish the block with
`Exit::Branch(flag, on_overflow, on_success)` immediately after
`checked_arithmetic`. Either edge can pass the wrapped result and the
original inputs to its successor. The built-in targets recognize this
sequence and combine arithmetic with the branch when registers permit.
If you also need the flag as a value, pass it on an edge as usual.
Armature then keeps the explicit check. You choose how to handle failure,
including whether to branch to a trap block. Loops over arrays with such
checks can run packed, see [counted](counted-loops.md#check-totals-and-indices-for-overflow)
and [search loops](search-loops.md#check-elements-for-overflow).

This function returns the byte count for an array of eight-byte elements,
or zero if the unsigned product overflows.

```coil
use armature::checked::{Arithmetic, checked_arithmetic};
use armature::ir::{Extension, Node, Width};
use armature::graph::{Block, Edge, Exit, Graph, generate_graph};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Block::new([w]);
    let eight = f.push(Node::Const(w, 8));
    let (bytes, overflow) = checked_arithmetic(f, w, Extension::Unsigned, Arithmetic::Mul, 0, eight);
    let zero = f.push(Node::Const(w, 0));
    f.exit = Exit::Branch(overflow, new Edge(1, [zero]), new Edge(1, [bytes]));
    let done = Block::new([w]);
    done.exit = Exit::Return(0);
    let code = generate_graph(new SystemV(), new Graph([f, done], w))?;
}
```

For diagnostics, branch on the flag to a [trap block](blocks.md#runtime-traps).
If you already emitted the wrapping operation, use
`overflow_bit(sink, width, sign, kind, x, y, low)` from the same module.
Pass its exact result as `low`. The verifier cannot check that relationship.
Both helpers emit ordinary IR, so optimization passes can inspect the checks.

## Integer comparisons

Use `Node::Apply(op, left, right)` with matching I32, I64 or I128 operands.
The predicate selects the signed interpretation. Equality compares the
bit patterns. Every comparison returns I32, including comparisons of I64
values. A true result is 1 and a false result is 0.

| Relation | Signed | Unsigned |
| --- | --- | --- |
| Equal | `Binary::Eq` | `Binary::Eq` |
| Unequal | `Binary::Ne` | `Binary::Ne` |
| Less than | `Binary::LtS` | `Binary::LtU` |
| Less than or equal | `Binary::LeS` | `Binary::LeU` |
| Greater than | `Binary::GtS` | `Binary::GtU` |
| Greater than or equal | `Binary::GeS` | `Binary::GeU` |

This example compiles `uint32_t in_range(int64_t x, int64_t lo, int64_t hi)`.
It tests the inclusive interval using two canonical I32 flags. Both
comparisons execute. Use [branches](blocks.md#comparison-branches) when
the second expression must only execute if the first succeeds.

```coil
use armature::ir::{Function, Width, Node, Binary, generate};
use armature::rv64::Lp64d;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w, w], Width::I32);
    let lower = f.push(Node::Apply(Binary::GeS, 0, 1));
    let upper = f.push(Node::Apply(Binary::LeS, 0, 2));
    f.output = f.push(Node::Apply(Binary::And, lower, upper));
    let bytes = generate(new Lp64d(), f)?;
}
```

## 128-bit integers

Use `Width::I128` for one 128-bit integer. It occupies one value ID
and has no inherent signedness. The built-in targets support the
following operations in functions and graphs.

| Expression | Meaning |
| --- | --- |
| `Node::WideConst(low, high)` | Two literal 64-bit bit patterns, least significant first |
| `Node::Const(Width::I128, n)` | Sign-extend a Coil integer to 128 bits |
| `Node::Join(low, high)` | Combine two I64 value IDs |
| `Node::Word(value, index)` | Extract I64 word 0 (low) or 1 (high) using a literal index |
| `Node::Apply(op, a, b)` | Two I128 inputs for wrapping Add, Sub, Mul, bitwise And, Or, Xor or any of the ten [integer comparisons](#integer-comparisons) |
| `Node::Apply(op, x, y)` | `MulHighS` or `MulHighU` for the [upper 128 bits](#high-half-multiplication) of a signed or unsigned 256-bit product |
| `Node::Apply(op, x, y)` | Signed or unsigned [division and remainder](#division-and-remainder) |
| `Node::Apply(op, value, count)` | [Shift or rotate](#shifts-and-rotations) by the low seven bits of an I128 count |
| `Node::Unary(op, value)` | [ByteSwap, Clz, Ctz or PopCount](#byte-swaps-and-bit-counts), returning I128 |
| `Node::Convert(Conversion::Extend128(sign), x)` | Extend I32 or I64 using `Extension::Signed` or `Extension::Unsigned` |
| `Node::Convert(Conversion::Truncate, x)` | Low I32 of I128. Use `Node::Word(x, 0)` for the low I64 |
| `Node::Convert(Conversion::ToBool, x)` | True if either half is nonzero |
| `Node::Convert(Conversion::SaturateI128(sign), x)` | [Truncate and clamp F32 or F64](floating.md#converting-floats-to-integers) to signed or unsigned I128 |
| `Node::Convert(Conversion::ToF32(sign), x)`, `ToF64(sign)` | [Convert a signed or unsigned integer](floating.md#converting-integers-to-floats) directly to the chosen precision |
| `Load`, `LoadAt`, `Store`, `StoreAt` | Access 16 [little-endian bytes](memory.md#access-rules) |

Arithmetic wraps modulo 2¹²⁸. Comparisons produce I32 zero or one.
A signed comparison treats only the upper word as signed, breaking
ties with an unsigned comparison of the lower words.

This function adds a two-word constant to a value in memory and returns
the sum. Its C declaration is
`unsigned __int128 increment_high(const unsigned __int128 *p)`.

```coil
use armature::ir::{Binary, Function, Node, Width, generate};
use armature::x64::SystemV;

fn main() {
    let w = Width::I128;
    let f = Function::new([Width::I64], w);
    let value = f.push(Node::Load(w, 0));
    let delta = f.push(Node::WideConst(0, 1));
    f.output = f.push(Node::Apply(Binary::Add, value, delta));
    let code = generate(new SystemV(), f)?;
}
```

Use I128 for internal block parameters and [C arguments and results](calls.md#128-bit-integer-arguments).
Two I64 parameters can have different register placement from one
C `__int128`.

## Limb arithmetic

Use `armature::limbs` to build multiword arithmetic from I64 limbs.
All three helpers append ordinary instructions to a `Function`, `Block`
or SSA `Builder` and return a pair of value IDs.

| Helper | First ID | Second ID |
| --- | --- | --- |
| `add_carry(sink, a, b, incoming)` | Low I64 of a + b + input | I32 carry, one if the sum exceeds 2⁶⁴−1 |
| `sub_borrow(sink, a, b, incoming)` | Low I64 of a − b − input | I32 borrow, one if the difference is negative |
| `widening_mul(sink, sign, a, b)` | Low I64 of a × b | High I64 of the exact product |

For addition and subtraction, treat the limbs as unsigned. Use `None`
for zero input or `Some(id)` for the preceding carry or borrow. The ID
must name an I32 value of zero or one. The verifier checks the type.
If the input comes from an arbitrary integer, normalize it first with
a comparison against zero. For multiplication, choose `Extension::Signed`
or `Extension::Unsigned` to interpret both inputs.

This example adds two two-limb numbers, writes the low and high words
to a caller-provided 16-byte buffer and returns the carry beyond bit 127.
The parameters are the output address, left low and high words, then
right low and high words.

```coil
use armature::ir::{Function, Node, Width, generate};
use armature::limbs::add_carry;
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w, w, w, w], Width::I32);
    let (low, bit) = add_carry(f, 1, 3, None);
    let (high, out) = add_carry(f, 2, 4, Some(bit));
    let _ = f.push(Node::Store(0, low));
    let _ = f.push(Node::StoreAt(0, 8, high));
    f.output = out;
    let code = generate(new SystemV(), f)?;
}
```

Carry IDs can cross block edges like other I32 values. For adjacent
arithmetic and wrap checks on register operands, x86-64 and AArch64
can read the arithmetic flags directly. RV64 uses unsigned comparisons.
For a chain in an integer `Function`, start with `None` and pass each
bit to the next step of the same kind. The x86-64 and AArch64 emitters
can then keep the bit in flags between register operations, including
across I64 loads and stores. Reading an intermediate bit elsewhere,
switching operation or crossing blocks can require an explicit integer
bit. See [measurements and limits](design.md#carry-chains) and the
[original proposal](https://github.com/ardax-corp/armature/issues/29).

## Arithmetic on limb arrays

[examples/limbs.coil](../examples/limbs.coil) generates a linkable ELF
object. Run this from the repository root, substituting `aarch64` or
`riscv64` to cross-compile.

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/limbs.coil -- x86_64 > limbs.o
```

The functions operate on unsigned numbers stored least significant word
first in caller-owned, naturally aligned arrays. Each array has at least
`n` words. Use separate buffers or reuse an input exactly. Partial overlap
can overwrite unread data. With zero words each function returns zero
without accessing memory.

```c
#include <stdint.h>
typedef uint64_t word;
word add_words(word *dst, const word *a, const word *b, word n);
word sub_words(word *dst, const word *a, const word *b, word n);
word mul_add_word(word *dst, const word *a, word factor, word n);
word div_word(word *dst, const word *a, word divisor, word n);
```

Addition and subtraction write the low `n` words and return the carry
or borrow bit. Division requires a nonzero single-word divisor. It scans
backwards, joining the running remainder and next word into an I128,
writes the quotient and returns the remainder. For example, dividing
`{0, 1}` by 3 gives `{0x5555555555555555, 0}` and remainder 1.

Multiplication **reads** the original destination. It computes
`dst + a * factor`, stores the low `n` words and returns the high word.
Zero the destination for a plain product. To multiply two arrays, accumulate
one row per word of the second input. Here `out` must hold `2*n` words
and be disjoint from both inputs.

```c
void multiply(word *out, const word *a, const word *b, word n) {
    for (word i = 0; i < 2*n; ++i) out[i] = 0;
    for (word i = 0; i < n; ++i)
        out[n+i] = mul_add_word(out+i, a, b[i], n);
}
```

## High-half multiplication

Use `Binary::MulHighS` for signed operands and `Binary::MulHighU` for
unsigned operands. Both take two matching I32, I64 or I128 values and
return the same width. For width N, compute the exact 2N-bit product and return bits
N through 2N−1. For example, with I32 inputs `0xffffffff` and `2`, the
signed high half is `0xffffffff` and the unsigned high half is `1`.

Use `Mul` for the low half. To check for signed overflow, compare the high
half with the sign extension of the low half. The following function
returns I32 one on overflow and zero otherwise.

```coil
use armature::ir::{Binary, Function, Node, Width, verify};

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], Width::I32);
    let low = f.push(Node::Apply(Binary::Mul, 0, 1));
    let high = f.push(Node::Apply(Binary::MulHighS, 0, 1));
    let count = f.push(Node::Const(w, 63));
    let sign = f.push(Node::Apply(Binary::ShrS, low, count));
    f.output = f.push(Node::Apply(Binary::Ne, high, sign));
    let _ = verify(f)?;
}
```

For I32, shift by 31. For I128, shift by 127. Unsigned multiplication overflows exactly when
`MulHighU` is nonzero. Neither operation traps. A frontend can use the
comparison as a [branch to a trap block](blocks.md#runtime-traps).

If you need both halves, emit `Mul` immediately before `MulHighS` or
`MulHighU` with the same input IDs. Either operand order works. I128 lowering
[shares the four partial products](design.md#full-width-i128-multiplication)
across the two results. For I32 and I64 on x86-64, either result can
come first. Armature can compute both halves with one multiply even
if the inputs or results spill. Keep the two operations in the same
block with no intervening calls or source markers. The emitter handles
the implicit RAX and RDX results. No target registers appear in the IR.

To store all 256 product bits, pass two I128 values to
`armature::limbs::widening_mul`. The two returned IDs are each I128.
This example takes a destination pointer and two source pointers.
The destination must cover 32 bytes and each source must cover 16 bytes.

```coil
use armature::ir::{Extension, Function, Node, Width, generate};
use armature::limbs::widening_mul;
use armature::x64::SystemV;

fn main() {
    let p = Width::I64;
    let f = Function::new([p, p, p], p);
    let x = f.push(Node::Load(Width::I128, 1));
    let y = f.push(Node::Load(Width::I128, 2));
    let (low, high) = widening_mul(f, Extension::Unsigned, x, y);
    let _ = f.push(Node::Store(0, low));
    let _ = f.push(Node::StoreAt(0, 16, high));
    f.output = 0;
    let code = generate(new SystemV(), f)?;
}
```

## Division and remainder

Use `Node::Apply(op, dividend, divisor)` with matching I32, I64 or I128 operands.
The result keeps their width. Choose signedness explicitly.

| Operation | Meaning | Example |
| --- | --- | --- |
| `Binary::DivS` | Signed quotient rounded toward zero | −7 divided by 3 gives −2 |
| `Binary::RemS` | Signed remainder with the dividend's sign | −7 modulo 3 gives −1 |
| `Binary::DivU` | Unsigned quotient rounded down | 7 divided by 3 gives 2 |
| `Binary::RemU` | Unsigned remainder | 7 modulo 3 gives 1 |

All four operations return a value for every input. **A zero divisor**
gives a quotient with every bit set (signed −1 or the largest unsigned
value) and a remainder equal to the dividend. For the smallest signed
integer divided by −1, the quotient wraps to the dividend and the
remainder is zero. These rules also apply when folding constants. An
unused result may be eliminated.

For example, this function computes a signed remainder, returning the
original input if the divisor is zero. Its C signature is
`int64_t residue(int64_t x, int64_t divisor)`.

```coil
use armature::Target;
use armature::ir::{Binary, Function, Node, Width};
use armature::elf::typed_object;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    f.output = f.push(Node::Apply(Binary::RemS, 0, 1));
    let object = typed_object(Target::SystemV64, "residue", f)?;
}
```

If the source language requires an error, test the operands before the
operation. The result alone cannot distinguish division by zero from a
valid quotient. See [Coil's arithmetic guards](coil.md#integer-traps).

### Reducing scalar division by constants

To replace I32 and I64 division or remainder by a literal power of two,
run `armature::division::reduce_divisions` on a function. Unsigned operations
use a logical shift or mask. Signed operations also support negative powers
of two and adjust negative dividends to round toward zero. For example,
−9 divided by 8 returns −1 with remainder −1.

```coil
use armature::division::reduce_divisions;
use armature::ir::{Binary, Function, Node, Width, transform_many};
use armature::passes::remove_unused;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let eight = f.push(Node::Const(w, 8));
    f.output = f.push(Node::Apply(Binary::DivS, 0, eight));
    let optimized = transform_many(f, [reduce_divisions, remove_unused])?;
}
```

For graphs, use `reduce_graph_divisions` from the same module after
[merging blocks](blocks.md#merging-blocks-and-removing-dead-values) and before `remove_dead_values`.
The divisor must be a `Node::Const` in the same block. Run
[constant folding](#integer-constant-folding) first to expose more literals.
The pass also handles zero and ±1 with the total arithmetic rules above.
It turns a multiplication by a literal power of two into a left shift, which
is faster and can become [part of an address](memory.md#indexed-array-access).
A multiplication next to the high half of the same product stays, because
one instruction computes both.
It preserves explicit trap paths and remaps value IDs, including arguments
to calls and outgoing edges.

This pass is optional. Replacing a signed divide can increase code size,
especially on AArch64 and RV64, where the CPU can compute a quotient
with a single instruction. Measure your workload before enabling it
for size-sensitive code.

For other literals, run `armature::reciprocal::multiply_divisions` after it,
and value reuse after both. The
quotient is a product with a scaled reciprocal and a few shifts. The remainder
subtracts quotient times divisor, and shares the quotient with a division of
the same values. I32 needs one 64-bit product, I64 a high product. Unsigned
I64 divisors with the top bit set stay a division.

The result is two to ten instructions longer than a division, and RV64 needs
up to eight more to load a 64-bit reciprocal. In exchange it takes a few
cycles: on x86-64, a loop with `x / 10` and `x % 10` of I64 values went from
6.1 to 1.7 ns per round. Both [optimization
levels](pipeline.md#start-from-an-optimization-level) contain this pass,
except for WebAssembly, whose engines do the same and which has no high product.

### I128 division

For a literal power of two in the same block, the built-in targets use
shifts and masks. This works automatically in functions and graphs. Use
`Node::Const(Width::I128, 8)` for division by eight or
`Node::WideConst(0, 1)` for division by 2⁶⁴. The first field of
`WideConst` holds the low word. Use `Node::WideConst(1 << 63, 0)` for
positive 2⁶³ since `Const` sign-extends its 64-bit input.

Signed operations also handle negative powers of two. The quotient rounds
toward zero and a nonzero remainder has the dividend's sign. For example,
−19 divided by −8 gives 2 with remainder −3. Signed minimum divided by −1
wraps to signed minimum. A literal zero produces an all-ones quotient and
returns the dividend as the remainder. These cases need no loop.

When both operands are literals, [constant folding](#integer-constant-folding)
evaluates division and remainder before target lowering, including for
divisors such as three. This avoids generating a division loop.

Other divisors, including runtime parameters, use a 128-iteration loop
inside the function. Both paths work without compiler runtime symbols
such as `__divti3`. Use I64 division when both values fit the narrower
operation.

If you need both results, request them in the same block with the same
operand IDs and signedness. The backend reuses the most recent I128
division in that block until a different I128 division intervenes.
For example, this function implements
`unsigned __int128 divmod128(unsigned __int128 x, unsigned __int128 y, unsigned __int128 *remainder)`.
The caller supplies 16 writable bytes aligned to 16.

```coil
use armature::ir::{Binary, Function, Node, Width, generate};
use armature::rv64::Lp64d;

fn main() {
    let q = Width::I128;
    let f = Function::new([q, q, Width::I64], q);
    let quotient = f.push(Node::Apply(Binary::DivU, 0, 1));
    let remainder = f.push(Node::Apply(Binary::RemU, 0, 1));
    let _ = f.push(Node::Store(2, remainder));
    f.output = quotient;
    let code = generate(new Lp64d(), f)?;
}
```

## Shifts and rotations

Use `Node::Apply(op, value, count)` with matching I32, I64 or I128
operands. The result keeps their width. The distance uses the low
five, six or seven bits respectively. A 128-bit rotation by 64 swaps
the halves, and a shift by 128 leaves both unchanged. For example, rotating
an I32 by 32 leaves it unchanged and shifting it by −1 shifts it by 31.
These operations never trap. A frontend requiring checked counts must
validate them before using these operations.

| Operation | Effect |
| --- | --- |
| `Binary::Shl` | Shift left, filling low bits with zeros |
| `Binary::ShrU` | Shift right, filling high bits with zeros |
| `Binary::ShrS` | Shift right, replicating the sign bit |
| `Binary::RotL` | Rotate left, wrapping high bits into the low end |
| `Binary::RotR` | Rotate right, wrapping low bits into the high end |

This example extracts the most significant byte of a rotated 32-bit
word. The generated C signature is `uint32_t rotated_byte(uint32_t x, uint32_t n)`.

```coil
use armature::Target;
use armature::ir::{Binary, Function, Node, Width};
use armature::elf::typed_object;

fn main() {
    let w = Width::I32;
    let f = Function::new([w, w], w);
    let rotated = f.push(Node::Apply(Binary::RotL, 0, 1));
    let distance = f.push(Node::Const(w, 24));
    f.output = f.push(Node::Apply(Binary::ShrU, rotated, distance));
    let object = typed_object(Target::Aapcs64, "rotated_byte", f)?;
}
```

All three targets fold constant counts. Variable counts on x86-64 use
CL and preserve live register values. AArch64 rotates left by negating
the count for a right rotation. RV64IM combines two shifts and an OR
without requiring the optional Zbb extension.

## Immediate operands

Use an ordinary `Node::Const` and `Node::Apply`. The built-in targets fold
an encodable literal into the instruction automatically. They also recognize
a literal on the left of a commutative operation such as add or equality.
Shifts, rotations, subtraction and ordered comparisons preserve operand order.

| Target | Operations | Literal range |
| --- | --- | --- |
| System V x86-64 | Add, subtract, multiply, bitwise operations and comparisons | Signed 8 or 32 bits |
| AAPCS64 | Add, subtract and comparisons | Magnitude 0–4095 or that magnitude shifted left 12 bits |
| RV64 | Add, bitwise operations, Eq, Ne, LtS, LtU, GeS, GeU | −2048 to 2047 |
| RV64 | GtS, GtU, LeS, LeU via reversed registers | Zero via x0 |
| RV64 | Subtract via negation | −2047 to 2048 |

I32 literals are interpreted after truncation. For example, I32
`0xffffffff` can use a signed byte immediate of -1 on x86-64. I64
`0xffffffff` needs the full positive value and uses a register instead.
The backend materializes the literal if another instruction, a call or
a block edge still needs it. Logical uses reported by `last_uses` stay
unchanged. This selection runs after any user-supplied IR passes.

If a constant would spill, the native backends can build it in a scratch
register at its only arithmetic or conversion use. This is automatic for
both `Function` and `Graph`. Keep using ordinary `Node::Const` values.
Constants shared across register uses, supplied to a call, used directly
by memory operations or passed across block edges still need a location.
They can still consume [stack space](#stack-use).

## Integer constant folding

Use `armature::fold::fold_constants` to evaluate literal expressions before
generating a function. This example turns the product of two constants
into 42 and keeps the runtime addition. The result wraps at 64 bits.

```coil
use armature::ir::{Binary, Function, Node, Width, generate, transform_many};
use armature::fold::fold_constants;
use armature::passes::remove_unused;
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    let six = f.push(Node::Const(w, 6));
    let seven = f.push(Node::Const(w, 7));
    let product = f.push(Node::Apply(Binary::Mul, six, seven));
    f.output = f.push(Node::Apply(Binary::Add, 0, product));
    let compact = transform_many(f, [fold_constants, remove_unused])?;
    let code = generate(new SystemV(), compact)?;
}
```

For graphs, use `transform_graph(g, fold_graph_constants)?` from the same
module. Run it before [propagating branch conditions](blocks.md#propagating-branch-conditions-across-blocks)
so the next pass sees constant arguments. Each block is scanned in
definition order. A folded result can feed another fold in that block.
Block parameters and values read from memory remain dynamic.

The pass folds all binary I32, I64 and I128 operations, including high products,
comparisons, shifts, rotations, and [total division](#division-and-remainder).
A zero divisor produces an all-ones quotient and leaves the dividend as
the remainder. A [checked operation](#checked-arithmetic) retains its
overflow flag and the graph retains any explicit trap paths.

The same pass evaluates these operations when their inputs are literals.

| Inputs | Operations |
| --- | --- |
| Bool | Negation, binary operations and conversion to I32 |
| I32, I64 and I128 | Byte swap, leading and trailing zero counts, population count, conversion to Bool |
| I32 and I64 | Signed and unsigned extension to a wider integer, truncation from I64 to I32 |
| I128 | Join two I64 words, extract either word, truncate to I32, signed and unsigned comparisons |
| F32 and F64 | Sign negation, absolute value and bitcasts in both directions with the same-width integer |

For example, applying `Unary::Ctz` to `Node::WideConst(0, 1)` gives
`Node::Const(Width::I128, 64)`. Both zero counts return 128 for an
all-zero I128. A byte swap reverses all 16 bytes, exchanging the two
words as well as reversing the bytes within each word.

Floating-point sign operations and bitcasts use the raw bits. Negating
positive zero yields negative zero, and NaN payloads survive unchanged.
Floating-point arithmetic, square roots, precision changes and numeric
float conversions stay in the generated code.

For I128, both sign-extended `Const` and two-word `WideConst` inputs
participate in the same fold. For example, multiplying
`Node::WideConst(0, 1)` by itself yields `Node::WideConst(0, 0)` for
`Mul` and `Node::WideConst(1, 0)` for `MulHighU`. A checked unsigned
multiply therefore produces an overflow bit of one. Fold before branch
propagation to keep the trap path and remove the unreachable success path.
Run `scripts/check-fold-wide.sh` to compare all I128 binary operations
with Python integers.

The original IDs and operation order remain valid. Run `remove_unused`
or `remove_dead_values` afterwards if later passes need a compact list.
These cleanup passes can change IDs. To compare emitted functions before
and after folding with an independent bit-level reference, run
`scripts/check-fold-unary.sh --cross` on Linux with Clang, LLD and QEMU.

## Promoting stack fields to SSA

For fields that remain in memory, [remove overwritten stores](dead-stores.md)
within each block after promotion.

For a typed function use `transform(f, promote_slots)?`. For a graph use
`armature::scalarize::promote_checked_graph(g)?`. This opt-in entry point
checks every input block, including unreachable ones. It reuses inferred
widths for blocks that could need promotion and checks the output again
when it rebuilds any block. A graph with no slots needs only one validation
and no saved width table.

For an ordered list of passes, use `promote_graph_slots` with
`transform_graph_many`. For a single fixed callee,
[`FieldCall.rewrite_and_promote`](blocks.md#passing-private-fields-to-a-fixed-callee)
combines call rewriting and promotion and skips promotion on a miss.
A good point to run the graph pass is after inlining and merging blocks,
before common subexpression elimination and dead value removal.

```coil
use armature::ir::{Function, Node, Width, transform};
use armature::scalarize::promote_slots;

fn main() {
    let f = Function::new([Width::I32, Width::F32], Width::F32);
    let p = f.push(Node::StackSlot(8));
    let _ = f.push(Node::Store(p, 0));
    let _ = f.push(Node::StoreAt(p, 4, 1));
    f.output = f.push(Node::LoadAt(Width::F32, p, 4));
    let compact = transform(f, promote_slots)?;
    // compact returns parameter 1 directly, with no stack allocation.
}
```

The pass tracks up to 16 distinct fields per `StackSlot` or `AlignedSlot`.
Each field needs a store before its first load. Reads must match the
stored memory width and offset exactly. A store result still denotes the
original input. Calls may occur between stores and loads if the slot
address stays private. The allocator can spill the surviving values.
See the [call-heavy benchmarks](precision.md) before enabling this pass by default.

### Carry fields through joins and loops

For graph input, allocate the slot in the entry block and initialize all
its fields before leaving that block. Pass the address as a normal I64
edge argument. Every incoming edge for a given parameter must supply
the same slot, including loop backedges. The pass replaces the pointer
parameter with one parameter per field in first-store order. Each edge
supplies the values current at its source, so different branches can
update different fields. The public function signature stays unchanged.
If the extra fields would take a block past 256 parameters, the pass
keeps that slot in memory throughout the graph. It reserves room for
every original parameter in case a later escape cancels a promotion.

```coil
use armature::graph::{Block, Edge, Exit, Graph, transform_graph};
use armature::ir::{Node, Width};
use armature::scalarize::promote_graph_slots;

fn main() {
    let i = Width::I32;
    let s = Width::F32;
    let entry = Block::new([i, s]);
    let pair = entry.push(Node::StackSlot(8));
    let _ = entry.push(Node::Store(pair, 0));
    let _ = entry.push(Node::StoreAt(pair, 4, 1));
    entry.exit = Exit::Jump(new Edge(1, [pair]));
    let finish = Block::new([Width::I64]);
    finish.exit = Exit::Return(finish.push(Node::LoadAt(s, 0, 4)));
    let g = transform_graph(new Graph([entry, finish], s), promote_graph_slots)?;
    // Block 1 now takes [I32, F32] and returns parameter 1.
}
```

See [the loop example](../testing/precision.coil) for a pair whose
integer counter and F32 sum both change on each iteration. Follow
promotion with `remove_dead_values` to prune unused field parameters.
If the graph has unreachable blocks, the pass only promotes block-local
slots. Remove unreachable blocks first to enable cross-block promotion.
Slots allocated outside the entry block must stay local to be promoted.

### Byte and halfword fields

Use `StoreNarrow` or `StoreNarrowAt` for a one-byte tag or two-byte
counter. Read the same field with `LoadNarrow` or `LoadNarrowAt` of the
same size. Each load selects signed or unsigned extension and an I32
or I64 result independently. Stores still return the full input. For
example, storing 384 into a byte returns 384. A later unsigned read
returns 128 and a signed read returns −128. Only the low stored bits
matter when a loop updates a field using a different integer width.

[The mixed record example](../testing/narrow_fields.coil) carries a tag,
a counter and an F32 value through a call and a conditional update.
Run `scripts/check-narrow-fields.sh --cross` on Linux x86-64 with Clang,
LLD and QEMU to compare both forms on three Linux targets.

The entire slot stays in memory if fields overlap, an access falls
outside the slot, or the address escapes. Reading a narrow field at a
different memory size or as a Bool counts as an overlap. The address escapes
through pointer arithmetic, storing the pointer, passing it to a call or vector kernel,
and passing the same address twice on one edge. An address that no effect
or exit depends on is no escape, and the pass removes it. So
[fold constant offsets](memory.md#constant-byte-offsets) first if a frontend computes field
addresses with `Add`. Other slots remain independent. The pass preserves explicit precision changes and leaves
lifetime management to the producer.

## Reusing common subexpressions

Use `armature::cse::reuse_values` to share repeated calculations within
a function. For graphs, use `transform_graph(g, reuse_graph_values)?`
with `reuse_graph_values` from the same module. Run it after merging
blocks and reducing divisions so newly exposed repetitions can match.

```coil
use armature::cse::reuse_values;
use armature::ir::{Binary, Function, Node, Width, transform};

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let xy = f.push(Node::Apply(Binary::Mul, 0, 1));
    let yx = f.push(Node::Apply(Binary::Mul, 1, 0));
    f.output = f.push(Node::Apply(Binary::Add, xy, yx));
    let compact = transform(f, reuse_values)?;
    // compact computes one product and adds it to itself.
}
```

The pass compares literals including their widths and bit patterns,
integer and Boolean binary operations, unary operations except square
root, and word packing and extraction. It recognizes swapped operands
for commutative operations. A match also lets later expressions reuse
the shared result. Value IDs can change.

The pass also removes operations that always return an existing operand,
even when the other input is unknown at compile time. For instance,
`x * 1` followed by `x | x` can return the original parameter directly.
Use `transform_many(f, [reuse_values, remove_unused])?` to discard the
unused literal as well. The [scalar pipelines](pipeline.md) already run
these passes in order.

| Operation | When the pass reuses a value |
| --- | --- |
| Integer addition and subtraction | Add zero on either side or subtract zero |
| Integer products | Multiply by one, or reuse zero for a zero input to a low or high product |
| Integer division and remainder | Divide by one, take a remainder by zero, or take the remainder of zero |
| Integer or Boolean logic | AND with all ones, OR or XOR with zero, AND with zero, OR with all ones, or both operands identical for AND and OR |
| Shifts and rotations | A masked distance of zero, a zero input, or all ones rotated or shifted right arithmetically |
| Repeated unary operations | Two byte swaps, Boolean negations or floating sign flips cancel. A second floating absolute value reuses the first |

For I32 only the low 32 bits of a literal count. For I128 both words
matter except for the shift or rotation distance, which uses the low
seven bits. Remainder follows Armature's [total arithmetic](#division-and-remainder).
In particular, `x % 0` returns `x`. A frontend's explicit checks remain
in the graph. Calls and stores still execute when their results become
unused, for example when multiplying the result of a call by zero.

`ToBool(BoolToI32(flag))` returns the original Boolean. In the other
direction, an integer comparison produces a normalized I32, so converting
it to Bool and back can reuse the comparison. An arbitrary integer still
requires normalization.

A field read from a pair constructed in the same block can use the
original field ID directly. For example, `Node::Word(pair, 1)` reuses
`y` when `pair` was produced by `Node::Words(x, y)` or by the I128
constructor `Node::Join(x, y)`. This preserves floating-point bits,
including signed zero and NaN payloads. Run dead-value elimination
afterwards to remove an unused constructor. The optimization does not
look through block parameters or through calls between construction
and extraction.

The same pass recognizes the two 32-bit halves of a packed I64.
Splitting a word and rejoining its halves in order can reuse the
word. Joining two zero-extended fields with a shift by 32 and an OR
lets subsequent reads reuse the original I32 IDs. The match checks
the shift width, field order and source IDs. A sign-extended low field
can overlap the upper bits, so it cannot use this rule.

Repeated bitcasts, record bit transfers, truncations, Boolean conversions
and integer sign and zero extensions can share an ID. Two inverse bit transfers cancel only when their types
agree. Truncating a sign- or zero-extended I32 recovers that I32.
These rules leave numeric precision changes intact, including a demotion
followed by promotion.

Each block starts fresh. Calls end reuse to avoid keeping additional
values live across calls. Loads, stores, stack allocations, symbol
addresses, floating-point arithmetic and numeric float conversions
stay separate.
The lookup table grows with the largest block and links values that share
a slot, so every repeated expression of a block is found whatever IDs its
operands have. The pass builds an ID map only for blocks where it finds a match. A 64-bit mask tracks
possible literal operands. A mask hit still requires a check of the
actual value and width. Binary operations remap their two operands
before lookup so a successful match needs no temporary instruction.
Single-node blocks skip lookup unless the operation can forward a
parameter directly (`x & x` or `x | x`).

Run `scripts/check-identities.sh --cross` on Linux with Clang, LLD,
binutils and QEMU to compare the [four example functions](../testing/identities.coil)
before and after `reuse_values` and `remove_unused`. The test checks
outputs, call counts and stores for 4,217 pairs of inputs per target.
The table sums the ELF function sizes in bytes, excluding alignment and
metadata. These examples deliberately contain long chains of identities.

| Target | Original | After both passes |
| --- | ---: | ---: |
| x86-64 | 843 | 254 |
| AArch64 | 856 | 316 |
| RV64 | 1,696 | 348 |

### Measure the cost of local value reuse

Run the [benchmark](../scripts/bench-reuse.py) from a checkout with Python
3.8 or newer. Set `COIL` and `COIL_STDLIB` if the compiler and standard
library are outside `.tools/coil` and `../coil-stdlib/src`. The optional
baseline needs Git and tar. Choose a trusted revision with compatible IR
and pass APIs, since the script builds and runs that revision locally.

```sh
scripts/bench-reuse.py --release --baseline 7666ad0 --samples 9 --nodes 65536
```

The [driver](../benchmarks/reuse.coil) checks the transformed nodes,
return value and graph edges before timing the raw passes. The node budget
is a minimum per workload per sample for each pass. Graphs repeat the same
block eight times, or 256 times for the single-add case. The script alternates
the order of the two builds between samples and prints the median and median
absolute deviation in nanoseconds per input node, plus input and retained
nodes per block. Use `--baseline 15a4e5b` to compare against the version
before identity simplification. That version retains the entire identity
chain, so compare output counts as well as time.

One run of the command above pinned to a single logical CPU on an AMD
EPYC 9V74 (Linux x86-64, Coil 0.1.0, call folding off) produced these
medians. Both builds retained the same nodes. The numbers isolate pass
cost and exclude verification and machine code generation. Expect
variation on shared hosts, especially for the smallest functions.

| Workload | Function 7666ad0 | Function optimized | Graph 7666ad0 | Graph optimized |
| --- | ---: | ---: | ---: | ---: |
| Single add | 1078 | 45 | 587 | 26 |
| Add parameter | 130 | 58 | 97 | 62 |
| Add successive literals | 92 | 64 | 104 | 68 |
| Add zero | 326 | 255 | 297 | 187 |
| Commuted duplicates | 229 | 95 | 233 | 109 |

## Validate and optimize

`armature::ir::verify(f)` returns one inferred width per ID. It checks all
nodes, including unused ones. `generate` and `typed_object` verify their input.
`transform(f, pass)` accepts a Coil function of type `Function -> Function`.
It verifies the input and output and checks that the signature stayed
the same. For several passes, use `transform_many(f, passes)?` from
`armature::ir` as in the [folding example](#integer-constant-folding).
Pass a `Vec<Function -> Function>` in execution order. The input and
each pass result are verified once. Errors stop the sequence immediately.
An empty list still validates the input. A pass author must test semantic
equivalence separately.

`remove_unused` walks backward from the output, stores and calls, removes dead computations
and renumbers the surviving values. Use it when another pass or target
needs a smaller function. All three native emitters already skip dead nodes
during register allocation, so a separate cleanup pass is optional.

| `armature::ir::Error` | Interpretation |
| --- | --- |
| `InvalidOperand(id, operand)` | An operand is negative, missing or defined too late |
| `InvalidConversion(id)` | Truncation requires I64 and widening requires I32 |
| `InvalidAddress(id)` | A load, store or indirect call needs an I64 address |
| `CallArity(id, expected, actual)` | Argument count differs from the callback prototype |
| `CallWidth(id, index, expected, actual)` | The argument at this zero-based position has the wrong type |
| `InvalidOffset(id, offset)` | Byte displacement must fit a signed 32-bit integer |
| `MixedWidths(id)` | The two inputs differ in width |
| `InvalidOutput(id)`, `WrongResult` | Select an existing value of the declared return width |
| `ChangedSignature` | A pass changed the parameters or result type |
| `TooManyArguments(count)` | A call exceeds the built-in limit of 256 outgoing scalar slots |
| `TooManyParameters(count)` | The signature exceeds the target limit (256 for built-in backends) |
| `RegisterPressure(id)` | A register-only allocator ran out of registers |
| `InvalidSlot(id, bytes)` | A [local object](memory.md#local-stack-storage) needs a positive byte count |
| `InvalidAlignment(id, alignment)` | Use 8 or 16 bytes and check the target stack alignment |
| `FrameLimit(id)` | Spills, local objects and padding exceed the target’s fixed frame limit (96 KiB on built-in targets) |
| `BadSymbol` | A symbol name is empty or contains a NUL |
| `Unsupported(reason)` | A target declined a feature |

## Stack use

For returns, the native allocator prefers the ABI result register when free.
A live value there keeps its register. On x86-64 a separate destination
can turn an addition and a copy into one LEA instruction.

The built-in targets first try to keep every live temporary in a register.
When pressure is too high, the allocator reserves two scratch registers
and places excess values in eight-byte stack slots. Slots become available
again after the last read. A frame rounds up to a multiple of 16 bytes.

In a block without calls, a register input with one late use may move
to a slot at entry. The allocator prefers the input read furthest in
the future, and only makes the exchange if its register can hold
multiple short-lived values before that read. The frame size stays the
same. Your external calling convention and IR stay unchanged. See the
[benchmark results](design.md#next-use-spill-decisions).

On x86-64, division, remainder and high-half multiplication may use up to 16 extra
stack bytes to preserve registers. These saves are restored before the
result is spilled. Calls also use temporary space. No configuration is required.

Built-in targets share a 96 KiB fixed frame budget across spills,
[local objects](memory.md#local-stack-storage), result storage,
callee saves and alignment padding. Outgoing arguments and caller saves
use additional temporary space. To reduce a frame, consume intermediate
values earlier or pass large buffers by address.

If this plan leaves values on the stack or saves registers around calls,
Armature also tries [splitting live ranges](design.md#split-live-ranges).
A value can then move to a slot while nothing needs it and return to a
register later. The cheaper plan wins. Code compiled with value markers
keeps the first plan.

Live stack parameters can also occupy spill slots. Run the following to inspect a function with 36 live sums.

```sh
coil --root ../coil-stdlib/src examples/pressure.coil -- x86_64 reduction > reduction.o
objdump -d reduction.o
```

## Add a backend

Implement `Backend` on your own type and pass an instance to `generate`.
The type can carry target features or ABI settings. No global registration
is required. This minimal example emits one byte per value describing its
width. The output is metadata for illustration, not executable code.

```coil
use armature::ir::{Backend, Function, Width, Error, generate};

use armature::Artifact;

class WidthTable {}

impl Backend for WidthTable {
    pub fn emit_function(WidthTable target, Function f, Vec<Width> widths) -> Result<Artifact, Error> {
        let data: Vec<byte> = Vec::new();
        for w in widths {
            if w == Width::I32 { data.push(32); }
            else { data.push(64); }
        }
        return Ok(new Artifact(data,Vec::new()));
    }
}

fn main() {
    let f = Function::new([Width::I64], Width::I64);
    f.output = 0;
    let data = generate(new WidthTable(), f)?;
}
```

For code that needs linker patches, return an [artifact](modules.md#code-and-relocation-records)
with relocation records and call `generate_artifact` to retain them.
For self-contained bytes, call `generate` to enter the backend. Its `emit_function` hook receives
a verified function and matching widths. It can select its own allocation
strategy. `armature::passes::last_uses(f)` returns the final consumer ID
for each live value, the total ID count for the result, and -1 for dead
values. Stores and calls with unused results have their own ID as their last use. These helpers assume verified input.

A custom backend that produces a single relocation-free function for
little-endian ELF64 can call `armature::elf::wrap(machine, name, body)`.
Supply the target's ELF machine number (1–65535). This helper returns
`Result<Vec<byte>, CompileError>` and checks the machine field and symbol
name. The backend owns ABI correctness and the choice of machine number.
This helper uses zero ELF flags and aligns code to 16 bytes.

### Custom ELF flags

Use `armature::elf::wrap_with_flags(machine, flags, name, body)` for a
target that requires processor-specific ELF flags. It returns the same
result type as `wrap`. Values outside 0 through 0xffffffff produce
`CompileError::BadFlags`. The caller must select flags consistent with
the code and the linker's ABI. See [custom-elf.coil](../examples/custom-elf.coil)
for a hand-encoded RV64 return packaged with machine 243 and flags 4
(double-float ABI). Inspect it from the repository root with

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/custom-elf.coil > noop.o
readelf -h noop.o
```
