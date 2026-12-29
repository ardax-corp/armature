# Cross-compiling for Linux RISC-V 64

Use `riscv64` with the typed examples or experimental Coil adapter. Run
from the repository root with the [local toolchain](../README.md#run-locally).
The host does not need RISC-V hardware or a cross-assembler.

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/typed.coil -- riscv64 > mix.o
scripts/coil-object.sh adapters/fixtures/integer.coil series riscv64 series.o
readelf -h -s series.o
```

Link with a Linux RV64 toolchain using the lp64d ABI. Armature emits
little-endian ELF64, machine 243, flags 4. The integer subset uses RV64I
and the M extension for multiplication. [Scalar floating-point functions](floating.md)
use the F and D extensions and the LP64D calling convention. Generated instructions
are four bytes each. A linker or C compiler may produce compressed
instructions elsewhere in a linked executable.

## Library example

This function returns the low 32 bits of the product of two 32-bit
integers. A matching C declaration is
`uint32_t product(uint32_t, uint32_t)`. No host CPU detection is involved.

```coil
use armature::builtins::linux_elf;
use armature::elf::{Module, typed_for};
use armature::ir::{Binary, Error, Function, Node, Width, generate};
use armature::rv64::Lp64d;

fn main() {
    let w = Width::I32;
    let f = Function::new([w, w], w);
    f.output = f.push(Node::Apply(Binary::Mul, 0, 1));
    let raw = generate(new Lp64d(), f)?;
    let target = match linux_elf("riscv64") {
        Ok(t) => t,
        Err(reason) => { raise Error::Unsupported(reason); },
    };
    let object = typed_for(target, "product", f)?;
    let module = match Module::with_target(target) {
        Ok(m) => m,
        Err(_) => { raise Error::BadBody; },
    };
    let _ = module.function("product", f)?;
    let bundled = module.finish();
}
```

For a graph, use `generate_graph(new Lp64d(), g)` for bytes,
`graph_for(target, name, g)` for an object, or `module.graph(name, g)`.
To reuse target setup, use the [graph compiler](targets.md) with
`machine` and `emit_nodes` from `armature::rv64`. The two-argument
postfix interface remains specific to x86-64 and AArch64.

## ABI and limits

- Arguments 1–8 arrive in a0–a7. Additional arguments occupy consecutive
  eight-byte slots beginning at the incoming SP. The result is in a0.
  Keep SP 16-byte aligned. Named and indirect calls save ra, preserve live values
  and follow the [live-word contract](calls.md#finding-live-values-during-a-call).
- **Sign-extend all I32 arguments and results to 64 bits**, including
  unsigned values. The encoder maintains this invariant through loads,
  arithmetic, conversions, spills and calls. In IR, use explicit zero
  extension when widening an unsigned value to I64.
- Use naturally aligned memory. The target supports the integer loads,
  stores and [narrow operations](memory.md). The shared limits of 256
  integer arguments and 4,080 bytes of local spills apply. A separate
  address register handles large stack offsets.
- [Comparison branches](blocks.md#comparison-branches) use BEQ/BNE,
  BLT/BGE and BLTU/BGEU. Short branches reach −4,096 through +4,092
  bytes for aligned instructions. For more distant destinations an
  inverted condition skips a JAL. Its displacement is measured from
  the JAL instruction. `JumpRange` reports a displacement outside
  −1,048,576 through +1,048,572 bytes.
- [Named calls](calls.md#calling-by-name) use AUIPC and JALR with
  `R_RISCV_CALL_PLT`. You can also pass an I64 function pointer.
  [Floating-point calls](calls.md#mixed-scalar-calls) use fa0–fa7, then
  available integer registers, then stack slots. Vector instructions are pending.

## Verification

The linked C fixture selects RV64IMFD with LP64D explicitly. F and D
allow the compiler to use the double-float calling convention. These
tests run in Unicorn and cannot assume optional extensions
such as Zba. Inspect the linked ISA attributes with
`readelf -A target/riscv64-linked`.

Run `scripts/test.sh --cross` then `scripts/check-link.sh`. The suite
checks ELF metadata, executes integer and memory examples, compares
compiled Coil fixtures, exercises loops and stack copies, and links a
freestanding C caller. A separate stress function keeps 514 values live
while a callback checks I32 arguments in all eight registers and two
stack slots. Use `scripts/check-encodings.sh` for instruction checks and
`scripts/differential.sh --count 48` for seeded graph tests.
