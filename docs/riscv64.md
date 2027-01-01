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

The Rust [package adapter](mixed.md#embed-the-producer-in-a-rust-host)
also accepts `riscv64` and `riscv64+v` for raw scalar bodies. Run
[`scripts/check-leaf-abi.sh --cross`](mixed.md#test-the-raw-calling-convention-on-linux)
to test the extracted code with an LP64D C caller under QEMU. The pinned
mixed Coil compiler still lacks an RV64 backend for the rest of the
package.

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
  integer arguments and 96 KiB of local spills apply. A separate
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
  available integer registers, then stack slots.

## Opting into Zba for scalar indexing

Use `generate(new Zba(), f)` or `generate_graph(new Zba(), g)` for
LP64D code targeting RV64IMFD plus Zba 1.0. For a custom graph compiler,
`zba_machine()` enables the same selection. The ordinary `riscv64` and
`riscv64+v` targets keep their original ISA requirements.

For example, this ELF object exports `int64_t lookup(const int64_t *, int64_t)`.
The object records the ISA requirement even when a particular function
contains no scaled accesses.

```coil
use armature::Artifact;
use armature::builtins::ElfTarget;
use armature::elf::typed_for;
use armature::graph::{Graph, generate_graph_artifact};
use armature::ir::{Binary, Error, Function, Node, Width, generate_artifact};
use armature::rv64::Zba;

fn function(Function f) -> Result<Artifact, Error> {
    return generate_artifact(new Zba(), f);
}

fn graph(Graph g) -> Result<Artifact, Error> {
    return generate_graph_artifact(new Zba(), g);
}

fn main() {
    let target = ElfTarget::new(243, 4, 4, function, graph);
    target.attributes = Some((".riscv.attributes", 0x70000003, new Zba().attributes()));
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let shift = f.push(Node::Const(w, 3));
    let index = f.push(Node::Apply(Binary::Shl, 1, shift));
    let address = f.push(Node::Apply(Binary::Add, 0, index));
    f.output = f.push(Node::Load(w, address));
    let object = typed_for(target, "lookup", f)?;
}
```

A single-use `base + (index << n)` next to a scalar load or store can use
`sh1add`, `sh2add` or `sh3add` for scales 2, 4 or 8. The operation uses
the full 64-bit index. Scale 1 uses ordinary addition. The signed low
12 bits of the displacement fit in the memory instruction. Larger offsets
need extra instructions. This selection adds no bounds or alignment checks.

The Zba backend uses scalar vector lowering. It is a separate library
backend without a target string or compiled-body cache profile. Check Zba
support on the execution CPU before running the resulting code.

## Opting into the vector extension

Use `Rv64::with_v()` only when the deployment environment supports
RISC-V V 1.0, including vector floating point, with VLEN at least 128
bits. The OS must enable vector state for the process. The compiler
does no runtime feature detection. `Rv64::baseline()`, `new Lp64d()`
and `linux_elf("riscv64")` keep using scalar instructions.

To compile several graphs into one movable code buffer, create an
`armature::image::Module` with `Module::rvv()`, add each graph with
`graph(name, body)?` and call `closed_text()?` for bytes and entry offsets.
The [C text API](handoff.md#copy-position-independent-text-from-c) selects
the same profile with `riscv64+v`. Use `Module::new(Native::Lp64d)` or
`riscv64` for the scalar fallback. Use `plan` or `debug_plan` to keep the ISA
requirement with a loadable image. The [Linux JIT](jit.md#select-risc-v-vectors-on-linux)
checks for V support before publishing or lending an entry. For unwind
tables, construct the module with `Module::rvv_unwind()`.

The following example adds two arrays of four 32-bit words. Both raw
code and the linkable object use the selected feature profile. The C
signature is `uint32_t *add4(uint32_t *out, const uint32_t *a, const uint32_t *b)`.

```coil
use armature::builtins::riscv64_elf;
use armature::elf::typed_for;
use armature::ir::{Binary, Function, Node, Width};
use armature::rv64::Rv64;
use armature::vector::{Kernel, Shape, Step, generate};

fn main() {
    let cpu = Rv64::with_v();
    let k = Kernel::new(Shape::I32x4, 2);
    k.output = k.push(Step::Apply(Binary::Add, 0, 1));
    let bytes = generate(cpu, k)?;
    let f = Function::new(k.signature(), Width::I64);
    f.output = f.push(Node::Vector(k, [0, 1, 2]));
    let object = typed_for(riscv64_elf(cpu), "add4", f)?;
}
```

Use the same CPU with `ir::generate` and `graph::generate_graph` or
pass `riscv64_elf(cpu)` to `Module::with_target`. For [stack walking](modules.md#linux-stack-walking),
use `armature::elf::Module::rvv_unwind()` to keep the V profile, ELF
attributes and exception cleanup rules together. This also supports
[managed releases on unwind](handoff.md#handle-cleanup-on-unwind-122).
Run `scripts/check-typed-unwind.sh --cross` after building the shared
library to exercise the generated landing pads under QEMU. The [Coil archive
driver](coil.md#reduce-an-integer-vector) accepts `riscv64+v` with
`--unwind-tables`. The vector example
also accepts an explicit profile on its command line.

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/vector.coil -- riscv64+v > vector.o
```

The default [vector kernel](vectors.md) interface reads and writes 16-byte buffers. The
encoder uses `vsetivli` with LMUL 1 and the exact lane count, so even
on wider machines a four-word operation touches four words. The vector
registers are independent of scalar floating-point values. The allocator
uses v1–v29, reserving v0 for masks and v30–v31 for lane permutations.
[Per-lane integer shifts](vectors.md#per-lane-integer-shifts) use
`vsll.vv`, `vsrl.vv` and `vsra.vv` with counts masked by the hardware.
Excessive register pressure selects the scalar fallback.

To pass fixed 16-byte C vectors by value, use
[`as_i128`](vectors.md#calling-a-kernel-with-i128-values) with either
CPU profile. LP64D passes each input as a pair of integer words and
returns the result in a0 and a1. This keeps scalable vector registers
out of the signature. Callers must treat vector registers, VL and VTYPE
as volatile.

Both profiles use LP64D ELF flags. Use `readelf -A vector.o` to check
`.riscv.attributes` for the 16-byte stack alignment and architecture.
The baseline declares RV64IMFD. The V profile also declares V 1.0 and
a minimum vector length of 128 bits, even when individual kernels fall
back to scalar code. These tags help linkers merge ISA requirements.
Check CPU support before calling a V object. For runtime dispatch, keep
baseline and V functions in separate modules. Raw code bytes and the
low-level `wrap_with_flags` helper carry no architecture tags.

## Verification

The linked C fixture selects RV64IMFD with LP64D explicitly. F and D
allow the compiler to use the double-float calling convention. These
tests run in Unicorn and cannot assume optional extensions
such as Zba. Inspect the linked ISA attributes with
`readelf -A target/riscv64-linked`. The
[instruction check](differential.md#representable-limits) fails if an object
contains an instruction outside the extensions it declares.

Run `scripts/test.sh --cross` then `scripts/check-link.sh`. The suite
checks ELF metadata, executes integer and memory examples, compares
compiled Coil fixtures, exercises loops and stack copies, and links a
freestanding C caller. A separate stress function keeps 514 values live
while a callback checks I32 arguments in all eight registers and two
stack slots. Use `scripts/check-encodings.sh` for instruction checks and
`scripts/differential.sh --count 48` for seeded graph tests.

For the optional V profile, run `scripts/check-rvv.sh` with Clang,
LLD, binutils, Python 3 and QEMU user mode (`qemu-riscv64`) installed.
It checks both profiles, compares machine code against Clang assembly,
and runs a freestanding C caller at VLEN 128, 256 and 512.

Use QEMU's `max` CPU with the desired `vlen` for tests linked with
the guest system libraries. A cross toolchain may ship an RVA23 libc
that uses Zcb and Zicond during startup, before calling generated code.
Check the final executable with `readelf -A` as well as the Armature
object. The freestanding tests keep the narrower `rv64,v=true` profile
to verify Armature's own V requirements independently.
