# Export several functions from one ELF object

Use `armature::elf::Module` when a translation unit contains several
C-callable functions. Choose the target once. The result is a little-endian
ELF64 relocatable object for that target, independent of the host.

```coil
use armature::Target;
use armature::elf::Module;
use armature::ir::{Binary, Function, Node, Width};

fn main() {
    let m = Module::new(Target::Aapcs64);
    let w = Width::I64;
    let add = Function::new([w, w], w);
    let sum = add.push(Node::Apply(Binary::Add, 0, 1));
    add.output = sum;
    let _ = m.function("word_add", add)?;

    let identity = Function::new([w], w);
    identity.output = 0;
    let _ = m.function("identity", identity)?;
    let object = m.finish();
}
```

A C caller declares these exports as `uint64_t word_add(uint64_t, uint64_t)`
and `uint64_t identity(uint64_t)`. Match each parameter and result to the
[ABI contract](calls.md#abi-contract).

## Adding definitions

- `m.function(name, f)` verifies and emits a [typed function](typed.md).
- `m.graph(name, g)` verifies and emits a [graph](blocks.md).
- `m.define_artifact(name, output)` accepts code and relocation records from
  `generate_artifact` or `generate_graph_artifact`. Treat the code bytes as
  immutable after insertion. The module copies the relocation records.
- `m.define(name, body)` accepts a relocation-free `Vec<byte>` from a
  compatible code generator. Supply instructions for the chosen ABI.
  The writer checks length only. It cannot verify instruction semantics.

Apply any optimization passes before adding the definition. The module
retains emitted code and symbol information, so you can release each
function's IR immediately. Each method returns `Result<int, Error>` with
a zero-based definition index on success. A rejected definition consumes
neither its name nor an index. As well as IR errors, handle these cases.

| Error | Cause |
| --- | --- |
| `BadSymbol` | Empty name or embedded NUL |
| `DuplicateSymbol` | A previous definition has this name |
| `BadRelocation` | Wrong architecture, misaligned, overlapping, unordered or out-of-bounds patch |
| `BadBody` | Empty code or AArch64 or RV64 code whose size is not a multiple of four |

`m.finish()` returns the object bytes. It exports global function symbols
in definition order and aligns each start to 16 bytes. Padding is excluded
from symbol sizes. Calling finish again without changes produces identical
bytes. [Named calls](calls.md) can refer to definitions in either order.
The writer resolves names when finishing the module and emits one undefined
symbol per remaining name in first-use order. The linker resolves those
imports. Objects with no fixups omit `.rela.text`.

## Code and relocation records

`armature::Artifact` holds `bytes` and a vector of `armature::Relocation`
records in increasing patch order. Each record has a function-relative byte
`offset`, a `RelocKind`, a `symbol` string and a signed `addend`. The ELF
writer adjusts offsets for each function's position and alignment in `.text`.
Other consumers can process the same records independently.

| Kind | Patch site | ELF relocation | Addend emitted |
| --- | --- | --- | --- |
| `X86Call32` | Four bytes after the call opcode | `R_X86_64_PLT32` | −4 |
| `ArmCall26` | BL instruction | `R_AARCH64_CALL26` | 0 |
| `RvCallPair` | AUIPC followed by JALR | `R_RISCV_CALL_PLT` | 0 |

Only execute the code after all patches have been resolved. The byte-only
`generate` and `generate_graph` helpers return `Error::UnresolvedRelocations`
when the output needs patching.

## Build and link the example

[examples/module.coil](../examples/module.coil) exports two mutually recursive
functions, `walk` and `step`, alongside three arithmetic functions. Link
with [tests/module.c](../tests/module.c) to supply `external_mix`.
To build the object for AArch64 and inspect the exports, run

```sh
coil --root src --root ../coil-stdlib/src examples/module.coil -- aarch64 > words.o
readelf -Wrs words.o
```

Use a linker for the selected target. The following commands build the
test objects, link the [freestanding C caller](../tests/module.c) for all three
targets and run the resulting executables under Unicorn. The second script
uses Clang and LLD by default. To use Zig instead, set `ZIG` to the path
of its executable.

```sh
scripts/test.sh --cross
scripts/check-link.sh
```

The test executable enters at `run_module` with registers and a return
address supplied by the emulator. For a normal application, link the object
with your program's usual startup files and runtime.

## Custom targets

Call `Module::with_target(format)` with an
`armature::builtins::ElfTarget`. Construct it with the ELF machine number,
unsigned 32-bit flags, instruction size in bytes, a function compiler and
a graph compiler. Use 1 for variable-length instructions. The size must
be positive and divide the 16-byte function alignment. Invalid descriptors
return `BadMachine`, `BadFlags` or `BadAlignment` before accepting bodies.

Each compiler receives a `Function` or `Graph` and returns
`Result<armature::Artifact, armature::ir::Error>`. Have the callbacks verify their
input through `generate_artifact` and `generate_graph_artifact` with your backend.
The module snapshots the descriptor at construction. As with built-in
targets, raw definitions must already match the ABI and be relocation-free.
See [adding a native target](targets.md) for the shared lowering interface.
