# Optional CPU features

Every target emits code for the baseline CPU of its ABI. When you know
that the destination has more, add the feature to the target name. The
functions you compile and their results stay the same.

| Target | Name | Selected for |
| --- | --- | --- |
| `x86_64` | `popcnt` | `Unary::PopCount` |
| `x86_64` | `lzcnt` | `Unary::Clz` |
| `x86_64` | `bmi1` | `Unary::Ctz`, `Binary::AndNot` |
| `x86_64` | `bmi2` | Shifts by a variable amount, constant rotations into another register |
| `riscv64` | `zba` | [Scaled addresses](riscv64.md#scaled-addresses-with-zba), zero extension from I32 |
| `riscv64` | `zbb` | `PopCount`, `Clz`, `Ctz`, `ByteSwap`, `RotL`, `RotR`, `AndNot`, `MinS`, `MinU`, `MaxS`, `MaxU` |
| `aarch64` | `lse` | [Atomic helpers](memory.md#atomic-word-operations) |
| `loongarch64` | `lsx` | 128-bit vector kernels |
| `loongarch64` | `lasx` | LSX kernels and explicit [256-bit pairs](modules.md#loongarch64-linux) |

Join names with `+` in any order, for example `x86_64+popcnt+bmi1` or
`riscv64+v+zba+zbb`. An unknown or repeated name, or a feature of another
architecture, is an error. To build the set in code, start from
`TargetSpec::baseline(abi)` and call `.with(Feature::Popcnt)`.

`x86_64-windows` and `x86_64-macos` accept the names of `x86_64`, and
`aarch64-macos` accepts `lse`. Every Apple Silicon Mac has LSE.

This function counts the bits that `mask` leaves set. It compiles to
ANDN and POPCNT.

```coil
use armature::ir::{Binary, Error, Function, Node, Unary, Width};
use armature::targets::{Emitter, TargetSpec};
use armature::wide_div::as_graph;

fn cleared(TargetSpec spec, Emitter out) -> Result<Vec<byte>, Error> {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let rest = f.push(Node::Apply(Binary::AndNot, 0, 1));
    f.output = f.push(Node::Unary(Unary::PopCount, rest));
    let g = as_graph(f);
    spec.require_native(g)?;
    let _ = out.graph("cleared", g)?;
    return out.finish();
}

fn main() {
    let spec = TargetSpec::parse("x86_64+popcnt+bmi1")?;
    match cleared(spec, spec.open(true)?) {
        Ok(object) => {},
        Err(_) => {
            raise "cannot emit cleared";
        },
    }
}
```

## Fallback and forced selection

An operation without a selected instruction uses its baseline sequence.
To make that an error, call `spec.require_native(graph)?` on the
final graph. It reports the first count, byte swap, rotation, minimum,
maximum or `AndNot` that needs a feature the spec lacks. Operations whose
baseline form is already one native instruction or a short pair, such as
variable shifts on x86-64, always pass.

The backend also recognizes two portable shapes in I32 and I64 code:
`And` with `Xor(value, -1)`, and a `Select` between the operands of a
comparison. They become `AndNot` with BMI1 or Zbb and a minimum or maximum
with Zbb. `require_native` does not check these shapes.

## Objects, caches and the destination CPU

Armature never reads the features of the build machine. A target without
features produces the same bytes as before. Compiled bodies, cache
entries and image plans record the selected set, and a writer rejects a
body compiled for another one. RV64 objects name Zba and Zbb in their
ELF attributes. x86-64 and AArch64 objects carry no such mark, so check
the CPU before you call them. For several CPU generations, build one
object per set and choose at startup.

A JIT host can ask `armature::jit::host_features()` and add what it wants to
`host_target()?`. The [loader](jit.md#select-optional-scalar-instructions)
refuses a plan that this process cannot execute.

## What each feature saves

`scripts/bench-cpu-features.sh` compiles each loop twice and compares
them. The x86-64 rows are the best of 41 runs on a 2.3 GHz Xeon over 2,048
words. The RV64 rows count executed instructions in an emulator, which
is not a prediction of run time. Sizes cover the whole function.

| Feature | Loop | Code bytes | Per element |
| --- | --- | --- | --- |
| `popcnt` | Sum of bit counts | 131 to 47 | 1.06 to 0.26 ns |
| `lzcnt` | Sum of leading zeros | 57 to 47 | 0.46 to 0.26 ns |
| `bmi1` | Sum of trailing zeros | 53 to 47 | 0.60 to 0.41 ns |
| `bmi1` | Masked sum | 52 to 47 | 0.53 to 0.51 ns |
| `bmi2` | Variable shifts | 63 to 52 | 1.87 to 0.77 ns |
| `zba` | Hash | 104 to 100 | 10 to 9 instructions |
| `zbb` | Sum of bit counts | 116 to 92 | 73 to 7 instructions |
| `zbb` | Sum of leading zeros | 112 to 92 | 103 to 7 instructions |
| `zbb` | Byte swap | 204 to 92 | 35 to 7 instructions |
| `zbb` | Maximum | 100 to 88 | 8 to 6 instructions |
| `lse` | Fetch-add helper | 24 to 8 | |

LSE also removes the retry loop. Its run time was not measured because no
AArch64 hardware was available.

Nothing is dispatched at run time, so short inputs pay no extra cost. If
your client selects between objects through a pointer, include that
indirect call in your measurements.

## Checks

`scripts/check-cpu-features.sh` needs Clang, LLVM, QEMU user mode and the
Linux cross compilers. It compares every encoding with LLVM, disassembles
the baseline objects to show that they contain no optional instruction,
and runs each set on a CPU with and without it. The same functions run
under Wine and in the native Windows and macOS jobs.
`scripts/check-matrix.sh --arch riscv64+zbb` runs the
[random graphs](differential.md#mixed-types-traps-and-rounding) on one set.
