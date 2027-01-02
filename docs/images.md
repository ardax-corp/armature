# Link a flat image

Use `armature::image::Module` to place generated code and data at a known
address. Targets include FreeBSD on x86-64 and ARM64,
macOS on Intel and Apple Silicon, Windows x64 and ARM64,
and Linux System V x86-64, AAPCS64, LoongArch64 LP64D and RV64 LP64D with or without V.
The compilation host can differ from the target. The result is a byte vector
for an embedding application or a static linker script. For an executable
with a system loader, use the
[object writers](modules.md).

For FreeBSD, preserve the full `plan.machine()` value. The loader uses
`0x9003e` for amd64 and `0x900b7` for arm64, combining the OSABI in the
upper bits with the ELF machine number to distinguish compatible CPUs
running different operating systems.

For RISC-V, choose `Module::new(Native::Lp64d)` for scalar code or
`Module::rvv()` for V 1.0. Both report ELF machine 243. Preserve
`plan.requires_rvv()` alongside any serialized bytes so the receiving
process can check the ISA before execution. Raw artifacts and framed
artifacts supplied by the host must match the selected profile.
`define_compiled` checks the profile of a compiled body automatically.
For [optional scalar instructions](cpu-features.md) also preserve
`plan.required_features().mask()`, which `Features::from_mask` reads back.
The [Linux JIT](jit.md#select-risc-v-vectors-on-linux) checks the plan
against the current thread. Cross-compilation and linking need no probe.

For Windows x64, choose `Module::windows_x64()`. To select a backend by
name, pass a spec for `x86_64-windows` or `aarch64-windows` and an unwind flag to
`Module::for_target(spec, unwind)?`. The flag controls Linux and macOS
DWARF tables. For [macOS loading](jit.md#macos), choose `x86_64-macos` or
`aarch64-macos` and use the destination page size.
Windows always includes unwind data for typed functions, graphs and
compiled bodies. Use `define_artifact` only for genuine Win64 leaves that
leave the stack and nonvolatile registers unchanged. For an artifact
using Armature's x64 RBP frame or ARM64 FP/LR frame, use `define_frame_artifact`. It checks
the prologue. The caller guarantees the rest of the frame contract.
See [Windows x64](jit.md#windows-x64) or [Windows ARM64](jit.md#windows-arm64) for registration and retirement.

## Compile and bind

The following program emits an AArch64 function that calls an external
`int64_t step(int64_t)`. It assumes the image starts at 0x40000000 and
the host has placed `step` at 0x200000000. Replace these addresses with
the ones in your target address space.

```coil
use armature::builtins::Native;
use armature::image::Module;
use armature::ir::{Function, Node, Width};
use collections::map::HashMap;

fn main() {
    let m = Module::new(Native::Aapcs64);
    let w = Width::I64;
    let f = Function::new([w], w);
    f.output = f.push(Node::Direct("step", [0], w));
    let _ = m.function("apply", f)?;
    let plan = m.plan(4096)?;
    let imports: HashMap<string, int> = HashMap::new();
    let _ = imports.insert("step", 0x200000000);
    let base = 0x40000000;
    let entry = base + plan.offset("apply")?;
    let bytes = plan.link(base, imports)?;
}
```

1. Define functions with `function` or `graph`. The returned integer is
   a definition index. Use `declare` for an explicit signature check.
   Local forward calls are resolved when creating the plan. For handwritten
   target code use `define_artifact` with the same ABI and relocation
   templates as the built-in emitters.
2. Add any static data using `data(name, bytes, alignment, writable)`,
   `zeroed(name, size, alignment)` or
   [data_with_pointers](modules.md#export-static-data). Offsets returned
   while adding data are relative to their storage class.
3. Call `plan(page)` after adding definitions. Choose a power of two
   of at least 4096 matching the target's page granularity. The plan
   captures a snapshot. Later module changes require a new plan.
   `plan.offset(name)` returns an image-relative byte offset for a
   defined function or data symbol.
4. Resolve each name in `plan.imports()` to an explicit positive address
   compatible with the target ABI. Use an empty map for a self-contained
   image. Local definitions always take precedence. The linker does no
   host symbol lookup and cannot verify the type of an external address.
5. Choose a nonnegative page-aligned base and call `plan.link(base, imports)`.
   This returns exactly `plan.size` bytes. Alternatively, reserve and zero
   `plan.size` bytes and copy only the bytes from
   `plan.link_prefix(base, imports)`. The prefix omits trailing zero storage
   and padding. Bind again if the base or any imported address changes.

A caller using the [generic object interface](targets.md) can construct
a `Session` around the module and call
`armature::image::image_writer(session, page, base, imports)`.
The resulting `ObjectWriter` shares the session's definitions.
`writer.code.finish()?` returns the complete image. Use
`session.writer.plan(page)?` for offsets or a different binding.

## Placement

Each range is half-open. Empty ranges are valid.

| Offsets | Contents | Final permissions |
| --- | --- | --- |
| 0 to `plan.readonly` | Function bodies and import jump stubs | Read and execute |
| `plan.readonly` to `plan.writable` | Global offset table and constants | Read only |
| `plan.writable` to `plan.size` | Initialized data followed by zero storage | Read and write |

For static placement, split the bytes at the two boundaries. The
[test assembly](../tests/image.S) uses three `.incbin` directives.
The image contains no file headers, symbol table, entry trampoline or
unwind registration. Keep the plan or export a list of offsets alongside
the bytes. For native execution, the [JIT loader](jit.md) handles
permissions and instruction cache synchronization.

## Bind into existing storage

Use `plan.entry(name)` for a local function offset and `plan.offset(name)`
for a general symbol offset. For a local data definition,
`let (offset, length, writable) = plan.data_range("count")?;` gives its
image-relative offset, exact size in bytes and final write permission.
The range excludes alignment padding. It covers the entire declared
size of zero-filled storage even when `link_prefix` omits those bytes.
The lookup rejects functions, imports and missing names. To access the
contents of a live mapping, use [a scoped data borrow](jit.md#access-named-data).

`plan.machine()` returns the Linux ELF machine number, the Mach CPU type
(`0x01000007` for Intel or `0x0100000c` for Apple Silicon), or a Windows COFF
machine number (`0x8664` for x64 or `0xaa64` for ARM64). The loader checks this before reserving memory.
`plan.page_size()` returns the alignment used for layout.
Leave the published boundaries unchanged. `plan.validate()` rejects edits.

With `--allow-memory`, call
`armature::image_memory::link_into(plan, base, imports, destination, capacity)`
to avoid allocating a second image. Supply exclusive, zero-filled writable
storage of at least `plan.size` bytes disjoint from the inputs. Addresses
are bound for the final `base`, which may differ from the staging address
`destination`. All bindings are checked before the first write. Trailing
zero pages remain untouched. Custom loaders must enforce page permissions,
synchronize caches and keep imports alive. For Linux and macOS unwind plans,
the offset of a terminated DWARF
frame table is available from `plan.frame_offset()`. A zero offset means
there is no table. Custom loaders own registration and deregistration.
Use [explicit frame rules](modules.md#unwind-through-hand-written-code)
for raw artifacts. When an unwind plan needs import stubs, one frame
record covers their entire range. These tail jumps leave the stack and
return address untouched and add no function IDs to the debug plan.

## Relocations and limits

The plan patches local PC-relative calls directly and shares a 16-byte
jump stub among all calls to the same external function. An address
reference to that function produces its real address. Each referenced
symbol needs at most one eight-byte global offset table slot. The plan
patches the instructions once. Binding writes absolute addresses into
the table and pointer initializers, leaving the instruction bytes unchanged.

Use the built-in [relocation encodings](modules.md) with their original
opcode and addend. A direct x86-64 LEA requires a local destination.
Custom ELF relocations are unsupported. Image size including page padding
must be below 2 GiB. The target's branch range still applies between a call
and its destination or stub, including the AArch64 BL range. Base plus
size and all adjusted pointers must fit nonnegative signed 64-bit values.
An empty module, invalid alignment, unreachable target, missing import or
malformed relocation returns an error. Only use trusted artifacts.

## Run the example

From the repository root, run `scripts/check-image.sh` with Coil, Clang
and LLD. Add `--cross` with QEMU user mode installed to include AArch64
and RV64. The [example](../examples/image.coil) emits an image for two
placements, both calling a host function at 8 GiB. The
[C harness](../tests/image.c) verifies address identity, repeated calls,
constant reads and writes to initialized and zero-filled data.
