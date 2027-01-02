# Export several functions from one object

For [macOS x86-64](#macos-x86-64) or [Apple Silicon](#apple-silicon), select the Mach-O module below.
For [Windows x64](#windows-x64) and [ARM64](#windows-arm64), select the COFF module.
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

## Select a target at runtime

Use `armature::targets::open_target(name, tables)` to emit typed functions
and graphs through a single interface. Each call creates an independent
object. The name fixes the ABI, instruction set and file format regardless
of the host. Pass `true` for system unwind tables. Windows always emits them
for typed definitions.

| Target name | ABI | Object |
| --- | --- | --- |
| `x86_64` | Linux System V | ELF64 |
| `aarch64` | Linux AAPCS64 | ELF64 |
| [`loongarch64`](#loongarch64-linux) | Linux LoongArch LP64D | ELF64 |
| `riscv64`, `riscv64+v` | Linux LP64D, [optional vector extension](riscv64.md#opting-into-the-vector-extension) | ELF64 |
| `x86_64-macos` | macOS x86-64 | Mach-O |
| `aarch64-macos` | Apple arm64 | Mach-O |
| [`x86_64-freebsd`](#freebsd) | FreeBSD System V | ELF64 |
| [`aarch64-freebsd`](#freebsd) | FreeBSD AAPCS64 | ELF64 |
| [`aarch64-linux-android`](#android) | Android arm64-v8a | ELF64 |
| [`x86_64-linux-android`](#android) | Android x86_64 | ELF64 |
| [`aarch64-apple-ios`](#ios-device-and-simulator) | Apple arm64 device | Mach-O |
| [`aarch64-apple-ios-sim`](#ios-device-and-simulator) | Apple arm64 simulator | Mach-O |
| `x86_64-windows` | Windows x64 | COFF |
| [`aarch64-windows`](#windows-arm64) | Windows ARM64 | COFF |

Add [optional CPU features](cpu-features.md) to a Linux name, as in `x86_64+popcnt`.

```coil
use armature::targets::{Emitter, open_target};
use armature::ir::{Error, Function, Width};

fn emit_identity(Emitter output) -> Result<Vec<byte>, Error> {
    let w = Width::I64;
    let f = Function::new([w], w);
    f.output = 0;
    let _ = output.function("identity", f)?;
    return output.finish();
}

fn main() {
    let output = open_target("aarch64-macos", true)?;
    let bytes = match emit_identity(output) {
        Ok(data) => data,
        Err(_) => {
            raise "cannot emit identity";
        },
    };
}
```

To add named writer factories from a separate package, use a
[target registry](targets.md#registering-a-target-by-name).

To inspect capabilities and validate deployment settings, use the
[native target model](targets.md#native-target-model).
When lowering depends on the destination, parse the name once with
`TargetSpec::parse(name)?`. Inspect the resulting spec before calling
`spec.open(tables)?`. This opens the same writer as `open_target(name, tables)?`.
You can also select a platform ABI directly. This example enables RISC-V V
and requests unwind tables.

```coil
use armature::features::Features;
use armature::targets::{PlatformAbi, TargetSpec};

fn main() {
    let spec = new TargetSpec(PlatformAbi::LinuxLp64d, true, Features::none(), None);
    let output = spec.open(true)?;
    let isa = spec.isa();
    let format = spec.format();
    let native_loads = spec.unaligned_integers();
}
```

The `abi` field fixes the instruction set and object format. Choose
`LinuxSystemV`, `LinuxAapcs64`, `LinuxLp64d`, `LinuxLoongArch64`, `MacX86_64`, `AppleArm64` or
`WindowsX64` from `PlatformAbi`. The second constructor argument sets
`riscv_v`. Opening a non-RISC-V target with this feature enabled fails.
The third selects [optional scalar instructions](cpu-features.md) on Linux, macOS or Windows.
The fourth is an optional `Deployment`. Use `Some(Deployment::FreeBsd)` for FreeBSD and `Some(Deployment::Android)` for Android.
For iOS, wrap the previous `IosDeployment` in `Deployment::Ios` or use
`TargetSpec::ios_arm64`. The old `spec.ios` field is now `spec.ios()`.
Pass `None` for Linux, Windows and macOS. Prefer
`TargetSpec::baseline(abi)` for the default platform without extensions.
Use `os()` and `environment()` to distinguish deployments that share an ABI.
`linux_abi()` returns the optional `Native` value for Linux record layout
helpers. Use `elf_abi()` for shared Linux, FreeBSD and Android calling conventions.
Use `unaligned_integers()` to decide whether ordinary memory can
use unaligned 8-, 16-, 32- and 64-bit integer accesses. It gives no
atomicity guarantee and excludes device memory.

Pass an `Emitter` to frontend code as above. Call `declare(name, params, result)`
to check an external prototype, `function(name, f)` or `graph(name, g)` to
compile each definition and `finish()` to serialize the object. Run any
[IR passes](typed.md#validate-and-optimize) before submitting each body. Function and graph
IDs share one sequence starting at zero. For source positions, match
`output.lines` and use the returned `LineWriter`'s `call_sites(id)` or
`symbol_sites(id)` to locate instructions. Use
`finish_debug(rows)` in place of ordinary finalization. All built-in targets
supply this capability.

Custom writers providing source maps construct
`new LineWriter(call_sites, finish_debug, symbol_sites)`. The third callback
is required and has the same signature as the first. Targets without
symbol address instructions can pass `call_sites` for both.

To plug in another target, pass your configured ELF module to
`from_elf(module)`, or construct `new Emitter(declare, function, graph,
finish, lines)` with your own callbacks. The first three return
`Result<bool, Error>`, `Result<int, Error>` and `Result<int, Error>`.
The last callback returns `Result<Vec<byte>, Error>`. Supply `None` for
`lines` when source maps are unavailable. Share one mutable writer across
all callbacks. Coil closure captures copy ordinary values, so the built-in
wrappers capture a shared owner. Keep a separate owner per object, including
its symbols and frame data. No changes to the built-in name list are
required to pass your own emitter to the same frontend.

## Compile functions independently

Use [examples/compiled.coil](../examples/compiled.coil) to build a caller
and callee concurrently. Run `scripts/check-compiled.sh` to compare the
objects with direct emission on all seven target profiles and execute the
x86-64 Linux result. Add `--cross` for AArch64 and RV64 Linux execution
with cross GCC and QEMU.

### Compile a list of graphs

For graphs you already have, collect the definitions in a
`Vec<(string, Graph)>` in source order. Create a writer with
`spec.open_compiled(tables)?` and pass
`armature::parallel::define_all(spec, tables, workers, jobs, writer.define_compiled)?`
the same spec and unwind flag. The result counts definitions added to the
writer. Finish the module as usual with `writer.object.code.finish()?`.
See the `--batch` path in the example.

The thread budget must be positive and includes the assembling thread.
One thread compiles in place. Larger budgets send bounded groups of
graphs to workers. If a thread cannot start, the caller handles the
remaining work. Each callback runs on the assembling thread, so it can
record source maps or collect a body's sites alongside the returned ID.
If compilation or installation fails, earlier successful definitions
remain installed and no later definition is submitted. To discard even
those earlier definitions, drop the writer.

### Optimize and compile on the same worker

For unoptimized input, call
`armature::parallel::define_scalar(spec, tables, workers, jobs, false, true, writer.define_compiled)?`
in place of `define_all`. See the [benchmark](parallel-scalar.md) for
a comparison with serial optimization.

The two switches select private slot promotion and final block scheduling,
respectively. Each worker runs the checked [scalar graph passes](pipeline.md),
optionally calls `armature::loops::reorder`, then emits the function. A
single worker follows the same steps on the calling thread. The caller
receives bodies in input order, including the surviving site keys and
unwind information. Input graphs and their logs are left intact. The same
prefix and error rules as `define_all` apply to invalid graphs.

Use [`Cache.define_scalar`](cache.md#skip-scalar-passes-on-a-hit) to skip
these passes on unchanged functions. Use `define_all` for already
optimized graphs. If you need to inspect the
transformed graph, compute cache keys from it or use custom passes, run
those passes before submission or build your own worker pool.

For your own worker pool, send `armature::portable::freeze(graph)` to a
worker. The resulting `Snapshot` retains local IDs, block order, operands
and site keys. Call `snapshot.thaw()` on the worker to obtain a graph with
fresh logs before running passes. Snapshots are in-memory values and
preserve malformed inputs for ordinary compiler diagnostics.

### Compile inside a worker

1. Parse a `TargetSpec` and choose whether to emit unwind tables. Create
   one `writer = spec.open_compiled(tables)?` on the thread assembling the module.
2. On each worker, build a graph and run any optimization passes first.
   Call `armature::compile_unit::compile(spec, tables, graph)?` to get an
   `armature::compiled::Body`. Return that value to the assembling thread.
   A graph can contain shared log handles, so send the inputs needed to
   build it to the worker. Keep the writer on its original thread.
3. In source order, call `writer.define_compiled(name, body)?`. Use the
   returned function ID for debug records. Add ordinary functions and
   data through `writer.object` in the same order as a sequential build.
   Finish with `writer.object.code.finish()?`. Join every worker even
   if an earlier function failed.

ELF, Mach-O, COFF and `image::Module` also expose
`define_compiled(name, body)` directly. Match the ABI, features and
unwind mode at both ends. Windows always emits unwind records. Darwin
workers return `Unwind::CompactCfi(saved, rules)` for framed bodies. Mach-O
uses the compact frame with the saved registers, and the JIT uses the
per-instruction DWARF rules.
Linux flat images support the RV64 V profile with explicit opt-in.
An incompatible body, duplicate
definition or signature conflict does not consume an ID. The module checks
both the function signature and its named calls. Reuse a body in multiple
modules or under multiple names. Giving the definition a new name leaves
symbol references inside it unchanged, including recursive calls.

To rename references before installation, call `body.rebind(resolve)?`.
Supply a pure `fn(string, bool) -> string` that accepts the original symbol
and a flag indicating a direct call (`true`) or a symbol address (`false`).
Return the original name to keep a reference. The resolver may run several
times for one name, including once for its call declaration. Calls mapped
to one name must have compatible signatures. Empty names and names containing
a NUL byte are rejected. The returned body keeps all code bytes, unwind
rules and site offsets. The original body remains available for reuse.

Use `params()`, `result()`, `platform()` and `unwind()` to inspect a body.
`artifact()` gives the code and named relocations alone. Keep the full
body for typed installation. All site offsets are byte offsets from entry.

- `call_sites()?` yields instruction offsets and names for direct calls.
  `symbol_sites()?` also includes symbol addresses. Both read the relocations
  on demand.
- `indirect_sites()` yields each annotated key and the call instruction
  offset. `trap_sites()` yields each key and the exclusive end offset.
  Use `spec.trap_offset(end)` for the trap instruction itself.
  Each list combines all logs of its kind in emission order, retaining
  repeated keys. Choose distinct keys if the original logs must be
  distinguished. Compilation leaves the graph's own logs untouched.

For a custom backend, use `compile_unit::compile_with(key, lower, graph)?`
and `body.install(unit, name, Platform::Custom(key), false)?`. The nonempty
key must identify the ABI, features and code conventions. For DWARF,
pass `Platform::Custom(key)`, the lowering callback, its fresh `Frames`
and the graph to `compile_unit::compile_dwarf`. Install with
`body.install_dwarf(unit, frames, name, Platform::Custom(key))?` using
the destination's matching frame table. Custom backends are responsible
for compatible initial frame rules and truthful keys. No callback or
mutable trace travels with the result.

## Mix typed code, raw code and data

Call `armature::targets::open_object(name, tables)?` or
`spec.open_object(tables)?` for a single `ObjectWriter` covering all three
object formats. Its `code` field is an ordinary `Emitter`. You can pass that
field to a frontend before adding data. Both handles see the same definitions.

```coil
use armature::targets::{ObjectWriter, open_object};
use armature::ir::{Error, Function, Node, Width};

fn emit_counter(ObjectWriter object) -> Result<Vec<byte>, Error> {
    let code = object.code;
    let read = Function::new(Vec::new(), Width::I64);
    let ptr = read.push(Node::Address("counter"));
    read.output = read.push(Node::Load(Width::I64, ptr));
    let _ = code.function("read_counter", read)?;
    let _ = object.zeroed("counter", 8, 8)?;
    return code.finish();
}

fn main() {
    let object = open_object("aarch64-macos", true)?;
    let bytes = match emit_counter(object) {
        Ok(data) => data,
        Err(_) => {
            raise "cannot emit counter";
        },
    };
}
```

| Operation | Return value on success |
| --- | --- |
| `object.data(name, bytes, alignment, writable)` | Offset within read-only or writable data |
| `object.data_with_pointers(name, bytes, alignment, fields)` | Offset within writable data, including [pointer relocations](#initialize-pointer-fields) |
| `object.zeroed(name, size, alignment)` | Offset within zero-filled storage |
| `object.define(name, bytes)` | Function ID for relocation-free machine code |
| `object.define_artifact(name, artifact)` | Function ID for machine code with relocation records |

All five operations return `Result<int, Error>`. Raw and typed functions share
the same ID sequence. Data offsets are in bytes and do not consume function
IDs. All definitions share a symbol namespace. Use `object.code.finish()?`
or the emitter's `LineWriter` to take a snapshot. Raw code must match the
destination ABI. Raw definitions bypass automatic unwind records.

For [vector callbacks](vectors.md#calling-a-c-function-pointer-with-vectors)
use `spec.open_framed(tables)?`. Its `object` shares definitions, symbols
and frame records with the adapter generator. The ordinary `ObjectWriter`
constructor is unchanged. The low-level `define_frame` callback accepts
only code using the platform's standard frame prologue and epilogue.
ELF generators must begin the shared trace and record frame transitions
before committing the definition. Use `object.define` for raw leaf code.

To wrap a configured module, use `object_from_elf`, `object_from_macho`
or `object_from_coff` from `armature::targets`. For a custom format,
construct `new ObjectWriter(code, data, data_with_pointers, zeroed, define_artifact)`
with callbacks sharing one writer. The `define` method supplies an empty
relocation list to `define_artifact`. Frontends that only need typed code
can keep using `open_target`, `from_elf`, `from_macho` or `from_coff`
without allocating these extra callbacks.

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
| `SignatureMismatch(name)` | A typed definition, declaration or named call disagrees with an earlier signature |
| `BadRelocation` | Wrong architecture, misaligned, overlapping, unordered or out-of-bounds patch |
| `BadBody` | Empty code or AArch64 or RV64 code whose size is not a multiple of four |

`m.finish()` returns the object bytes. It exports global function symbols
in definition order and aligns each start to 16 bytes. Padding is excluded
from symbol sizes. Calling finish again without changes produces identical
bytes. [Named calls](calls.md) can refer to definitions in either order.
The writer resolves names when finishing the module and emits one undefined
symbol per remaining name in first-use order. The linker resolves those
imports. Objects with no fixups omit `.rela.text`.

## Export static data

ELF, Mach-O and COFF modules can define storage alongside functions or on their own.
Choose the target byte order and encode the bytes before adding them.
For example, the following module exports a four-byte counter initialized
to 5, a constant byte table and a zero-filled 64 KiB buffer.

```coil
use armature::Target;
use armature::elf::Module;

fn main() {
    let m = Module::new(Target::SystemV64);
    let initial: Vec<byte> = [5, 0, 0, 0];
    let table: Vec<byte> = [7, 11, 13];
    let _ = m.data("counter", initial, 4, true)?;
    let _ = m.data("lookup_table", table, 32, false)?;
    let _ = m.zeroed("workspace_bytes", 65536, 64)?;
    let object = m.finish();
}
```

| Method | ELF section | C declaration for this example |
| --- | --- | --- |
| `data(name, bytes, alignment, true)` | Writable `.data` | `extern uint32_t counter;` |
| `data(name, bytes, alignment, false)` | Read-only `.rodata` | `extern const uint8_t lookup_table[3];` |
| `zeroed(name, size, alignment)` | Writable `.bss` | `extern uint8_t workspace_bytes[65536];` |

For Windows or macOS choose the corresponding module constructor and
use `m.finish()?` to handle format limits. The same calls produce the
following native sections. Armature adds the Darwin C symbol prefix.

| Storage | Mach-O | COFF |
| --- | --- | --- |
| Writable bytes | `__DATA,__data` | `.data` |
| Constant bytes | `__TEXT,__const` | `.rdata` |
| Zero-filled bytes | `__DATA,__bss` | `.bss` |

COFF section lengths and this writer's Mach-O segment span must fit
in 32 bits, including virtual storage. Both writers return
`Error::Unsupported` at finish if those limits are exceeded.

Both methods return the byte offset within their respective section. Each section
starts at offset zero and uses the largest requested alignment. Supply a
power of two from 1 through 4096 bytes. Invalid alignment returns
`InvalidAlignment(index, alignment)`, where the index counts earlier
definitions in that section. An empty initializer, nonpositive size or
section size overflow returns `BadBody`. Treat initializer bytes as
immutable after insertion. Zeroed objects occupy memory at load time
without storing their contents in the file.

Data shares the symbol namespace with functions, declarations and
named call targets. Reserve distinct names. A call relocation aimed
at data returns `BadRelocation`. Adding storage leaves function IDs
unchanged, including for `finish_debug` and unwind tables.

## Take the address of a symbol

`Node::Address(name)` returns the address of a global or function as
an I64. Pass a C symbol name without any platform prefix. The symbol
can be defined later in this module or supplied by the linker. The
example below exports `uint32_t read_counter(void)` and its counter.

```coil
use armature::Target;
use armature::elf::Module;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::new(Target::SystemV64);
    let read = Function::new(Vec::new(), Width::I32);
    let ptr = read.push(Node::Address("counter"));
    read.output = read.push(Node::Load(Width::I32, ptr));
    let _ = m.function("read_counter", read)?;
    let _ = m.zeroed("counter", 4, 4)?;
    let object = m.finish();
}
```

The address itself has no side effects. Optimization may remove an
unused address and its linker reference. A load or store through the
address must match the storage size, alignment and write permissions.
Use `Node::Indirect` with the correct prototype for a function pointer.
The verifier checks the name but cannot infer a pointee type or verify
the signature of an indirect call against the linked definition.

The Linux and macOS targets load through the global offset table (GOT).
Windows x64 uses RIP-relative LEA for symbols in the linked image. Use
an import thunk for a function supplied by a DLL. Imported DLL data and
thread-local addresses are outside this API. To initialize a pointer in
static storage, use [data_with_pointers](#initialize-pointer-fields).

The [complete example](../examples/data.coil) reads an external increment,
updates two module globals, calls a [C function](../tests/data.c) and
returns addresses of a constant table and a function. It uses the same
driver for every [target name](#select-a-target-at-runtime). Run it on Linux
x86-64 with these commands.

```sh
mkdir -p target
coil --fold-calls off --root src --root ../coil-stdlib/src examples/data.coil -- x86_64 > target/data.o
cc -DNATIVE_TEST tests/data.c target/data.o -o target/data-test
target/data-test
```

## Initialize pointer fields

Call `m.data_with_pointers(name, bytes, alignment, fields)?` to define a
writable record or table containing native pointers. For example, this
ELF object exports a C variable declared as `extern const unsigned char
*cursor;`. Its initial value points at the second byte of `values`.

```coil
use armature::Target;
use armature::elf::Module;
use armature::data::Pointer;

fn main() {
    let m = Module::new(Target::SystemV64);
    let initial: Vec<byte> = [0, 0, 0, 0, 0, 0, 0, 0];
    let fields: Vec<Pointer> = [new Pointer(0, "values", 1)];
    let _ = m.data_with_pointers("cursor", initial, 8, fields)?;
    let values: Vec<byte> = [7, 11, 13];
    let _ = m.data("values", values, 1, false)?;
    let object = m.finish();
}
```

Each `new Pointer(offset, symbol, addend)` asks the linker to put the
symbol address plus a signed byte displacement into an eight-byte field.
The offset is relative to the beginning of this initializer. Symbols can
refer to functions, globals, the record itself or another object file.
For a function pointer, use a zero addend and match the calling convention
and signature at the call site. To initialize a null pointer, leave its
bytes zero and omit it from the list.

Use a power-of-two alignment from 8 through 4096. List fields in ascending
offset order. Each field must be eight-byte aligned, entirely inside the
initializer, nonoverlapping and filled with zeros. An invalid field returns
`BadRelocation`. Empty or NUL-containing symbol names return `BadSymbol`.
The method snapshots the field list and returns the section-relative byte
offset of the record. A failed definition reserves neither space nor a name.

The same method works on macOS and Windows. All three writers put these
records in writable storage so the loader can relocate pointers. The
[linked record example](../examples/data.coil) combines a scalar tag, an
interior pointer, a zero-filled global, a function and an external variable.

## Checking call signatures

The first typed definition, named call or explicit declaration establishes
a symbol's parameter types in order and its result type. Each subsequent
use must match exactly. This includes forward calls, recursion and calls in
different graph blocks. `Bool` and `I32` are distinct even though both use
the same registers. Use an explicit conversion when required.

To check a call against an external C prototype such as
`double measure(float value, uint64_t scale)`, declare it before adding
the caller.

```coil
use armature::Target;
use armature::elf::Module;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::new(Target::SystemV64);
    let _ = m.declare("measure", [Width::F32, Width::I64], Width::F64)?;
    let f = Function::new([Width::I64, Width::F32], Width::F64);
    f.output = f.push(Node::Direct("measure", [1, 0], Width::F64));
    let _ = m.function("scaled", f)?;
    let bytes = m.finish();
}
```

`m.declare(name, params, result)` returns `Ok(true)` for a new signature
and `Ok(false)` for a matching repeat. It snapshots the parameter list.
An unused declaration adds no ELF symbol and takes no definition index.
If a definition fails, the module discards all signatures inferred from it.
The single-function and graph object helpers apply the same checks within
their one definition.

Armature cannot inspect external binaries, raw bodies supplied to
`define` or `define_artifact`, or function pointers. A declaration for a
raw body checks its typed callers only. Low-level artifact generators
and IR verification have no module symbol table.

## Code and relocation records

`armature::Artifact` holds `bytes` and a vector of `armature::Relocation`
records in increasing patch order. Each record has a function-relative byte
`offset`, a `RelocKind`, a `symbol` string and a signed `addend`. The ELF
writer adjusts offsets for each function's position and alignment in `.text`.
Other consumers can process the same records independently.

| Kind | Patch site | ELF relocation | Addend emitted |
| --- | --- | --- | --- |
| `X86Call32` | Four bytes after the CALL or JMP opcode | `R_X86_64_PLT32` | −4 |
| `ArmCall26` | BL or B instruction | `R_AARCH64_CALL26`, or `R_AARCH64_JUMP26` for B | 0 |
| `RvCallPair` | AUIPC followed by JALR | `R_RISCV_CALL_PLT` | 0 |
| `X86Got32` | RIP-relative MOV displacement | `R_X86_64_GOTPCREL` | −4 |
| `X86Address32` | RIP-relative LEA displacement | `R_X86_64_PC32` for raw artifacts | −4 |
| `ArmGotPair` | ADRP followed by LDR | `R_AARCH64_ADR_GOT_PAGE` and `R_AARCH64_LD64_GOT_LO12_NC` | 0 |
| `RvGotPair` | AUIPC followed by LD | `R_RISCV_GOT_HI20` and `R_RISCV_PCREL_LO12_I` | 0 |

A pair occupies eight bytes in the artifact. Its offset points at the
first instruction. The RISC-V low relocation refers to a local symbol
at that AUIPC. `Module.call_sites(id)` skips address fixups.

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

## Linux source maps

Use `finish_debug(rows)?` on an ELF module to produce DWARF 4 line
tables and function names for x86-64, AArch64 or RV64. It works with
ordinary modules and [unwind tables](#linux-stack-walking). Each
`armature::dwarf::Line` takes a definition ID, a byte offset from the
function start, a source path, a one-based line and a one-based column.
Use column zero if unknown. The source path is stored in the object.

```coil
use armature::Target;
use armature::elf::Module;
use armature::dwarf::Line;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::new(Target::SystemV64);
    let w = Width::I64;
    let f = Function::new([w], w);
    f.output = f.push(Node::Direct("report", [0], w));
    let id = match m.function("forward", f) {
        Ok(value) => value,
        Err(_) => { raise "could not emit forward"; },
    };
    let calls = m.call_sites(id)?;
    let (pc, symbol) = calls[0];
    let rows: Vec<Line> = [new Line(id, 0, "source.coil", 10, 1)];
    if pc > 0 {
        rows.push(new Line(id, pc, "source.coil", 11, 5));
    }
    let object = m.finish_debug(rows)?;
}
```

Submit a nonempty vector ordered by definition ID and then strictly
increasing offset within each definition. Offsets must point inside the
body at instruction boundaries. Armature checks fixed-width alignment.
For x86-64 the producer must know instruction boundaries. Use
`call_sites(id)?` for named calls in final code order. It returns
`(offset, symbol)` pairs pointing at the x86 CALL opcode, AArch64 BL or
the first instruction of a RISC-V call pair. Raw artifacts must use the
same call conventions. Indirect calls lack a named relocation.

Use `symbol_sites(id)?` to include references from `Node::Address` in
the same list as named calls. Each reference contributes one
`(offset, symbol)` pair in relocation order, even when two instructions
are needed. The offset is relative to the function start and points to
the x86-64 RIP-relative MOV or LEA, AArch64 ADRP or RISC-V AUIPC.
Both queries work on ELF, Mach-O, COFF and [JIT images](jit.md#map-instructions-to-source-lines).

Each row covers the range through the byte before the next row or the
function end. Omit untracked functions. Each mapped function starts a
new line sequence, so padding and omitted functions do not inherit the
preceding line. Source paths must be nonempty and contain no NUL bytes.
Line and column numbers must fit unsigned 32-bit fields. Invalid maps
return an error without changing the module. Calling `finish()` still
produces a snapshot without source maps. For debugging Coil archives,
see [source breakpoints](coil.md#debug-a-coil-archive).

## Set the primary source file and language

When a library function comes first in the object, the first source
row may belong to a different file than the one the user compiled.
On ELF and Mach-O, use `finish_debug_unit(metadata, rows, scopes, sites)?`
to name the primary file without rearranging functions or rows. Pass
empty vectors for scopes or inline sites when you have none.

The [C front end example](../examples/debug_unit.coil) uses
`new CompilationUnit("main.c", "/project", "example compiler", 0x000c)`
from `armature::dwarf`. Its first instruction maps to `library.c`, but
a bare `break 7` in GDB selects line seven of `main.c`.

| Argument | DWARF attribute | What to provide |
| --- | --- | --- |
| `path` | `DW_AT_name` | Primary file, also registered as file one in the line table |
| `directory` | `DW_AT_comp_dir` | Build directory for resolving relative source paths |
| `producer` | `DW_AT_producer` | Compiler identification, optionally including its version |
| `language` | `DW_AT_language` | Nonzero 16-bit DW_LANG code, such as 0x000c for C99 |

Use nonempty strings without NUL bytes. Supply paths as the debugger
should see them, including when cross-compiling. Armature does not read
the working directory or infer a language from a file extension. Use
a language code supported by your debugger. The writer also accepts
vendor codes. If you have no language metadata, `finish_debug_inline`
keeps the first row's path as the unit name and omits the other three
attributes. These choices apply to one snapshot only.

Run `scripts/check-debug-unit.sh --cross` with LLVM and GDB to verify
the five supported ELF and Mach-O target combinations. For a live
Linux image, use `armature::jit_debug::load_debug_unit` as described in
the [JIT guide](jit.md).

## Separate source names from linker symbols

Use `armature::dwarf::DebugInfo::new(rows)` when a compiler decorates
function names or tracks source visibility. The descriptor also lets
you combine the following fields in one call to
`module.finish_debug_info(info)?` on ELF or Mach-O, or
[`load_debug_info`](jit.md) for a Linux JIT image.

| Field | What to supply |
| --- | --- |
| `metadata` | `Some(CompilationUnit)` to identify the primary source, otherwise the first row selects it |
| `subprograms` | Source names and visibility for physical functions |
| `types` | Shared [pointer and record layouts](#inspect-pointers-and-records), [integer enums](#inspect-integer-enums) and [tagged variants](#inspect-tagged-variants) |
| `parameters` | Groups of [function arguments](#show-function-arguments-in-gdb) |
| `scopes` | Lexical blocks containing locals |
| `sites` | [Inline calls](#inspect-inline-calls) |

The vectors start empty. For example, after defining `_Z6adjustll`
as function zero in an ELF module, call
`info.subprograms.push(new Subprogram(0, "adjust", true))` using
`Subprogram` from `armature::dwarf`. The writer sets `DW_AT_name` to
`adjust`, takes `DW_AT_linkage_name` from the definition and emits
`DW_AT_external` for the public function. Pass `false` for a function
private to its source unit. This affects debugger metadata only.
Object symbol binding and JIT exports stay unchanged.

List entries in strictly increasing function ID order. Each ID needs
a source row. Names must be nonempty and contain no NUL bytes. Several
functions can share a source name. Omitted functions retain their
symbol as the debugger name and default to external visibility.

Debugger lookup depends on the source language. In the
[C++ example](../examples/debug_parameters.coil), GDB resolves
`break adjust` using the mangled symbol. For C, GDB can prefer the
linkage name when the two spellings differ.

## Show function arguments in GDB

Use `finish_debug_parameters(metadata, rows, parameters, scopes, sites)?`
on ELF or Mach-O. For a Linux JIT image, use
[`load_debug_parameters`](jit.md). These calls describe existing machine
code and leave its calling convention unchanged.

For each physical function with known arguments, add one
`new Parameters(id, values)` from `armature::dwarf`. Use the function ID
from its source rows. List groups in increasing ID order and omit
functions without arguments. Each group contains one or more scalar
`Variable` entries in declaration order with distinct, nonempty names.
Keep lexical locals in `scopes`.

Use a register, register-relative address, integer constant or boolean
constant valid throughout the function. Check the prologue, calls and epilogue
before using an incoming argument register. For a value that moves or
becomes unavailable, supply a [location list](#track-a-moving-value).

The [specialized function example](../examples/debug_parameters.coil)
preserves `input` in its incoming register and folds `bias` to zero.
Run `scripts/check-debug-parameters.sh --cross` to verify all five
object targets with LLVM. On x86-64 Linux, GDB shows both arguments
under `info args` and only `scale` under `info locals`.

### Show arguments in inline frames

Use `DebugInfo::new(rows)` and populate `info.sites` in final
[inline call order](#inspect-inline-calls). In `info.inline_parameters`,
the ID is the **zero-based position in that list** across the entire
unit. Keep physical function arguments in `info.parameters`.

```coil excerpt
let info = DebugInfo::new(rows);
info.sites = sites;
info.scopes = scopes;
let factor = new Variable("factor", Scalar::I64, Location::Constant(3));
info.inline_parameters = [new Parameters(0, [factor])];
let bytes = module.finish_debug_info(info)?;
```

Add at most one nonempty group per site, in increasing site order.
A single location must be valid from the site's start up to its
exclusive end. A location list may cover only part of that interval.
Omit unknown arguments. Separate invocations of the same callee
can have different values. If you reorder sites, update the indices too.

In the [nested example](../examples/debug_inline.coil), break at
`debug_inline.coil:7`. Run `info args` to see `delta = 4` and `tail = 3`
in `plus_seven`. Run `up` and `info args` to see `factor = 3` in
`scaled_sum`. Use `info locals` to see the variables in each frame.

### Track a moving value

Use `Location::Ranges` for an argument or local that changes location.
The [parameter example](../examples/debug_parameters.coil) tracks
`identity`'s input through a push, a write that clears the incoming
register, a pop and a return on x86-64.

```coil excerpt
let home = Location::Ranges([
    new LocationRange(0, 1, Location::Register(5)),
    new LocationRange(1, 4, Location::Relative(7, 0)),
    new LocationRange(4, 5, Location::Register(0)),
]);
let value = new Variable("value", Scalar::I64, home);
info.parameters.push(new Parameters(1, [value]));
```

Import `LocationRange` from `armature::dwarf`. The example uses DWARF
numbers for RDI, RSP and RAX. Each transition takes effect at the next
instruction after the move. Use the final byte offsets in the physical
function, even for inline calls and nested lexical scopes. No load address
or section offset is needed.

- Supply one or more nonempty, ordered, nonoverlapping intervals. Include
  the start instruction and exclude the end. Both boundaries must be
  instruction boundaries inside the enclosing function, site or scope.
- Leave a gap when the value is unavailable. A debugger can show it as
  optimized out there. Avoid extending the preceding location into the gap.
- Use a register, memory location, constant or word pair in each interval. The type
  rules for single locations apply to each entry. Never nest lists.
- ELF, Mach-O and Linux JIT images emit DWARF 4 `.debug_loc` only when
  used. [Windows CodeView](#windows-x64-arguments-and-moving-locals)
  supports ranges in registers and memory.

The same cross-target check also verifies the list boundaries. GDB
recovers the value at three stops on Linux x86-64.

If you build `dwarf::Sections` directly, supply the new final
`locations` byte vector. Use `[]` for an image without lists.
Code that matches every `Location` variant must handle `Ranges`.

## Inspect pointers and records

Use `DebugInfo::new(rows)` and supply `info.types` when arguments or
locals refer to objects. Import `Type`, `Field`, `Scalar`, `Variable` and
`Location` from `armature::dwarf`. The [linked list example](../examples/debug_types.coil)
uses its first two entries for an argument and a local.

| Index | Entry | Meaning |
| --- | --- | --- |
| 0 | `Type::Pointer(Scalar::Type(1))` | An eight-byte pointer to a Node on the current 64-bit targets |
| 1 | `Type::Record("Node", 16, fields)` | A Node occupying 16 bytes including any padding |

Build `fields` as a `Vec<Field>` with `new Field("value", Scalar::I64, 0)`
and `new Field("next", Scalar::Type(0), 8)`. Each `Scalar::Type(i)` refers
to the zero-based entry in this compilation unit. Forward references
let the list refer to itself. By-value containment must be acyclic. A cycle through pointers
and arrays needs a named record, union or tagged type along the way.

Supply the target ABI's size and byte offsets when cross-compiling.
Records have positive size. List fields in byte order with unique names,
without overlaps and entirely inside the record. Padding is allowed.
Names must be nonempty and free of NUL bytes. All supplied entries are
validated and emitted, so include only the layouts you need.

Choose a location according to what the register contains. For example,
if DWARF register 5 holds a Node address, use
`new Variable("head", Scalar::Type(0), Location::Register(5))` to show
the pointer. Use `new Variable("snapshot", Scalar::Type(1), Location::Relative(5, 0))`
to show the record at that address. Records require a memory location.
For a [stack slot](#locate-a-stack-variable), use
`slot.typed_variable("snapshot", Scalar::Type(1), 0, info.types)?` to
check that the complete record fits. Keep the same type indices through
emission.

Pass the descriptor to `finish_debug_info` on ELF or Mach-O, or to
`load_debug_info` for Linux JIT images. For CodeView, see
[Windows records and unions](#windows-x64-records-and-unions). Run `scripts/check-debug-types.sh --cross` to verify five
object targets with LLVM and inspect `head->next->value` and
`snapshot.next->value` in GDB on x86-64 Linux.

## Inspect function pointers

Use `Type::FunctionPointer(params, result, variadic)` in `DebugInfo.types`
to describe a native callback in ELF, Mach-O or a Linux JIT image.
The [Windows writer](#windows-x64-data-and-function-pointers) accepts
the same descriptor for CodeView.
The entry includes one pointer indirection. It occupies eight bytes on
all current DWARF targets. A variable can hold the address in a register
or memory, or move between them using [location lists](#track-a-moving-value).

List the source parameter types in order. For a variadic callback,
list only the fixed parameters and set the final flag to `true`.
Use `None` for a void return and `Some(kind)` for a typed result.
An empty parameter list with `false` describes a function taking no
arguments. Use `Scalar::Type(i)` to reference another type, including
a callback returned by a factory. A recursive signature must pass
through a named type such as a record.

The [debugger example](../examples/debug_types.coil) puts two callbacks
in a 16-byte record named `Hooks`. Its first callback takes a pointer
to `Node` (type entry 0) and a double, then returns a signed 64-bit
integer. Its second callback accepts an unsigned code and a variadic
tail. Import `Type`, `Scalar` and `Field` from `armature::dwarf`.

```coil excerpt
// Append entries 14 through 17 to the example's type table.
info.types.push(Type::Pointer(Scalar::Type(15)));
info.types.push(Type::Record(
    "Hooks",
    16,
    [new Field("score", Scalar::Type(16), 0), new Field("report", Scalar::Type(17), 8)],
));
info.types.push(Type::FunctionPointer([Scalar::Type(0), Scalar::F64], Some(Scalar::I64), false));
info.types.push(Type::FunctionPointer([Scalar::U32], None, true));
```

At the `identity` breakpoint, use `ptype hooks->score` and
`ptype hooks->report` to see the signatures. Use `p/x hooks->score`
to read the address. Run `scripts/check-debug-types.sh --cross` to
verify both signatures against the C host and inspect the object files.
The [JIT example](../examples/jit_debug.coil) describes a pointer to
generated code at its mapped address.

These types describe debugger views. Use the [call prototype](calls.md#calling-through-a-function-pointer)
to generate an indirect call and follow the target's calling convention.

## Inspect fixed arrays

Use `Type::Array(element, count)` in `DebugInfo.types` to describe a
zero-based array of contiguous elements. The count is a positive
element count. Each element occupies its target size including any
record padding. The total size in bytes must fit a positive signed
64-bit integer. Use a pointer and a separate length for a buffer whose
length is known only at runtime.

The [debugger example](../examples/debug_types.coil) describes the C
field `int cells[2][3]` inside a 56-byte `Grid`. The first eight bytes
hold an I64 identifier. Two 12-byte rows follow, then eight bytes
of smaller fields. The final 16 bytes hold two directions, a four-byte
union and a status code.

| Index | Entry | Meaning |
| --- | --- | --- |
| 4 | `Type::Pointer(Scalar::Type(5))` | Pointer passed as the third argument |
| 5 | `Type::Record("Grid", 56, grid_fields)` | The field `new Field("cells", Scalar::Type(6), 8)` follows the identifier |
| 6 | `Type::Array(Scalar::Type(7), 2)` | Two rows |
| 7 | `Type::Array(Scalar::I32, 3)` | Three signed integers per row |
| 8 | `Type::Array(Scalar::U8, 2)` | Two independent bytes in the `flags` field at offset 38 |
| 9 | `Type::Array(Scalar::Type(10), 2)` | Pair of directions at offset 40 |
| 10 | `Direction` | [Signed 16-bit enum](#inspect-integer-enums) |
| 11 | `Status` | Unsigned 64-bit enum at offset 48 |
| 13 | `Sample` | [Untagged union](#inspect-untagged-unions) at offset 44 |

Run `scripts/check-debug-types.sh --cross` to verify ELF and Mach-O
objects and exercise GDB on x86-64 Linux. At the first breakpoint in
`identity`, `p sizeof(grid->cells[0])` returns 12 and
`p grid->cells[1][0]` returns -1000.

For a local stored directly in a stack slot, use
`slot.typed_variable("cells", Scalar::Type(6), 0, info.types)?` with a
slot of at least 24 bytes. Arrays require a memory location throughout
each live range. A pointer to an array can live in a register. Each
dimension has its own DWARF subrange with an explicit zero lower bound.
Use `Scalar::Vector(lane)` for SIMD values, including as array elements.
These type entries describe debugger views and leave the call ABI unchanged.

## Inspect byte and halfword fields

Describe one-byte integers with `Scalar::I8` or `Scalar::U8` and
two-byte integers with `Scalar::I16` or `Scalar::U16`. The field offset
is always in bytes. A debugger reads exactly the declared width, so
adjacent fields can have independent signedness. For instance, bytes 32
through 39 of the [Grid example](../examples/debug_types.coil) are

| Field | Offset | Debug type | GDB value |
| --- | ---: | --- | ---: |
| `delta` | 32 | `Scalar::I8` | -128 |
| `level` | 33 | `Scalar::U8` | 255 |
| `bias` | 34 | `Scalar::I16` | -32768 |
| `limit` | 36 | `Scalar::U16` | 65535 |
| `flags` | 38 | `Scalar::Type(8)` | {128, 254} |

Use `p (int)grid->flags[1]` to see 254 even when the debugger normally
formats bytes as characters. For an explicit `Location::Constant`, supply
the integer in its declared range. For example, use -1 for signed
`I8` and 255 for unsigned `U8` to describe the same bits. The writer
rejects out-of-range constants, including in DWARF location lists.

## Inspect integer enums

Use `Type::Enumeration(name, base, items)` in `DebugInfo.types` to give
names to integer values in ELF, Mach-O, [Windows x64 CodeView](#windows-x64-integer-enums)
and Linux JIT debug information.
Each `Enumerator` pairs a source name with its integer value. Import
`Enumerator`, `Scalar` and `Type` from `armature::dwarf`.

For example, the [Grid example](../examples/debug_types.coil) describes
each element of `directions` with this entry at index 10.

```coil excerpt
Type::Enumeration(
    "Direction",
    Scalar::I16,
    [new Enumerator("Reverse", -32768), new Enumerator("Forward", 1)],
)
```

Reference it with `Scalar::Type(10)` for a field, parameter or local.
Use `Type::Array(Scalar::Type(10), 2)` for two adjacent directions.
In GDB, `p grid->directions[0]` prints `Reverse` and
`p sizeof(grid->directions[0])` returns 2. The enum occupies exactly
the width of its base. Match the target layout, including any padding
between fields.

Choose a signed or unsigned 8-, 16-, 32- or 64-bit integer base.
For `Scalar::U64`, supply the raw bits in a Coil `int`. For example,
`new Enumerator("Unknown", -1)` names the largest unsigned 64-bit
value. Provide at least one item. Names must be nonempty, contain no
NUL and be unique within the enum. Several names can share a value.
Constants must fit the base, even in [location lists](#track-a-moving-value).
Values without a matching name remain valid. For cases that contain
different payload fields, use [tagged variants](#inspect-tagged-variants).

## Inspect untagged unions

Use `Type::Union(name, size, fields)` when several views share the
same storage and the debugger should expose all of them. For a stored
discriminant that selects one view, use [tagged variants](#inspect-tagged-variants).

In the [Grid example](../examples/debug_types.coil), entry 13 in
`DebugInfo.types` describes the C union `Sample`. Import `Type`, `Field`
and `Scalar` from `armature::dwarf`.

```coil excerpt
Type::Union(
    "Sample",
    4,
    [
        new Field("value", Scalar::F32, 0),
        new Field("bits", Scalar::U32, 0),
        new Field("low", Scalar::U16, 0),
    ],
)
```

Add `new Field("sample", Scalar::Type(13), 44)` to the enclosing
record. The record gives the byte offset of the entire union. Every
member starts at zero within that union. Supply the target size including
padding so arrays use the correct stride. The size must be positive
and cover every member. Give the union and each field a nonempty name
without NUL bytes. Supply at least one field and keep field names unique.
Pointer recursion is allowed. Every by-value path must be acyclic.

Use a memory location for the union throughout its live range. For a
pointer in a register, describe the pointer with `Type::Pointer` and
dereference it in the debugger. Run `scripts/check-debug-types.sh --cross`
for ELF and Mach-O verification and an x86-64 Linux GDB session. At
the first stop, `p grid->sample.value` gives 3.125 and
`p/x grid->sample.bits` gives 0x40480000. At the second stop the bits
are 0x3f80002a and the first two bytes read as 42 on this little-endian
target. The [Linux JIT example](../examples/jit_debug.coil) also shows
a union containing a fixed array.

## Inspect tagged variants

For a value whose active fields depend on a stored tag, add
`Type::Tagged(name, size, tag, cases)` to `info.types`. The tag is a
`Field`. Each `new Variant(value, fields)` from `armature::dwarf` lists
the fields visible when the tag equals that value. Use an empty field
list for a case without a payload.

In the [debugger example](../examples/debug_types.coil), `Choice` occupies
16 bytes. Its tag is `new Field("tag", Scalar::Type(12), 0)`. Entry 12
is the `Operation` enum with a `U32` base. GDB displays `Debit` or
`Credit` for `p choice->tag`. Both cases use the same eight bytes after
four bytes of padding.

| Tag | Case | GDB displays |
| --- | --- | --- |
| 1 | `new Variant(1, [new Field("debit", Scalar::I64, 8)])` | `debit = -11` |
| 2 | `new Variant(2, [new Field("credit", Scalar::U64, 8)])` | `credit = 31` |

Measure every offset from the start of the whole object, including
when the tag follows the payload. Within one case, list fields in byte
order. They must fit inside the object and avoid one another and the tag.
Cases can reuse names and storage across alternatives. Reserve the tag's
name in every case.

Use a `Bool`, a signed or unsigned 8-, 16-, 32- or 64-bit integer, or an
[integer enum](#inspect-integer-enums) as the tag. Supply at least one
case and a distinct value for each that fits the tag's storage type.
An enum case may match a value without a declared name. Boolean values are
0 and 1. For `U64`, pass the bit pattern as a Coil `int`, so `-1`
represents the largest unsigned value. Only explicit tag values are
supported. There is no default case or inferred tag in a pointer.

Give the object a memory location or describe a pointer to it using
`Type::Pointer`. Run `scripts/check-debug-types.sh --cross` to check how
GDB selects the active field on two consecutive calls to `identity`.
In [Windows x64 CodeView](#windows-x64-tagged-variants), inspect the
stored tag to choose the corresponding payload view.

## Inspect allocated values

Use `armature::inspect::compile(spec, f, points)?` to set source breakpoints
in a straight-line scalar `Function`. The [worked example](../examples/inspect_values.coil)
keeps 74 values live at a reduction and inspects the result before return.
Run `scripts/check-inspect-values.sh` on Linux x86-64 with GDB. Add
`--cross` to execute the AArch64 and RV64 objects under QEMU as well.

1. Finish transforming the function first. Use the value IDs in that
   version of the function. Import `Watch` and `Point` from `armature::inspect`
   and `Scalar` from `armature::dwarf`.
2. Create a watch such as `new Watch(0, "count", Scalar::U32)` for an I32
   parameter. Signedness controls display. For a byte or halfword watch,
   select the low 8 or 16 bits of an I32 or I64 with `Scalar::I8`,
   `Scalar::U8`, `Scalar::I16` or `Scalar::U16`. For example, watching the
   I64 value 511 as I8 displays -1, and U8 displays 255. This works in
   registers, spills and folded constants. Other scalar watches require
   an exact width match.
   Give each watch a unique nonempty name within the point.
3. Build `new Point(before, path, line, column, watches)` with at least one
   watch. Use the ID returned by `f.push` to stop **before** that operation.
   Use `f.params.len()` for entry after argument setup, or
   `f.params.len() + f.nodes.len()` for the position before return.
   Lines start at one. Column zero means unspecified. Supply points in
   strictly increasing order, combining watches at the same position.
4. Call `let inspected = compile(spec, f, points)?;` and open a writer
   with `let writer = spec.open_locals(false)?;`. Define the function with
   `writer.object.define_artifact(name, inspected.artifact)`. Use its returned
   ID in `writer.finish_debug_locals(inspected.rows(id), inspected.scopes(id))?`.
   For several definitions concatenate rows and scopes in definition order.
   Raw artifacts do not carry unwind rules. For Windows stack walking,
   use [the framed COFF method](#windows-x64-stack-walking) shown in the example.

A value must already exist and have a live use at or after the point.
For example, stop before an addition to inspect its operands and before
the next operation to inspect its live sum. Dead or unavailable values
produce an error. Watches do not keep computations alive. Integer and
Boolean literals can be shown even when folded into an instruction.

Each point adds one target no-op and can prevent instruction fusion across
that position. Break on the requested line. The reported locations apply
only to the marker instruction, since the next instruction may reuse a
register. Regular compilation emits no markers. All built-in profiles
support integer watches from 8 through 64 bits, Boolean, F32 and F64. For instruction stepping,
use [statement ranges](#step-through-a-statement). For vectors,
aggregate results or arbitrary lifetimes use [explicit scopes](#inspect-local-variables).

Custom backends can use `compile_with(profile, f, points, coff)`. Supply
an `armature::inspect_target::Profile` with the machine and scalar ABI
configured for the function, integer and floating register maps to DWARF
numbers, the stack pointer's DWARF number and a callback that emits one
flag-preserving no-op. Set `coff` for CodeView source position limits.

### Locate a stack variable

Use `result.slot(block, id)` to find the storage behind a
`Node::StackSlot` or `Node::AlignedSlot`. A watch on the node itself
shows the address. The slot descriptor lets a debugger read the
contents at that address. Both `armature::inspect` and
[`armature::inline_debug`](blocks.md#preserve-source-locations-through-inlining)
provide the lookup on plain and unwind-enabled results.

1. Save the ID returned by `block.push(Node::AlignedSlot(16, 16))`.
   For a single `Function`, use block zero. For a graph, use the block
   and value IDs in the input to compilation, after any inlining or
   optimization. Internal vector kernel expansion preserves these IDs
   for lookups.
2. Match `result.slot(block, id)` against `Some(slot)`. Missing or
   unused slots return `None`. To visit every allocated local, iterate
   over `result.stack_slots()` in block and value ID order. These
   descriptors exclude compiler spill slots.
3. For an I64 stored at the beginning of the slot, create
   `slot.variable("count", Scalar::I64, 0)?`. The last argument is the
   byte offset within the slot. The method rejects a field that extends
   into padding or past the allocation. Use the scalar type that matches
   the stored representation.
4. Add the variable to a [lexical scope](#inspect-local-variables) over
   the machine instructions where it is initialized and live. Keep
   outer scopes before nested ones. Use a new range if the source
   variable moves or the storage is reused.

Each `armature::inspect::StackSlot` provides `block`, `id`, the requested
`bytes` and `alignment`, and the final byte `offset` from the stack
pointer after the prologue. Its `location` is a DWARF register-relative
address. With `compile_unwind`, the base is RBP on x86-64, X29 on AArch64
or s0 on RV64. These frame registers stay fixed across calls. Plain
compilation uses the stack pointer, so restrict the scope to instructions
where it has its normal body value. Exclude the prologue, epilogue and
temporary stack adjustments such as outgoing call areas.

See the [JIT example](../examples/jit_inspect.coil) for a local visible
while a native callee is running. For direct use of the graph emitter,
`armature::scalar_graph::emit_mapped_slots` takes the same arguments as
`emit_mapped_mode` followed by `Some(layout)`. Construct
`new SlotLayout(0, [])` from that module. Its `slots` contain
`(block, value_id, offset)` triples in the supplied graph's numbering.
Its `frame` counts the bytes allocated below the ABI entry record,
including saved registers and padding. A failed emission clears the layout.

### Inspect branches and loops

Use `armature::inspect::compile_graph(spec, graph, points)?` to follow
values through control flow. It returns the same `Inspection` as `compile`.
The [loop example](../examples/inspect_graph.coil) shows the incoming
Fibonacci pair and running total at the loop header, the updated values
before the backedge and the final result. Run `scripts/check-inspect-graph.sh`
with GDB on Linux x86-64 to verify every stop, including zero iterations.
Add `--cross` for Linux AArch64 and RV64 execution and macOS and Windows
object checks.

- Wrap each point in `new BlockPoint(block_index, point)` from
  `armature::inspect`. Sort by block index, then position within that
  block. You can skip blocks. Use IDs from the graph after transformations.
- Each block starts numbering its parameters at zero. Stop at
  `block.params.len()` to see incoming values after the edge has copied
  them. On a loop this marker executes on every visit.
- Stop at `block.params.len() + block.nodes.len()` to see values **before**
  the terminator transfers control. A branch condition, trap operands and
  values passed on either outgoing edge are live here. An empty block has
  a single position, so combine its watches in one point.
- A name can refer to different IDs at successive points. To track a value
  through a jump, watch the source ID before the jump and the corresponding
  parameter ID in the destination. Scopes apply only at those stops.

Inspection materializes branch comparisons so a debugger can read the
predicate. This may change register pressure. All blocks must use supported
scalar types, including blocks without watches. Custom backends can call
`compile_graph_with(profile, graph, points, coff)` with the same profile
contract as `compile_with`.

### Step through a statement

Use `armature::inspect::compile_statements(spec, graph, statements)?` for
instruction stepping. It returns an `Inspection` with the same object and
JIT interfaces as `compile_graph`. Each `new Statement(block, point, until)`
extends a [point](#inspect-allocated-values) within one block. The scope
begins at its marker and ends **before** the operation with local ID
`until`. Use `block.params.len() + block.nodes.len()` to end just before
the terminator. An end adds no machine instruction. A statement with
`until == point.before` covers just the marker.

For example, the [statement example](../examples/inspect_statements.coil)
uses a block with two parameters. While stepping through operations 2–4,
GDB shows `seed` and `rate`. At the marker before operation 5, the visible
names change to `units` and `square`. The example also shows how to leave
a gap when values become unavailable. Run
`scripts/check-inspect-statements.sh --cross` on Linux x86-64 with GDB,
LLVM, QEMU and the AArch64 and RV64 cross compilers.

- Order statements by block and starting ID. Adjacent ranges can share
  an endpoint. Overlapping ranges and duplicate starts are rejected.
- Watch values defined before the start and still live at `until`.
  If an operation is the last use, end the range **before** that operation.
  The allocator may reuse its operand's register for the result as early
  as the first instruction. Use a marker there to inspect the operand.
- With `compile_statements`, split ranges around calls or use
  [call statements](#step-over-a-call). Both APIs require splits around
  shifts, rotations, integer division and remainder, high-half
  multiplication, byte swaps and population counts.
  The built-in policy conservatively excludes these operations across all
  targets. Ordinary scalar arithmetic, floating-point division, comparisons,
  conversions, loads and stores can be covered.
- For a custom backend use
  `compile_statements_with(profile, graph, statements, coff, safe)`.
  Supply a predicate of type `fn(Node) -> bool`. For non-call operations,
  accept only those where every instruction preserves the stack pointer
  and the homes of values live through the operation. Restoring them at
  the end alone is insufficient. The predicate runs only inside an
  extended range. See below for the scalar call contract.

### Step over a call

Use `armature::inspect::compile_call_statements(spec, graph, statements)?`
with the same [statement ranges](#step-through-a-statement) when a watch
must stay visible across a named call or a function pointer call. The
[example](../examples/inspect_calls.coil) passes arguments on the stack,
swaps the order of two input pairs and calls a callback with the first
result. Use GDB's `nexti` and `info locals` to follow the caller through
argument preparation and result capture.

1. Start the statement at or before the call's value ID. Set `until` to
   the next ID to cover just the call when starting at the call itself.
   A statement can include several calls in one block.
2. Watch inputs that have another use at or after `until`. For an input
   consumed by the call, use a marker before it. For the result, start a
   new statement after the call.
3. Pass **all** of `inspected.rows(id)` and `inspected.scopes(id)` to the
   writer. There is one line row per statement. A statement can have
   several adjacent scopes. Do not pair the two lists by index.

Armature records where the stack pointer changes and when register saves
finish. It adjusts existing spill offsets and describes saved registers
in their temporary slots until the outgoing frame is released. Constants
and registers retained across the call keep their original locations.
These records describe caller instructions. Inspecting a suspended caller
from inside a callee also requires [unwind information](#inspect-a-suspended-caller).

Run `scripts/check-inspect-calls.sh --cross` with the same tools as the
statement example. To opt in on a custom target, the `safe` predicate
for `compile_statements_with` may accept scalar calls when the target
uses the shared scalar save layout. Its frame adjustment must update SP
once, in the last instruction of each adjustment. Save stores must leave
live registers intact until the last store, and the slots must stay valid
through restoration.

### Inspect a suspended caller

To stop inside a C function and inspect its generated caller, compile
the scalar graph with frame information and debugger locations together.
The [Linux example](../examples/inspect_calls.coil) follows these steps.

1. Choose a Linux `Native` CPU from `armature::builtins`. Use
   `SystemV64`, `Aapcs64` or `Lp64d`. A parsed target also exposes
   `spec.linux_abi()` as an option.
2. Call `armature::inspect::compile_unwind(cpu, graph, statements)?`.
   Use the same watches and statement boundaries as for
   [stepping over calls](#step-over-a-call). A statement must cover the
   call instruction to make its watches visible while the caller waits.
3. Create `armature::elf::Module::unwind(cpu)` and add the body with
   `let id = m.define_framed(name, inspected.body)?;`.
   Finish with `m.finish_debug_locals(inspected.rows(id), inspected.scopes(id))?`.
   Collect rows and scopes in definition order when adding multiple bodies.
4. Link with the native toolchain and keep `.eh_frame` and the DWARF
   sections. In GDB, break inside the callee, run `bt`, select the caller
   with `up` and run `info locals`. The callee must also be unwindable.

For an [expanded graph](blocks.md#unwind-an-expanded-graph), use
`inline_debug::compile_unwind` and `finish_debug_inline` to include the
logical frames in the same stack trace.

The body owns its relocations, frame rules and checked function and call
signatures. You can reuse it in another matching ELF or [JIT module](jit.md#inspect-suspended-jit-callers).
Always use the ID returned by that module. A target mismatch, plain module,
duplicate definition or incompatible declaration fails before a frame is
added. The frame rules support [stack walking](#linux-stack-walking).
For cleanup actions during exceptions, use the dedicated
[cleanup APIs](#release-a-resource-during-linux-unwinding).

For a macOS or Linux target by name, call
`inspect::compile_unwind_for(spec, graph, points)?` with a `TargetSpec`.
Define the body in the matching `macho`, `elf` or `image` module.

## Inspect local variables

Call `finish_debug_locals(rows, scopes)?` on an ELF, Mach-O or AMD64
COFF module. Use the same [source rows](#linux-source-maps) as
`finish_debug`. For a target chosen at runtime, call
`let writer = spec.open_locals(true)?;`, add definitions through
`writer.object.code` or `writer.object.define`, then call
`writer.finish_debug_locals(rows, scopes)?`. The Boolean controls unwind
tables. Custom targets can supply `new LocalWriter(object, finish_debug_locals)`
without changing their existing line or object callbacks.

Import `Line`, `Scope`, `Variable`, `Scalar` and `Location` from
`armature::dwarf` for all three formats. The caller supplies final machine
locations after optimization, register allocation and branch layout.
A value ID in a graph is insufficient to describe a register or a spill.

1. Use the function ID from the writer and give it at least one source row.
2. Create each value with `new Variable(name, kind, location)`. Names must
   be nonempty and unique within a scope and contain no NUL. An inner
   scope may shadow an outer name.
3. Group values that share a lifetime in
   `new Scope(id, start, end, variables)`. Offsets are function-relative
   bytes. The start is inclusive and the end exclusive. Use instruction
   boundaries within the function, including its length for the final end.
   Fixed-width targets check alignment. Supply at least one variable.
4. Sort by function ID and start, outer scopes first. Ranges can nest or
   be disjoint. Combine identical ranges and split crossing lifetimes at
   their boundaries. For DWARF, a single lexical variable can use a
   [location list](#track-a-moving-value) across spills and reloads.

| Location | Meaning |
| --- | --- |
| `Location::Register(reg)` | The value is in the named machine register. |
| `Location::Relative(reg, bytes)` | Read the value from memory at the register plus a signed byte displacement. Update the location when the stack pointer changes. |
| `Location::Constant(bits)` | A fixed integer or Boolean. Use 0 or 1 for Bool and pass U64 as its raw 64-bit pattern. |
| `Location::Words([low, high])` | Two eight-byte pieces of a wide integer or vector. |
| `Location::Ranges(entries)` | One entry per live interval. Windows accepts register and memory entries. |

For `Scalar::I128`, `Scalar::U128` and `Scalar::Vector(lane)`,
use `Relative` for 16 consecutive bytes in memory or `Words` for separate
locations. Each word can be a general register or a memory location.
DWARF also accepts a constant holding the raw 64 bits. For example,
`Location::Words([Location::Register(0),
Location::Constant(-1)])` takes the low word from register zero and sets
all high bits. When either piece moves, start a new range describing
both words. For [automatic watches](blocks.md#debug-wide-integers-and-first-class-vectors)
the compiler constructs these descriptions for you.

All formats accept `Scalar::I8`, `U8`, `I16`, `U16`, `I32`, `U32`, `I64`,
`U64`, `F32`, `F64` and `Bool`.
Floating values require a register or memory location. Use **DWARF register
numbers** even on Windows. For example, the first integer argument at
function entry uses 5 for System V RDI, 2 for Windows RCX, 0 for AArch64
X0 and 10 for RV64 a0. Windows translates these to CodeView registers.
It accepts integer registers 0–15, XMM registers 17–32 for floats and complete
128-bit values, and signed 32-bit displacements from general registers.
For DWARF the encoder
accepts register numbers 0–65535. The caller must choose a register that
exists on the selected target and holds the declared value.

The [ELF and Mach-O example](../examples/debug_locals.coil) describes
`incoming` and `increment` for the first instruction and `result` at
the return. Run `scripts/check-debug-locals.sh` on Linux x86-64 with GDB.
The [Windows example](../examples/windows_locals.coil) shows an argument
in RDX, a local moving from RAX to the stack and nested scopes.
The `first`, `low_byte` and `low_word` variables all use
`Location::Register(2)`. CodeView displays them in RCX, CL and CX
according to their declared widths. Run `scripts/check-windows-locals.sh`
to inspect the CodeView records and linked PDB.
The [JIT API](jit.md#inspect-jit-locals) accepts the same scopes.

## Inspect inline calls

Use [source-aware graph inlining](blocks.md#preserve-source-locations-through-inlining)
to generate the tables automatically, including [selected variable watches](blocks.md#watch-variables-through-inlining). For custom transformations, follow
the steps below.

When an optimizer places a callee's instructions inside its caller, GDB
can still show both functions in a backtrace. Supply the final ranges to
an ELF or Mach-O module with `finish_debug_inline(rows, scopes, sites)?`.
The [nested example](../examples/debug_inline.coil) emits one machine
function. Inside `plus_seven`, use `bt` to see `scaled_sum` and
`calculate_total` above it, then `up` and `info locals` to inspect each
caller. The same metadata works for [Linux JIT images](jit.md#inspect-suspended-jit-callers).

1. Add a `Line` for each executing statement, using the innermost
   function's source location. Every physical function with inline sites
   needs at least one row.
2. For each inlined call, construct
   `new InlineSite(id, start, end, name, path, line, column)` from
   `armature::dwarf`. Use the physical function's ID and final byte
   offsets. Include the first instruction and exclude the end offset.
   Both boundaries must follow target instruction alignment. Use the
   callee's name and the **caller's** file, line and column. A caller's
   file can appear only in the site table. Use nonempty names and paths
   without NUL bytes, one-based lines and zero for an unknown column.
3. Sort sites and scopes separately by function ID and start offset,
   outermost first on ties. Ranges may nest or touch. Split crossing
   ranges before encoding. List calls with identical bounds in call
   order, from outermost to innermost. A lexical scope matching those
   bounds belongs to the innermost call. Place caller variables in a
   wider enclosing scope. Pass an empty scope vector if no locals are
   available.

In DWARF, sites without argument metadata share one abstract function per callee
name. Qualify names when distinct callees would otherwise collide.
Sites with [arguments](#show-arguments-in-inline-frames) get individual
declarations. The client supplies the
inline history explicitly. These records leave machine code and unwind
tables unchanged. For COFF, see [Windows x64 inline frames](#windows-x64-inline-frames).

Run `scripts/check-debug-inline.sh` on Linux x86-64 or add `--cross`
to check the other object targets. Use GDB or `llvm-addr2line -fi`
for the full chain. GNU `addr2line` 2.44 can print the physical symbol
for the innermost frame even when it reports the correct source line.

### Follow one value to every instruction

`scripts/check-value-trace.sh --cross` steps through one
[graph](../testing/value_trace.coil) in GDB and reads the same source
variables after each instruction. The values pass through a folded constant,
an inlined call, a spill, a retained call and a join. The script compares
each reading with a separate model and checks these points.

- The variable is right wherever its range covers the address. Each home
  appears at least once: constant, register and stack.
- The backtrace reaches the caller and its preserved registers are right
  at every address, including the prologue and each epilogue.
- A caller suspended in a call that overwrites the preserved registers
  still shows its values.
- An object and two JIT images report equal offsets on x86-64.

The cross targets run under QEMU with `gdb-multiarch`.
`scripts/check-value-trace-lldb.sh` makes the same checks in LLDB on a
Linux or macOS host, with an object and two images on each.

On Windows the same graph becomes a DLL with a PDB.
`scripts/check-windows-value-trace.sh` links it, and a
[native program](../tests/windows_value_trace.c) stops before each instruction
of the function and reads the variables with DbgHelp, the library behind
Microsoft's debuggers. It also unwinds to the caller from every address and
compares all preserved registers, including XMM6 to XMM15. Wine does not
show the constant, so only the native run checks that home.

## macOS source maps

Use `armature::macho::Module` with `finish_debug(rows)?` on Intel or
Apple Silicon. The [row format and ordering rules](#linux-source-maps)
are the same as for ELF. For example, replace the ELF imports and
constructor in the preceding example with `use armature::macho::Module;`
and `let m = Module::unwind_arm64();`. Use `Module::unwind_x86_64()`
for Intel. The ordinary `arm64()` and `x86_64()` constructors also accept
source maps when you do not need compact unwind records.

The object contains `__DWARF,__debug_abbrev`, `__debug_info` and
`__debug_line`. The linker uses an object map to identify where functions
land in the executable. Keep the original objects at their link-time paths
until `dsymutil` has built the dSYM bundle. Run it before stripping the
executable. Distribute the matching dSYM to the debugger.

For a Coil archive, see [the cross-link example](coil.md#debug-a-macos-archive).
For variables and inlined calls use `finish_debug_inline(rows, scopes, sites)?`.
[`inspect::compile_unwind_for(spec, graph, points)`](#inspect-a-suspended-caller)
and [`inline_debug::compile_unwind_for(spec, input)`](blocks.md#unwind-an-expanded-graph)
accept the macOS targets and return a body for `define_framed`. See the
[complete object](../testing/emit_value_trace.coil).

## Linux stack walking

For a system backtrace through generated code, construct the module with
`Module::unwind(cpu)`. Choose `Native::SystemV64`, `Native::Aapcs64`
or `Native::Lp64d` from `armature::builtins`. For a command-line
architecture, use `linux_target(arch)?` from the same package.

```coil
use armature::builtins::Native;
use armature::elf::Module;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let w = Width::I64;
    let f = Function::new([w], w);
    f.output = f.push(Node::Direct("callback", [0], w));
    let _ = m.function("invoke", f)?;
    let object = m.finish();
}
```

Use the ordinary `function` and `graph` methods. Link the object with
the platform toolchain and retain `.eh_frame`. The table covers each
typed definition, including multiple exits. A shared common information
entry describes the initial register rules. Each function has its own
frame description with a PC-relative reference to the local text section.
Raw definitions from `define` and `define_artifact` get no inferred rules.

| Linux target | Frame pointer | Extra saved state at entry |
| --- | --- | --- |
| x86-64 | RBP | Caller RBP, 8 bytes |
| AArch64 | X29 | Caller X29 and X30, 16 bytes |
| RV64 lp64d | s0 | Caller s0 and ra, 16 bytes |

This mode uses the mixed scalar allocator and keeps the frame pointer
stable across stack arguments and local storage.

A function that calls nothing and uses no stack [has no frame record](design.md#leaf-functions-without-a-frame-record).
The unwind tables still describe it at every instruction. A profiler that
only follows frame pointers, such as `perf record --call-graph fp`, misses
the caller of such a function. Use the tables instead, for example with
`--call-graph dwarf`.

The ordinary module constructors
keep their existing lowering and omit unwind tables. The RISC-V profile
uses the baseline ISA. Construct a separate module per compilation worker.

Linux functions may keep live integer values in callee-saved registers
across [repeated calls](calls.md#preserved-registers) and in loops.
The writer records their locations relative to the caller's stack
pointer in `.eh_frame`. The rules cover outgoing call areas, aligned
locals and multiple exits. Use `readelf -wF file.o` to inspect the
register columns and offsets at each instruction boundary.

A backtrace can recover caller registers and return addresses. These
tables do not supply source lines, catch handlers, garbage collector
roots or automatic resource cleanup. Use the [Coil adapter options](coil.md#emit-system-unwind-tables)
for Coil code. Avoid propagating foreign exceptions across managed
frames that depend on language cleanup.

Run `scripts/check-unwind.sh` on Linux with Coil, binutils and C and
C++ compilers. It generates [the example](../examples/unwind.coil) for
all three targets and walks two generated frames and a relocated
[forwarding stub](../examples/forward_stub.coil) with `_Unwind_Backtrace`.
The loop test also checks the caller's live register values with
`_Unwind_GetGR` on each iteration. A host C++ test throws through both
the branch and loop paths. On x86-64, add
`--cross` with QEMU user mode and AArch64 and RISC-V Linux GCC cross
toolchains (including static libc and libstdc++) to run the stack walks
and C++ throws on both guest targets.

### Unwind through hand-written code

On an unwind-enabled ELF or Linux image module, use
`m.define_artifact_frame(name, artifact, steps)?` to install a body,
its relocations and its frame rules together. Import `Step` and `Rule`
from `armature::cfi`. Start with an empty `Vec<Step>` for a leaf or
tail jump that preserves the caller's frame throughout. Otherwise append
`new Step(code.offset(), rule)` immediately after each instruction that
changes the frame. Use the final code layout, including the epilogue.

The canonical frame address (CFA) is the caller's stack pointer just
before the call. Use the target's DWARF register numbers and byte
offsets. A rule takes effect at its PC and persists until replaced.

| Rule | Meaning |
| --- | --- |
| `Rule::Cfa(reg, bytes)` | Compute the CFA as register plus a nonnegative byte offset |
| `Rule::Saved(reg, bytes)` | Recover the caller's register from memory at CFA plus a nonpositive multiple of eight |
| `Rule::Restore(reg)` | Reapply the module's initial rule for this register |
| `Rule::Same(reg)` | The register still holds its caller value |

For example, after x86-64 `sub rsp, 8`, append
`new Step(code.offset(), Rule::Cfa(7, 16))`. After `add rsp, 8`, append
`new Step(code.offset(), Rule::Cfa(7, 8))` before emitting `ret`.
The [three-target example](../examples/forward_stub.coil) also shows
how to save and restore a link register around a relocated call.

Steps use nondecreasing byte offsets from zero up to but excluding
the body length. Several rules can start at the same instruction.
Armature checks the target's instruction alignment, register numbers
in 0–65535 and the displacement constraints above. Invalid steps or
relocations leave the name available for a corrected definition.
The emitter must check the actual instruction boundaries, ABI and
register contents. Frame rules alone provide no cleanup handlers.

## Release a resource during Linux unwinding

Use `armature::elf_cleanup::borrowed_call` when a callback borrows an
owner and may throw. Create an unwind-enabled ELF module for the target
ABI. The same wrapper API works during native and cross-compilation.

| Linux target | Module constructor | Exception pointer on landing |
| --- | --- | --- |
| x86-64 | `Module::unwind(Native::SystemV64)` | RAX |
| AArch64 | `Module::unwind(Native::Aapcs64)` | X0 |
| RV64 | `Module::unwind(Native::Lp64d)` | a0 |

```coil
use armature::builtins::Native;
use armature::elf::Module;
use armature::elf_cleanup::borrowed_call;

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let _ = borrowed_call(m, "guarded_read", "read_row", "release_row")?;
    let object = m.finish();
}
```

The wrapper uses the module’s target. If a caller requires a specific
ABI, import `borrowed_call` from `armature::x64_cleanup`,
`armature::arm_cleanup` or `armature::rv_cleanup` to reject a mismatch.

Link the object using the target C++ driver. Supply these functions with C linkage
and call the generated `guarded_read` from inside a C++ `try` block.

```cpp
#include <cstdint>
extern "C" std::int64_t read_row(std::int64_t owner, std::int64_t index);
extern "C" void release_row(std::int64_t owner) noexcept;
extern "C" std::int64_t guarded_read(std::int64_t owner, std::int64_t index);
```

On normal return the wrapper forwards the result unchanged. The caller
still owns the resource. If an exception unwinds through this call,
the wrapper releases the first argument once and resumes propagation
of the same exception. The caller must avoid releasing that owner again
in a catch block or destructor. The release function must never throw.
When nesting wrappers, give each cleanup its own ownership obligation,
even when the handles have identical bits.

Run `scripts/check-cleanup-unwind.sh` on Linux x86-64 to build the
[example module](../examples/cleanup_unwind.coil) and its
[C++ caller](../tests/cleanup_unwind.cpp). The tests exercise nested
cleanup, catch and reuse with PIE, non-PIE and shared-library links.
Add `--cross` to run statically linked AArch64 and RV64 binaries under
QEMU. Install the GNU cross-C++ compilers, static runtime libraries
and QEMU user mode. To emit an object on its own, run the following
from the repository root, replacing `aarch64` with `riscv64` or
`x86_64` as needed.

```sh
mkdir -p target
coil package --fold-calls off --root src --root ../coil-stdlib/src \
    examples/cleanup_unwind.coil -o target/emit-cleanup
target/emit-cleanup aarch64 >target/cleanup-arm.o
```

Keep `.eh_frame` and `.gcc_except_table` when linking. Inspect the
linked program with `readelf -wf`. Some versions of `readelf` cannot
resolve the indirect personality reference in a relocatable object.

### Protect a direct graph call

The graph methods below exist for Linux, macOS and
[Windows x64](#release-owners-on-windows). To open a module
from a target name, use [`open_cleanup`](../src/armature/cleanup_writer.coil)
as the [graph example](../examples/graph_cleanup.coil) does.

Use `Module.graph_cleanup` to release an owner if a particular call throws.
Import `Module` and `OnUnwind` from `armature::elf` for objects or
`armature::image` for [JIT cleanup](jit.md#release-owners-during-native-unwinding).
`armature::macho::Module` has the same methods. To choose the platform at
run time, use the callbacks of `armature::cleanup_writer::open_cleanup(spec)?`,
as [the complete example](../examples/graph_cleanup.coil) does. Build the final graph
first, including any optimizations that renumber blocks or values. Use the
zero-based block index and the local ID returned by `Block.push` (which
counts block parameters). The entry block below takes
two I64 parameters, the owner and the index.

```coil
use armature::builtins::Native;
use armature::elf::{Module, OnUnwind};
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let b = Block::new([Width::I64, Width::I64]);
    let value = b.push(Node::Direct("read_row", [0, 1], Width::I64));
    b.exit = Exit::Return(value);
    let id = m.graph_cleanup("read", new Graph([b], Width::I64), [
        new OnUnwind(0, value, "release_row"),
    ])?;
    let object = m.finish();
}
```

The generated function reserves two words in the outgoing call frame
for the first argument and the exception. On success execution continues
with the original
result and the caller remains responsible for the owner. On unwind the
landing pad calls the nonthrowing C function `void release_row(int64_t)`
once and resumes the same exception. Other calls, including calls to
`read_row` at different locations, remain unprotected unless listed.
Give each protected call one `OnUnwind` action.

#### Release several arguments on unwind

Use `Module.graph_cleanup_args` with `ReleaseArg` from `armature::elf`
to protect any subset of the call's I64 arguments. For example, suppose
`copy_rows(source, destination, index)` borrows two handles. The following
definition releases the destination before the source if the call throws.

```coil
use armature::builtins::Native;
use armature::elf::{Module, ReleaseArg};
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let w = Width::I64;
    let b = Block::new([w, w, w]);
    let call = b.push(Node::Direct("copy_rows", [0, 1, 2], w));
    b.exit = Exit::Return(call);
    let id = m.graph_cleanup_args("copy", new Graph([b], w), [
        new ReleaseArg(0, call, 1, "drop_destination"),
        new ReleaseArg(0, call, 0, "drop_source"),
    ])?;
    let object = m.finish();
}
```

The third field indexes the call's argument list starting at zero.
Each position may appear once per call. Actions for the same call run
in the order listed, even when interleaved with actions for other calls.
Two positions holding the same handle require two independent ownership
obligations. A cleanup must never throw. The first-argument shorthand
`OnUnwind(block, value, release)` corresponds to
`ReleaseArg(block, value, 0, release)`.

#### Stack arguments and indirect calls

Use the same annotations for `Node::Direct`, `Node::Indirect`,
`Node::IndirectAt`, `Node::Call`, `Node::Variadic` and `Node::VariadicAt`.
For pointer calls, position zero
is the first argument passed to the function. The function pointer
itself does not count. For example, to protect the second argument of
a callback with signature `double callback(double x, int64_t owner)`,
use the following graph.

```coil
use armature::builtins::Native;
use armature::elf::{Module, ReleaseArg};
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Prototype, Width};

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let w = Width::I64;
    let d = Width::F64;
    let b = Block::new([w, d, w]);
    let sig = new Prototype([d, w], d);
    let call = b.push(Node::Indirect(0, [1, 2], sig));
    b.exit = Exit::Return(call);
    let id = m.graph_cleanup_args("apply", new Graph([b], d), [
        new ReleaseArg(0, call, 1, "release_row"),
    ])?;
    let object = m.finish();
}
```

The caller must supply a valid function pointer matching the prototype.
Protected calls accept I32, I64, F32, F64 and Bool argument slots and
[vectors by value](#protect-a-call-that-takes-or-returns-a-vector).
They can return any of those types, Void, a register pair or a
[buffered result](#protect-a-call-with-a-result-buffer).
Only I64 arguments can own resources. The frontend supplies the owners
explicitly. An empty action list works like `Module.graph`.

Armature copies each selected argument from its ABI location into a
private eight-byte slot above the outgoing stack arguments before the
call. This protects the original handles even if the callee overwrites
its parameter slots. One additional slot holds the exception. Calls
with the same stack argument size and ordered release symbols share
a landing pad. `IndirectAt` and `VariadicAt` still record the call
instruction in their `CallLog`. `Module.call_sites` lists named calls only.

See [the complete graph example](../examples/graph_cleanup.coil) for
mixed floating-point and integer parameters, stack owners, direct and
indirect calls, and conditional cleanup. Run
`scripts/check-graph-cleanup.sh --cross` with the tools described above
to check call ranges and throw through the generated functions on all
three Linux targets.

#### Release a local owner outside the argument list

Use `Module.graph_cleanup_values` with `ReleaseValue` from
`armature::elf` when a call can unwind past a live handle. For example,
`probe(index)` takes only an index, but the caller also owns a row.
This function releases the row only if `probe` throws.

```coil
use armature::builtins::Native;
use armature::elf::{Module, ReleaseValue};
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};

fn main() {
    let m = Module::unwind(Native::SystemV64);
    let w = Width::I64;
    let b = Block::new([w, w]);
    let call = b.push(Node::Direct("probe", [1], w));
    b.exit = Exit::Return(call);
    let id = m.graph_cleanup_values("probe_row", new Graph([b], w), [
        new ReleaseValue(0, call, 0, "release_row"),
    ])?;
    let object = m.finish();
}
```

The third field is the owner's **local value ID** in the call's block.
Here it means parameter zero of `probe_row`. You can also use the ID
returned by an earlier `Block.push`. Pass owners from other blocks as
block parameters. Include any owners passed to the callee in this same
list by their local IDs. Each call accepts up to 256 distinct I64 owners
in the desired release order, independent of its argument count.
The release and exception rules are the same as for `ReleaseArg`.

Choose IDs after the frontend finishes optimizing the graph. Keep owner
definitions intact during those optimizations, even if cleanup is their
only use. Supply IDs from that graph directly. Armature tracks owners
when it splits I128 values, builds division loops, or expands SIMD
kernels into scalar operations. The owner itself must still be an I64.
For an I128 value, select the appropriate word with `Node::Word` first.

Armature saves the owners before placing call arguments. The original
graph, callee prototype, and indirect call log stay intact. An annotation
on a call that division lowering removes as unreachable is rejected.
Remove unreachable blocks before assigning IDs to avoid this error.

See `pressure` in [the example](../examples/graph_cleanup.coil) for more
owners than available registers. The `remapped` function uses the high
word of an I128 sum as an owner after a vector operation.

### Protect a call that returns a pair

Use the same cleanup APIs for I64/I64, F64/F64, I64/F64, F64/I64,
F32/F32, I32/F32 and F32/I32 results. The normal path receives both
fields. An exception skips the result and releases the specified owners.

For pair arguments, call `plan_pairs` on the logical parameter widths
and use `PairPlan.lower_call` before pushing the call into the block.
Use the resulting call ID in cleanup actions. `ReleaseArg` positions count
the lowered ABI slots, including padding. Use `ReleaseValue` for an
independent handle to avoid computing its ABI position. Keep owners in
separate I64 values.

[The pair example](../examples/pair_cleanup.coil) passes a two-word
structure directly and through a function pointer with seven preceding
integer arguments. Run `scripts/check-pair-cleanup.sh --cross` to verify
both the normal return and the original exception on all three Linux
targets.

### Protect a call that takes or returns a vector

All three action types accept an
[ordinary call with vectors](vectors.md#vectors-in-ordinary-signatures)
on the three Linux targets and Windows, direct or through a pointer. This function
releases its handle if `blend` throws.

```coil
use armature::builtins::Native;
use armature::elf::{Module, ReleaseArg};
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};

fn main() {
    let m = Module::unwind(Native::Lp64d);
    let w = Width::I64;
    let v = Width::F32x4;
    let b = Block::new([v, v, w]);
    let call = b.push(Node::Direct("blend", [0, 1, 2], v));
    b.exit = Exit::Return(call);
    let id = m.graph_cleanup_args("blend_row", new Graph([b], v), [
        new ReleaseArg(0, call, 2, "release_row"),
    ])?;
    let object = m.finish();
}
```

A vector counts as one argument position on every target, even on RV64
where the C ABI passes it in two words. Owners must be separate I64
values. To release part of a vector, extract the word first and name it
with `ReleaseValue`. I128 arguments and results are still rejected.

The [vector example](../examples/vector_cleanup.coil) fills both register
banks, puts one owner on the stack after a vector and keeps another out of
the argument list. Run `scripts/check-vector-cleanup.sh --cross` to throw
through its direct and indirect calls on Linux, and
`scripts/run-macos-cleanup.sh` on a Mac.

### Protect a packed SIMD call

On x86-64 and AArch64, on Linux, macOS and Windows, use
`graph_cleanup_values` with `Node::PackedDirect`, `Node::PackedCall` or
`Node::PackedCallAt`.
Use the last form to [record the callback location](calls.md#record-callback-locations)
even when the owner is used only during unwinding. Keep each resource handle
in an I64 local. Pass the call ID and that local's ID to `ReleaseValue`.
For example, `new ReleaseValue(0, first, 1, "drop_owner")` releases local
1 if call `first` in block 0 throws. The handle can be absent from the
callee's arguments. The caller retains it on success.

The two words of a vector describe one ABI argument. Neither
`ReleaseArg` nor `OnUnwind` can select a word at a packed call.
You can still use them at scalar calls in a graph that also calls SIMD
routines, and at
[ordinary calls with vectors](#protect-a-call-that-takes-or-returns-a-vector).

The [packed example](../examples/packed_cleanup.coil) passes nine vectors
and a double, then forwards the result to a function pointer. Its C++
caller expects a two-integer record. Extract both lanes with `Node::Word`
and rebuild that record with `Node::Words`. Returning the packed call
directly leaves the result in a SIMD register. Run
`scripts/check-packed-cleanup.sh --cross` to check both result lanes
and the release order when either call throws.

### Protect a call with a result buffer

Use the [indirect struct result convention](calls.md#indirect-struct-results)
for a large C return value. Pass the destination as the first I64 input
and use the same result marker in the call and its prototype. For example,
`Node::Direct("build", [dst, owner], Width::IndirectResult)` calls a C
function taking one visible handle. To release that handle on exception,
supply `new ReleaseArg(block, call, 1, "drop")` to `graph_cleanup_args`.

Slot zero always counts, even on AArch64 where the destination does
not use a normal argument register. The `OnUnwind` shorthand targets
that slot and is rejected. Both cleanup APIs reject the destination's
local value ID, including a repeat in another argument. The frontend
must keep other aliases of the buffer out of the release list. Use
`ReleaseValue` to protect a separate local owner.

On success, the call returns the destination address in the IR. On a
throw, treat the buffer as uninitialized. A callee writing to memory
may already have written some fields. The cleanup releases only the
owners you specified. On AAPCS64, the three- and four-element F32 and
F64 homogeneous result markers use the same indexing. Their floating
registers are copied into the destination only after a normal return.

[The buffer example](../examples/buffer_cleanup.coil) forwards the
caller's destination to a named function and uses a local stack slot
for a callback. Run `scripts/check-buffer-cleanup.sh --cross` to check
both calls on x86-64, AArch64 and RV64 and all four homogeneous returns
on AArch64.

### Check every exit of an owner

`scripts/check-owner-paths.sh --cross` proves one release per owner for
three graphs on x86-64, AArch64 and RV64. The [graphs](../testing/owner_paths.coil)
show these patterns.

- Two nested owners with an early return, acquired and released around
  borrowing calls.
- A call that takes ownership of its argument. The caller lists the owner
  in the cleanup of earlier calls only.
- A loop that replaces its owner on each iteration.

The [C++ host](../tests/owner_paths.cpp) counts its rows and makes each call
fail in turn, once with an error result and once with an exception. It
compares the order of acquires, reads and releases with a C++ version that
uses destructors. Each graph runs from an object file and from two copies
of a [JIT image](jit.md#release-owners-during-native-unwinding).

### Release owners on Windows

Use `armature::coff::Module::x86_64()` or the
[Windows image](jit.md#windows-x64). Both have `graph_cleanup`,
`graph_cleanup_args` and `graph_cleanup_values` with the rules above, for
the same calls and results. A C++ exception that passes the function
releases the listed owners in order and reaches its original catcher.

```coil
use armature::cleanup_plan::ReleaseArg;
use armature::coff::Module;
use armature::graph::{Block, Exit, Graph};
use armature::ir::{Node, Width};

fn main() {
    let m = Module::x86_64();
    let w = Width::I64;
    let b = Block::new([w, w]);
    let call = b.push(Node::Direct("read_row", [0, 1], w));
    b.exit = Exit::Return(call);
    let id = m.graph_cleanup_args("read", new Graph([b], w), [
        new ReleaseArg(0, call, 0, "release_row"),
    ])?;
    let object = m.finish()?;
}
```

These differ from Linux.

- The object imports `__C_specific_handler` from the C runtime. It needs
  neither `_Unwind_Resume` nor a C++ personality function.
- Windows has one unwinder for everything. The owners are also released
  when `longjmp` or a structured exception that someone handles passes
  the function. An exception that nobody handles ends the process
  without unwinding, as in C++ code.
- With Microsoft's C++ runtime `std::uncaught_exceptions()` is zero in a
  release function. That runtime counts an exception only while it runs
  C++ destructors.
- A pair returned through a hidden buffer doesn't shift the positions of
  `ReleaseArg`. They count the arguments of the call in your graph.

Windows has no landing pad that resumes an exception. It calls a
termination handler, a small function that receives the frame pointer of
the interrupted function, and continues by itself. Armature places these
handlers behind the body, in the same definition. Calls with the same
owners share one. The unwind record of the function names the system
handler and lists the range of every protected call with its handler.
A `NOP` follows each of these calls. Without it a return address could
lie in an epilogue, where the unwinder skips the handler.

`scripts/export-windows-cleanup.sh` builds the examples of this section
for Windows and [checks their records](../tests/coff_cleanup.py).
After `scripts/build-library.sh`, `scripts/export-windows-unwind.sh` adds
[typed groups](handoff.md#handle-cleanup-on-unwind-122) and random programs.
Throw through all of them on Windows with Clang, from Git Bash.

```sh
scripts/run-windows-cleanup.sh target/graph-fixtures target/typed-fixtures
```

To run them on Linux with Wine, set the compilers and the launcher.

```sh
CC="x86_64-w64-mingw32-gcc -static" CXX="x86_64-w64-mingw32-g++-posix -static" \
RUNNER=scripts/run-wine.sh \
    scripts/run-windows-cleanup.sh target/graph-fixtures target/typed-fixtures
```

### Supply a landing pad in machine code

For a custom emitter, begin a fresh trace with `m.frame_trace()` and
`trace.begin()`, then record the stack rules through the landing pad.
Use `m.define_cleanup(name, artifact, regions)?` to commit the artifact
and trace together. Each `new Cleanup(start, end, landing)` from
`armature::cfi` describes the half-open protected byte interval
`[start, end)` and a landing pad offset, all relative to the function.
Supply a nonempty list of ordered, disjoint intervals inside the body.
Landing offsets must be nonzero, inside the body and outside all
protected intervals. Several calls may share one pad. AArch64 and RV64
require four-byte alignment for the start, end and landing offsets.

The emitter is responsible for instruction boundaries, matching the
stack state at each pad and saving the exception pointer from the
target register listed above across cleanup before calling `_Unwind_Resume`. See the
[wrapper implementation](../src/armature/elf_cleanup.coil). The ELF
writer uses `__gcc_personality_v0` with cleanup-only call sites.
On x86-64 the reference uses the GOT. AArch64 and RV64 share one
pointer per object in `.data.rel.ro`, so the loader can relocate the
pointer without writing to `.eh_frame`.
This API adds no catch clauses and does not infer live resources from
ordinary graph calls. The typed Coil adapter still requires its
[explicit failure hooks](coil.md#handle-a-failed-row-share).

## Custom targets

Call `Module::with_target(format)` with an
`armature::builtins::ElfTarget`. Use `ElfTarget::new` with the ELF machine number,
unsigned 32-bit flags, instruction size in bytes, a function compiler and
a graph compiler. Use 1 for variable-length instructions. The size must
be positive and divide the 16-byte function alignment. Invalid descriptors
return `BadMachine`, `BadFlags` or `BadAlignment` before accepting bodies.

The five-argument factory leaves `attributes` and `pointer_relocation` set to `None`. If you used
the positional constructor `new ElfTarget(...)`, switch to
`ElfTarget::new(...)` with the same arguments. A target that needs ELF
build attributes can set `attributes` to `Some((name, kind, bytes))`
before creating a module. Supply a section name without a NUL terminator,
the ELF section type and the complete encoded payload. Armature writes
one non-allocated section with byte alignment. The target owns the format
and should describe the requirements of every body in the module.

For [static pointer fields](#initialize-pointer-fields), built-in targets
select the absolute 64-bit ELF relocation by machine number. On another
machine set `format.pointer_relocation = Some(number)` before constructing
the module. Choose a RELA type that writes the symbol address plus the
signed addend into an eight-byte field. Valid numbers are 1 through
0xffffffff. Invalid overrides return `BadMachine`. Without a mapping the
module still accepts plain data and reports `Unsupported` for pointer fields.

Each compiler receives a `Function` or `Graph` and returns
`Result<armature::Artifact, armature::ir::Error>`. Have the callbacks verify their
input through `generate_artifact` and `generate_graph_artifact` with your backend.
The module snapshots the descriptor at construction. As with built-in
targets, raw definitions must already match the ABI. Use `define` for
plain bytes or `define_artifact` for bodies with fixups. See
[external ELF relocations](targets.md#external-elf-relocations) to supply
machine-specific call, address and DWARF relocation types.
See [adding a native target](targets.md) for the shared lowering interface.

### Custom unwind rules

Use `Module::with_unwind(format, frames)?` with a fresh
`armature::cfi::Frames::new(relocation, ra, initial)` for each module.
This writer supports little-endian ELF64, byte instruction offsets,
eight-byte stack words, a single-byte DWARF return register number
(0–127) and a signed PC-relative four-byte relocation. Supply the ELF
relocation number for that field, the return register number and the
initial DWARF rules as bytes. For example, on x86-64 the relocation is
2, the return register is 16 and the initial rules define the caller's
stack pointer as RSP + 8 and the return address at RSP.

Capture `frames.trace` in the function and graph callbacks. Call
`trace.begin()` before emitting each body, including retries. At each
change call `trace.advance(code.offset())` with the byte offset immediately
after the instruction, then append DWARF instructions to `trace.rules`
with `emit`. Offsets must be nondecreasing. Restore the active frame
rules when layout continues past an exit. The module commits the rules
on successful definition. Supplying a previously committed table or an
invalid relocation number returns `BadMachine`. The target owns the
correctness of the DWARF instructions. See the [x86-64 rules](../src/armature/x64_unwind.coil)
and [callback setup](../src/armature/elf_unwind.coil).

## macOS x86-64

Use `armature::macho::Module::x86_64()` to emit a relocatable Mach-O
object targeting macOS 11.0 or later. The following function calls a C
function declared as `unsigned long adjust(unsigned long, unsigned long)`.

```coil
use armature::macho::Module;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::x86_64();
    let w = Width::I64;
    let _ = m.declare("adjust", [w, w], w)?;
    let f = Function::new([w, w], w);
    f.output = f.push(Node::Direct("adjust", [1, 0], w));
    let _ = m.function("reverse_adjust", f)?;
    let object = m.finish()?;
}
```

Pass source-level C names to declarations, definitions and calls. The
writer adds the Darwin underscore once, so `adjust` becomes `_adjust`.
The methods for adding definitions and checking signatures are the same
as for ELF. Use `finish()?` to handle format limits on file offsets,
symbol counts and section sizes. For raw artifacts, only `X86Call32` and `X86Got32`
relocations with addend -4 are accepted. The writer sets the four-byte
displacement to zero in its output copy for the Mach-O linker.

[The complete example](../examples/macho.coil) writes a module containing
a graph, a forward reference and two calls to the same external symbol.
To produce the object from the repository root on Linux, run

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/macho.coil > combine.o
```

Link `combine.o` with a C definition of `adjust` on macOS, or run
`scripts/check-macho.sh` to build and cross-link the example with a
freestanding C caller and callee and execute the linked code in Unicorn.
The script uses Clang and `ld64.lld` on PATH, falling back to the linker
in a Rust toolchain. Set `LD64_LLD` to supply a linker path explicitly.
Object generation itself needs only Coil and the standard library.

## LoongArch64 Linux

Use `loongarch64` for the little-endian LP64D ABI. The first eight integer
arguments use r4 through r11. Floating arguments use f0 through f7. The
stack is 16-byte aligned. The scalar backend supports I128, floating point,
variadic calls, aggregate returns and scalarized vector operations. All six sequentially
consistent 64-bit atomic helpers are available on the baseline profile.

Use `loongarch64+lsx` or `loongarch64+lasx` for packed integer arithmetic,
bitwise operations, shifts, floating arithmetic and comparisons. Ordinary
kernels always access 16 bytes. Permutations, masks and kernels sharing
live scalar FP registers use scalar expansion. Linux JIT feature detection
reads the LSX and LASX bits in AT_HWCAP.

For a LASX destination, pass `armature::lsx::pair(k)?` to the object
writer's `define` method. This raw leaf requires LASX. It takes an output
pointer followed by up to seven input pointers, each spanning 32 bytes,
and returns the output pointer. It applies the kernel independently to
both halves and rejects kernels that require scalar expansion.

Objects use ELF machine 258 and flags 0x43 for object ABI v1 with double
precision. Direct calls and tail branches use `R_LARCH_B26`. GOT loads
use `R_LARCH_GOT_PC_HI20` and `R_LARCH_GOT_PC_LO12`. For JIT images
pass the destination page size and keep direct branches within ±128 MiB.
The loader registers DWARF frames with the Linux runtime.

Run `scripts/check-loongarch64.sh` to emit the fixtures. Then run
`scripts/run-loongarch64.sh` with QEMU user mode and the LoongArch GNU
C and C++ cross compilers. Set `LOONGARCH_SYSROOT` if the guest libraries
are outside `/usr/loongarch64-linux-gnu`. CI uses Debian trixie to exercise
C interoperability, arithmetic, frame unwinding and JIT cleanup.

## FreeBSD

Select `x86_64-freebsd` for amd64 or `aarch64-freebsd` for arm64.
Both accept the same scalar feature suffixes as their Linux counterparts.
Emitting an object requires no sysroot. Link it with the FreeBSD system
compiler or a cross compiler with a matching sysroot. Objects carry
`ELFOSABI_FREEBSD` (9), including objects with DWARF unwind tables.
Compiled bodies and cache records distinguish FreeBSD from Linux.

Run `scripts/check-freebsd.sh` with Clang, LLD, Unicorn and pyelftools
to link and execute freestanding C callers for both targets. CI runs
`scripts/run-freebsd.sh` inside each FreeBSD guest to test system linking,
C++ exception cleanup and [JIT execution](jit.md#freebsd).

## Android

Use `aarch64-linux-android` for arm64-v8a devices or `x86_64-linux-android`
for x86_64 emulators. Both emit position-independent ELF64 objects for
linking into shared libraries. They use the baseline instruction encoders
without optional CPU extensions. ARM64 reserves X18. Select unwind tables
with `open_object(name, true)` and use the ordinary DWARF line writer for
source maps. Android and Linux have separate cache and compiled-body identities.

Armature emits the object without an SDK. The driver selects the API level
and provides bionic and other dependencies at link time. For example, with
the Android NDK toolchain on PATH and a self-contained object,
link for API 28 and 16 KB pages with

```sh
aarch64-linux-android28-clang -shared -Wl,-z,defs,-z,text,-z,max-page-size=16384 \
    game.o -o libgame.so
```

These targets support ahead-of-time objects only. Image loading, closed
text and exception cleanup are unavailable. To check the freestanding
fixture on Linux, run `scripts/test.sh objects` followed by
`scripts/check-android.sh` with Clang, LLD, Unicorn and pyelftools installed.
The test links a C caller and Armature code, resolves the shared library's
dynamic relocations, then executes it at two addresses. It does not exercise
bionic, JNI, packaging or the Android system loader.

## iOS device and simulator

Select `aarch64-apple-ios` for a device or `aarch64-apple-ios-sim` for
the Apple Silicon simulator. Both use the [Apple arm64 ABI](#apple-silicon)
and the Armv8.0 baseline. They emit relocatable Mach-O objects with an
iOS 14.0 minimum. The device uses platform 2 in `LC_BUILD_VERSION` and
the simulator uses platform 7. macOS remains platform 1 with minimum 11.0.

Use either name with `open_target`, `open_object` or the built-in registry.
To raise the deployment minimum, pass the packed Mach-O version to
`ios_arm64`. The upper 16 bits hold the major version, followed by 8 bits
each for minor and patch. This example selects simulator 15.2.1 and
requests compact unwind records.

```coil
use armature::targets::{Environment, TargetSpec};

fn main() {
    let spec = TargetSpec::ios_arm64(Environment::Simulator, 0x000f0201)?;
    let writer = spec.open_object(true)?;
}
```

Use `Environment::Native` for a physical device. Worker bodies and cache
keys include both the environment and minimum version. A compiled body
can only be installed into a matching destination. Both iOS targets
reject in-memory images. Use separate archives for each platform and
let Xcode link and sign the application.

To try the [Mach-O example](../examples/macho.coil) on Linux, run these
commands from the repository root with Coil and LLVM on your path.

```sh
mkdir -p target
for arch in aarch64-apple-ios aarch64-apple-ios-sim; do
    coil --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        examples/macho.coil -- "$arch" > "target/$arch.o"
    llvm-ar rcs --format=darwin "target/$arch.a" "target/$arch.o"
done
```

The example imports `adjust` from its C caller. Run `scripts/check-macho.sh`
to link the archives with freestanding Clang callers and exercise them
under Unicorn. This checks the calling convention, relocations and
compact unwind output without an Apple SDK. It does not launch an iOS app.

## Apple Silicon

Use `armature::macho::Module::arm64()` for macOS 11.0 or later on
Apple Silicon. To cross-compile the example above from Linux, run

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/macho.coil -- arm64 > combine-arm64.o
```

For raw code or artifacts, pass `new Arm64()` from
`armature::darwin` to `generate`, `generate_artifact`, `generate_graph`
or `generate_graph_artifact`. Use `Module::arm64()` with the same
undecorated C names and `finish()?` as on x86-64. Each raw definition
must contain whole four-byte instructions. A named call uses an
aligned `ArmCall26` relocation with zero addend. An address uses
`ArmGotPair` with zero addend and both instruction immediates cleared. The writer emits
`ARM64_RELOC_BRANCH26` on a BL instruction.

Pass scalar parameters in source order. Armature assigns integer and
floating registers independently and lays out overflow arguments at
their natural alignment. Two adjacent stacked Bool arguments use one
byte each. Two stacked I32 or F32 arguments use four bytes each.
I128 can start in an odd-numbered register. When only X7 is available,
the pair and subsequent integer parameters go on the stack, with the
pair aligned to 16 bytes. Generated code leaves X18 reserved and saves
X29 and X30 together in a frame record for non-leaf functions.

Both macOS targets support [variadic C calls](calls.md#variadic-c-calls) and
[static data](#export-static-data). Use [macOS source maps](#macos-source-maps) for debugging. The Linux
cross-link test runs both architectures in Unicorn, including
[Apple-specific stack and wide argument cases](../tests/darwin.c).

### Apple Silicon struct arguments and results

Describe the C struct with a natural [LP64 layout](memory.md#c-structs-and-arrays).
Use `darwin::record_argument(layout)?` for an inline argument and
`darwin::record_result(layout)?` for a return type. Plan all parameters
together so a group that cannot fit in the remaining registers moves to
the stack as a unit.

For example, this function accepts `struct point { float xy[2], z; }`,
exchanges the first and last fields and calls `long consume(struct point)`.

```coil
use armature::darwin::{record_argument, word_plan};
use armature::ir::{Function, Node, Width};
use armature::layout::{Layout, LayoutError};
use armature::macho::Module;
use armature::word_args::{Argument, PlanError};

fn point() -> Result<Argument, LayoutError> {
    let s = Layout::scalar(Width::F32);
    return record_argument(Layout::record([s.array(2)?, s])?);
}

fn wrapper(Argument arg) -> Result<Function, PlanError> {
    let plan = word_plan([arg])?;
    let f = Function::new(plan.slots(), Width::I64);
    let fields = plan.incoming(f);
    let values = plan.outgoing(f, [fields[2], fields[1], fields[0]])?;
    f.output = f.push(Node::Direct("consume", values, Width::I64));
    return Ok(f);
}

fn main() {
    let arg = match point() {
        Ok(value) => value,
        Err(_) => { raise "invalid record"; },
    };
    let f = match wrapper(arg) {
        Ok(value) => value,
        Err(_) => { raise "invalid signature"; },
    };
    let m = Module::arm64();
    if m.function("reverse_and_consume", f).is_err() || m.finish().is_err() {
        raise "generation failed";
    }
}
```

Include scalar arguments as
`Argument::Scalar(width)` from `armature::word_args`. The planner accepts
I32, I64, Bool, F32 and F64 scalars alongside structs. Keep I128 on the
standalone scalar path. Use `plan.slots()` for declarations and definitions.
The IDs passed to `outgoing` have the same order as those from `incoming`.

| Record | IDs in the plan | Result |
| --- | --- | --- |
| One to four floats or doubles of the same type | One per field in declaration order, including nested arrays | One to four FP registers |
| Other records up to 8 bytes | One I64 containing the raw bits | X0 |
| Other records of 9 to 16 bytes | Two I64 words in memory order | X0 and X1 |
| Other records over 16 bytes | Pointer to a private copy | Caller storage in X8 |

A stacked float group keeps four-byte alignment. Integer carriers occupy
eight bytes each. Ignore bits outside the declared layout. Use
`WordRecord` or `WideRecord` for [integer fields](calls.md#small-structs-by-value).
For a large argument, use `darwin::large_argument(layout)?` and add its
`argument()` to the plan. Use its [copy helpers](calls.md#large-struct-arguments)
before passing an object onward. The inline classifier rejects records
that require a private copy. Both classifiers reject alignment above eight.

If `ir::buffer_result(result)` is true, use
`darwin::indirect_word_plan(visible_args)?`. The first ID is the IR
destination and all eight ordinary integer registers remain available.
For three or four [floats](calls.md#float-struct-results) or
[doubles](calls.md#three-and-four-double-results), the emitter transfers
the fields between this storage and the FP return registers. Other
[buffer results](calls.md#indirect-struct-results) use the caller's
destination directly. See the [linked example](../testing/darwin.coil)
and its [C caller and callees](../tests/darwin.c).

## macOS compact unwind

For a system stack walk, use `armature::macho::Module::unwind_arm64()`
or `Module::unwind_x86_64()`. Use the usual `function` and `graph`
methods. Both constructors keep a frame pointer for every typed
definition, including leaves. The default `arm64()` and `x86_64()`
constructors skip the compact unwind section.

The [Mach-O example](../examples/macho.coil) uses these constructors.
Each typed function gets a 32-byte entry in `__LD,__compact_unwind`
and an eight-byte relocation. The linker converts the records into
`__TEXT,__unwind_info`. Intel frames save RBP and Apple Silicon frames
save X29 and X30. The record also names the
[preserved registers](calls.md#preserved-registers) in the frame: RBX and
R12 to R15, or pairs from X19 to X28 and D8 to D15. As with ELF, raw bodies supplied via `define` and
`define_artifact` get no inferred metadata.
Terminal traps retain the frame record so a debugger can walk the stack.

To release owners when an exception passes, use `graph_cleanup`,
`graph_cleanup_args` or `graph_cleanup_values` as
[on Linux](#protect-a-direct-graph-call). Those functions add
`__gcc_personality_v0` and a table in `__TEXT,__gcc_except_tab` to their
record. No DWARF fallback is needed. Link with `clang++`.

A compact record describes one frame for the whole body. Every call and
trap therefore runs after the saves, or in a function without any. Between
the frame record and the last save, and after the first reload, the record
doesn't hold. A profiler that stops there still finds the callers, but not
the values of their preserved registers. Clang's code has the same limit.
Armature stores the registers relative to the frame pointer, which lets
LLDB find them on its own when it stops there. JIT images use
[DWARF rules](jit.md#walk-the-stack), which are exact at every instruction.

To try the native test on macOS, copy the corresponding object from
`scripts/check-macho.sh` into `target/` and run

```sh
clang++ -std=c++17 -O2 tests/macos.cpp "target/macho-$(uname -m).o" -o target/check-macos
target/check-macos
```

The test calls the generated code from C++ and throws from a callback
to check propagation and cleanup in the surrounding C++ frames.
`scripts/run-macos-cleanup.sh` throws through protected direct and indirect
calls with stack arguments, several owners, pairs, vectors and result
buffers.
Its objects come from the same script.

## Windows ARM64

Select `TargetSpec::parse("aarch64-windows")?` or use
`armature::coff::Module::arm64()` for baseline code. The optional
`+lse` profile enables ARMv8.1 atomic instructions. This experimental
target implements the native Windows ARM64 ABI for fixed signatures.
Use a fixed-signature wrapper for variadic C calls. ARM64EC and ARM64
CodeView output are unsupported.

Integer arguments use X0–X7 and floating-point arguments use V0–V7.
X18 is reserved. The frame pointer and link register are saved as a pair,
and the stack stays 16-byte aligned. The emitter spills values across
calls instead of using additional nonvolatile registers. Raw leaf
definitions must preserve SP, LR and all nonvolatile registers. A raw
framed definition must start with `stp x29, x30, [sp, #-16]!` and
`mov x29, sp`, and restore the pair with `ldp x29, x30, [sp], #16`
immediately before each return or tail branch.

Typed definitions always emit ARM64 `.pdata` and `.xdata`, including
when the optional DWARF flag is off. A single unwind range can cover
up to 262143 instructions. Split larger functions before emission.
Calls use BRANCH26. Symbol addresses use ADRP and ADD with
PAGEBASE_REL21 and PAGEOFFSET_12A relocations. For DLL imports, use
linker thunks or supply explicit address slots.

Use `open_cleanup(spec)?` for protected calls. The generated scope
table references `__C_specific_handler`. Link against the Windows
runtime when using cleanup. Each termination function has its own
unwind record and receives the interrupted frame pointer in X1.
See [JIT registration](jit.md#windows-arm64) for in-memory code.

Run `scripts/check-windows-arm64.sh` with Coil, Clang, LLD and Unicorn.
The [fixture](../examples/windows_arm64.coil) emits an object and a JIT
image. The check links a freestanding C caller and callback, then runs
both paths at two addresses. The Windows ARM64 CI job uses the same
fixture to test exception dispatch on Windows.

## Windows x64

Use `armature::coff::Module::x86_64()` for an AMD64 COFF object. This
experimental target uses the Microsoft x64 calling convention. Pass the
C symbol name without a prefix. For example, this definition exports
`double forward(int tag, double value)` and calls an external function
with the same prototype.

```coil
use armature::coff::Module;
use armature::ir::{Function, Node, Width};

fn main() {
    let m = Module::x86_64();
    let d = Width::F64;
    let f = Function::new([Width::I32, d], d);
    f.output = f.push(Node::Direct("consume", [0, 1], d));
    let _ = m.function("forward", f)?;
    let object = m.finish()?;
}
```

Use the same `declare`, `function`, `graph`, `define` and `define_artifact`
methods as for ELF. Handle `finish()?` errors for oversized objects.
Raw artifacts must use Win64 code and `X86Call32` or `X86Address32` fixups with addend
-4. The writer emits `IMAGE_REL_AMD64_REL32` with an inline zero
displacement and keeps the original code intact. Long symbol names
go in the COFF string table. To generate the
[complete example](../examples/coff.coil) on Linux, run

```sh
coil --fold-calls off --root src --root ../coil-stdlib/src examples/coff.coil > combine.obj
```

For raw code or artifacts pass `new Win64()` from `armature::win64` to
`generate`, `generate_artifact`, `generate_graph` or `generate_graph_artifact`.
Use fixed prototypes with I32, I64, Bool, F32 or F64. On Windows C
`long` is 32 bits. Use `int64_t` or `uint64_t` for I64 values.

| Source position | Integer or pointer | Floating point |
| --- | --- | --- |
| 1 | RCX | XMM0 |
| 2 | RDX | XMM1 |
| 3 | R8 | XMM2 |
| 4 | R9 | XMM3 |
| 5 and later | Eight-byte stack slots | Eight-byte stack slots |

The example receives `tag` in RCX and `value` in XMM1. The caller
reserves 32 bytes of home space even for a zero-argument call. The
fifth argument starts at offset 32 from the caller's pre-call RSP.
Integer results use RAX and floating results use XMM0. For C results
returned via memory, use `Width::IndirectResult` with the destination
address in the first I64 position. This shifts the visible arguments
by one. See [the mixed callback and result example](../testing/win64.coil).

Use scalar wrappers for I128 interfaces. [Inline vector kernels](vectors.md#inline-operations-in-functions-and-graphs)
can use XMM0–5 in integer-only functions, just like
[standalone vector functions](vectors.md#selecting-the-platform-vector-abi).
When scalar values use SIMD registers, inline kernels use XMM4 and XMM5.
Kernels that exceed the available registers expand to scalar operations.
Large local and outgoing allocations [probe the stack](memory.md#large-frames-and-guard-pages)
before moving RSP. For [variadic C calls](calls.md#variadic-c-calls), the caller
also populates the integer registers for floating-point arguments in
the first four positions. DLL import tables are still pending.

### Windows x64 source maps

Use `armature::coff::Module::x86_64()` with the same
[`Line` rows and `call_sites` API](#linux-source-maps) as ELF.
`finish_debug(rows)?` appends a CodeView C13 `.debug$S` section to
the object. Ordinary `finish()` leaves the debug section out. Both
methods retain the [unwind records](#windows-x64-stack-walking)
for typed functions.

Each mapped function has a procedure record and a line table. Each
line entry uses a byte offset from the function start. Consecutive
entries may refer to different source files. The linker resolves the
section and offset of every mapped function, so the object can be
placed anywhere in the final code section.

Use one-based line numbers up to `0xffffff`, excluding the reserved
CodeView values `0xfeefee` and `0xf00f00`. Columns range from 1 to
65535, with zero for unknown. Out-of-range positions and function
names too large for a 16-bit record length cause an error. File paths
are stored without checksums. Armature does not read the source files.

Pass `/debug:full` and `/pdb:app.pdb` to `lld-link` when linking the
application. Keep the matching PDB with the executable for source
breakpoints and backtraces. The records cover function names and
source positions. See [the archive example](coil.md#debug-a-windows-archive).

### Windows x64 arguments and moving locals

Use `finish_debug_locals(rows, scopes)?` for lexical variables alone.
To also describe arguments, use the COFF module's
`finish_debug_parameters(rows, parameters, scopes)?`. Import `Parameters`,
`Variable`, `Location`, `LocationRange`, `Scope` and `Scalar` from
`armature::dwarf`. The [Windows example](../examples/windows_locals.coil)
uses the following machine locations.

```coil excerpt
let second = new Variable("second", Scalar::I64, Location::Register(1));
let parameters: Vec<Parameters> = [new Parameters(id, [second])];
let home = Location::Ranges([
    new LocationRange(3, 8, Location::Register(0)),
    new LocationRange(8, 18, Location::Relative(7, 8)),
]);
let saved = new Variable("saved", Scalar::I64, home);
let scopes: Vec<Scope> = [new Scope(id, 0, 23, [saved])];
let bytes = m.finish_debug_parameters(rows, parameters, scopes)?;
```

Here `id` is the function ID from the module. Supply one nonempty group
per described function in ascending ID order. Each needs a source row.
List known arguments in declaration order with unique names. A parameter
appears at procedure scope with the CodeView parameter flag. A nested
block may shadow it.

Use [function-relative byte ranges](#track-a-moving-value) for values
that move or become unavailable. The example saves RAX into the first
Win64 home slot at `[RSP + 8]`. The debugger can find `saved` from byte
3 through byte 17. Armature splits long intervals into records of at
most 61,440 bytes. The linker relocates each range when building the PDB.

Parameters and range entries accept registers and register-relative
memory. Boolean and integer constants up to 64 bits are supported as
single-location lexical locals. Add a [function signature](#windows-x64-function-signatures)
to describe the return type and arguments whose locations are unknown.
For expanded calls, use [inline frames](#windows-x64-inline-frames).
Run `scripts/check-windows-locals.sh` with `llvm-readobj`, `lld-link`
and `llvm-pdbutil` to check both the object and linked PDB.

### Windows x64 wide integer locations

Use `Scalar::I128` or `Scalar::U128` to control signedness. Use
`Location::Relative(7, offset)` for a contiguous 16-byte value at
`RSP + offset`. If the entire value is in one XMM register, pass
`Location::Register(17)` for XMM0 through `Location::Register(32)`
for XMM15. For separate words, supply the least significant word
first. In the [Windows example](../examples/windows_locals.coil), this
view combines the subtotal in RAX and the fifth argument on the stack.

```coil excerpt
let words = Location::Words([Location::Register(0), Location::Relative(7, 40)]);
let value = new Variable("subtotal_fifth", Scalar::I128, words);
let scope = new Scope(id, 18, 22, [value]);
```

Use the same locations in `Parameters` or in each entry of
`Location::Ranges`. When a word moves, start a new interval describing
both words. Each word needs a 64-bit general register or a memory
location. A constant piece, a missing word or a single general register
for the entire value is rejected. The writer records both pieces under
one local name and relocates their ranges independently when linking.

For [automatic watches](blocks.md#debug-wide-integers-and-first-class-vectors)
use the original I128 value ID. Armature follows register saves at a
call. This works for internal I128 values. Passing I128 across the
Windows ABI still requires [explicit adaptation](calls.md#128-bit-integer-arguments).

### Windows x64 vector locations

Use `Scalar::Vector(lane)` with a [matching lane type](blocks.md#debug-wide-integers-and-first-class-vectors).
The [Windows example](../examples/windows_locals.coil) combines two
64-bit registers into a four-element signed array.

```coil excerpt
let pair = Location::Words([Location::Register(2), Location::Register(1)]);
let lanes = new Variable("lanes", Scalar::Vector(Lane::I32), pair);
```

Import `Lane` from `armature::dwarf`. Here `lanes[0]` starts at the low
bits of RCX and `lanes[2]` starts at the low bits of RDX. CodeView uses
a 16-byte `LF_ARRAY` record for each distinct element type in the module.
Local variables, physical and inline parameters, and source signatures
share the same array records. The [wide integer location rules](#windows-x64-wide-integer-locations)
also apply to vectors. Use a single XMM register for a packed value or
two words for a materialized vector.

### Windows x64 function signatures

Use `armature::codeview::Signature` to describe the complete source
signature of a mapped Windows x64 function. Location information is
optional. For example, the [Windows leaf](../examples/windows_locals.coil)
has five signed 64-bit arguments and a signed 64-bit result. Only the
second argument has a formal parameter location in this example.

```coil excerpt
let w = Scalar::I64;
let signatures: Vec<Signature> = [
    new Signature(id, [w, w, w, w, w], Some(w), false),
];
let second = new Variable("second", w, Location::Register(1));
let parameters: Vec<Parameters> = [new Parameters(id, [second])];
let bytes = m.finish_debug_signatures(rows, signatures, parameters, scopes)?;
```

Use the same function ID as the source rows. List signatures in strictly
increasing ID order. Omit functions whose signatures are unknown. The
writer keeps their existing untyped procedure records.

- Supply all fixed argument types in source order, including optimized-out
  values. Known parameter locations must match those types in order.
  Use `Vec::new()` for omitted parameter groups or scopes.
- Pass `None` for a void result. Set the final flag to `true` for a
  variadic function. Armature appends the ellipsis automatically.
- Supported types are `I8`, `U8`, `I16`, `U16`, `I32`, `U32`, `I64`, `U64`,
  `I128`, `U128`, `F32`, `F64`, `Bool` and `Vector(lane)` from `armature::dwarf::Scalar`.
  With a type table, you can also pass [data and function pointers](#windows-x64-data-and-function-pointers).
  The CodeView argument record
  fits 16,318 entries including the ellipsis. These limits apply to
  debug metadata. The API leaves machine code and calling conventions
  unchanged.

The writer emits `.debug$T` for signatures, pointer and vector types, and inline function IDs.
Functions with the same argument types share a list. Matching results
also share the procedure type. To inspect the linked records, run
`llvm-pdbutil dump --types --symbols app.pdb` and follow the procedure's
type index to `LF_PROCEDURE` and its parameter list to `LF_ARGLIST`.
Low-level callers constructing `codeview::Symbols` directly must supply
a final `types` byte vector. Use `[]` for an untyped object.

### Windows x64 data and function pointers

Set `DebugInfo.types` to a table of `Type::Pointer`, `Type::Array`,
`Type::Record`, `Type::Union`, `Type::Tagged`, `Type::Enumeration` and `Type::FunctionPointer`
entries from `armature::dwarf`. Reference them
by zero-based index with `Scalar::Type(i)`. The same table applies to
locals, parameters, return types and inline frames. Use
`finish_typed_debug_info` to include a physical function signature
or `finish_debug_functions` for [inline signatures](#windows-x64-inline-frames)
as well. Use `finish_debug_info` when only variable types are known.

In [windows_callbacks.coil](../examples/windows_callbacks.coil),
`select_callback` takes two callback pointers, a sample address and a pointer
to a fixed array.
It returns the first callback unchanged.

```coil excerpt
let score = Scalar::Type(0);
let report = Scalar::Type(1);
let sample = Scalar::Type(2);
let buffer = Scalar::Type(3);
let samples = Scalar::Type(4);
info.types = [
    Type::FunctionPointer([sample, Scalar::F64], Some(Scalar::I64), false),
    Type::FunctionPointer([Scalar::U32], None, true),
    Type::Pointer(Scalar::U16),
    Type::Pointer(samples),
    Type::Array(Scalar::U16, 16384),
];
let signature = new Signature(id, [score, report, sample, buffer], Some(score), false);
let bytes = m.finish_typed_debug_info(info, [signature])?;
```

The first callback takes a pointer to a U16 and a double. The second
returns void and accepts a U32 followed by a variadic tail. A function
pointer already includes the eight-byte pointer. A further
`Type::Pointer(score)` describes a pointer to a slot holding that callback.

Use a general register, relative memory location or a list of ranges
for the pointer value. In the example, `score` enters in RCX and the
local `selected` is in RAX at the return instruction. Pointer constants
and split locations are unsupported. The Windows type table accepts
forward references and nested pointers. Recursive pointers need a
named record, union or tagged type in the cycle. Missing entries are
rejected.

### Windows x64 fixed arrays

Use `Type::Array(element, count)` for contiguous, zero-based elements.
The count must be positive and the total byte size must fit a signed
64-bit integer. Nest arrays by referencing the inner array with
`Scalar::Type`. For example, an array of three rows of four floats
uses `[Type::Array(Scalar::F32, 4), Type::Array(Scalar::Type(0), 3)]`.

In the example above, `buffer` holds the address in R9. To inspect the
32,768 bytes it points to, add the following local to a scope where R9
still holds the address.

```coil excerpt
let view = new Variable("samples", samples, Location::Relative(9, 0));
```

Use `Location::Relative` for an array or `Location::Ranges` with a
relative location in every interval. For a 16-byte value held in an
XMM register, use `Scalar::Vector`. Both forms can share an `LF_ARRAY`
record when the element type and byte length match.

Run `scripts/check-windows-callbacks.sh` with `llvm-readobj`, `lld-link`
and `llvm-pdbutil`. The test follows each `LF_POINTER` to the referenced
type in the COFF object and again in the linked PDB. Equal pointer and
procedure types share records even when their source indices differ.

### Windows x64 records and unions

Use the same [record](#inspect-pointers-and-records) and
[union](#inspect-untagged-unions) layouts as for DWARF. Supply sizes
and field offsets in bytes for the target ABI. Each record, union or tagged type
needs a distinct name in the module so the debugger can match forward
declarations to complete definitions.

In [windows_records.coil](../examples/windows_records.coil),
`next_node` receives a pointer in RCX and returns the first field in RAX.
The node also contains a four-byte union. Its two fields let you inspect
the same bits as a float and an unsigned integer.

```coil excerpt
let pointer = Scalar::Type(0);
let node = Scalar::Type(1);
let sample = Scalar::Type(2);
let fields: Vec<Field> = [
    new Field("next", pointer, 0),
    new Field("sample", sample, 8),
    new Field("count", Scalar::U32, 12),
];
info.types = [
    Type::Pointer(node),
    Type::Record("Node", 16, fields),
    Type::Union("Sample", 4, [new Field("value", Scalar::F32, 0), new Field("bits", Scalar::U32, 0)]),
];
let head = new Variable("head", pointer, Location::Register(2));
let current = new Variable("current", node, Location::Relative(2, 0));
let payload = new Variable("payload", sample, Location::Relative(2, 8));
```

Use `head` as a parameter and put `current` and `payload` in a scope
where RCX holds the address. For moving values, every interval in
`Location::Ranges` must use a relative memory location. A record can
have padding or no fields. A union needs at least one field and every
field starts at offset zero. CodeView allows up to 65,535 fields per
type. References through pointers can be recursive. Embedding a type
inside itself by value is invalid, including through arrays or unions.

Run `scripts/check-windows-records.sh` to check the recursive pointer,
member types, byte offsets and variable locations in the object and
linked PDB.

### Windows x64 tagged variants

Use the same [tagged layout](#inspect-tagged-variants) as for DWARF.
CodeView exposes a union of views over the original storage. **Read the
tag first.** All payload views are visible, including inactive cases.
Only the matching case describes the current value.

In [windows_variants.coil](../examples/windows_variants.coil), the
16-byte `Choice` object has a payload at byte 0 and an `Operation` enum
at byte 8. The enum uses an unsigned 32-bit integer. The example puts
`Choice` at type index 1 and `Operation` at index 2.

```coil excerpt
Type::Tagged(
    "Choice",
    16,
    new Field("tag", Scalar::Type(2), 8),
    [
        new Variant(1, [new Field("debit", Scalar::I64, 0)]),
        new Variant(2, [new Field("credit", Scalar::U64, 0)]),
    ],
)
```

For a local named `choice`, inspect `choice.header.tag`. The field after
`header` keeps the source tag name.

| Stored tag | Payload to inspect |
| --- | --- |
| `Debit` (1) | `choice.case_0x00000001.debit` |
| `Credit` (2) | `choice.case_0x00000002.credit` |

Case names use the raw bits in lowercase hexadecimal with two digits
per byte. An `I8` tag of −1 selects `case_0xff`. A true Boolean selects
`case_0x01`. An empty case has no payload fields. If no case matches,
only the tag is meaningful. The header uses one union member, leaving
room for up to 65,534 cases.

Use a memory location for the whole object, or pass a pointer and
dereference it in the debugger. Run `scripts/check-windows-variants.sh`
to verify the tag, case names and field offsets in COFF and the linked PDB.

### Windows x64 integer enums

Use the [shared enum declaration](#inspect-integer-enums) for a function
signature, parameter, local, array element or pointer target. The
[Windows enum example](../examples/windows_enums.coil) describes a
function that returns its argument unchanged.

```coil excerpt
let entries = [
    new Enumerator("Reverse", -7),
    new Enumerator("Neutral", 0),
    new Enumerator("Forward", 1),
    new Enumerator("Ahead", 1),
];
info.types = [Type::Enumeration("Direction", Scalar::I16, entries)];
let direction = Scalar::Type(0);
let signature = new Signature(id, [direction], Some(direction), false);
let input = new Variable("input", direction, Location::Register(2));
info.parameters = [new Parameters(id, [input])];
```

Use the same register numbers as for the underlying integer. With
`I16`, register 2 selects CX and register 0 selects AX. Both symbols
retain the `Direction` type. An enum can also live in memory or move
between registers and memory across ranges. For a constant local use
`Location::Constant(-7)`. The value must fit the underlying type.

CodeView stores the enumerator count in 16 bits, allowing up to 65,535
names. Armature splits long lists across linked field records while
preserving declaration order. Each individual name and its associated
data must fit a CodeView record of at most `0xff00` bytes.

Run `scripts/check-windows-enums.sh` to inspect both the COFF object
and linked PDB with LLVM. It checks the alias names, signed constant,
signature and register widths.

### Windows x64 inline frames

Use `finish_debug_info(info)?` to retain logical calls in a linked PDB.
The [nested example](../examples/windows_inline.coil) emits one machine
function, `double_input`. At byte 7 a debugger can show `accumulate`
at line 8, called by `combine` at line 6 and `double_input` at line 3.

For [source-aware graph expansion](blocks.md#preserve-source-locations-through-inlining),
compile with `TargetSpec::parse("x86_64-windows")?`. Given the resulting
`output` and a COFF module `m`, register the generated Win64 frame
and attach the source tables.

```coil excerpt
let id = m.define_frame_artifact("root", output.artifact)?;
let info = DebugInfo::new(output.rows(id));
info.sites = output.sites(id);
info.scopes = output.scopes(id);
let object = m.finish_debug_info(info)?;
```

Import `DebugInfo` from `armature::dwarf`. For hand-written leaves
without the Win64 frame prologue use `m.define` or `m.define_artifact`.
Use `m.finish_typed_debug_info(info, signatures)?` to include
[physical function signatures](#windows-x64-function-signatures).

- Follow the [inline range ordering rules](#inspect-inline-calls).
  Each site needs a source row at its first byte. Rows describe the
  innermost executing statement. The site supplies the caller's file,
  line and column. Add a row where the caller resumes to identify its
  next statement. CodeView position limits apply at every depth.
- Repeated calls with the same name and signature share one inline
  function ID. Overloads with different signatures receive distinct IDs.
  Qualify names to distinguish unrelated callees with identical types.
  The writer records each occurrence's file, line and offsets separately.
- Put physical arguments in `info.parameters` and use zero-based site
  indices for `info.inline_parameters`. Both accept [register and memory
  ranges](#windows-x64-arguments-and-moving-locals). A lexical block
  matching an inline interval belongs to its innermost call.
- Windows debuggers show the variables of a lexical block inside an inline
  call in the frame of the physical function. The writer therefore writes
  them directly in the call and uses the block only to limit their ranges.
  A debugger lists such a variable during the whole call and gives it no
  value outside its block. A constant that does not hold throughout the
  call has no value at all, because CodeView cannot limit its range.
- Leave `info.metadata` and `info.subprograms` at their defaults.
  Use `info.types` for [pointers](#windows-x64-data-and-function-pointers).
  Each inline annotation record must fit in 61,440 bytes.

To describe both the physical and inlined function types, use
`finish_debug_functions(info, signatures, inline_signatures)?`. Both
lists use `armature::codeview::Signature`. The first uses function IDs.
The second uses zero-based indices into `info.sites`, just like
`info.inline_parameters`. Supply each list in increasing ID order.
Omit unknown signatures. The writer keeps untyped sites distinct from
typed sites and checks known argument locations against each signature.

For the nested example, `double_input` takes one I64. Its two helpers
each take two I64 values and return one I64. They share a procedure
type while keeping their own names and call locations.

```coil excerpt
let w = Scalar::I64;
let signatures: Vec<Signature> = [new Signature(id, [w], Some(w), false)];
let inline_signatures: Vec<Signature> = [
    new Signature(0, [w, w], Some(w), false),
    new Signature(1, [w, w], Some(w), false),
];
let bytes = m.finish_debug_functions(info, signatures, inline_signatures)?;
```

Run `scripts/check-windows-inline.sh` with LLVM and LLD. The script
checks the COFF records and links a PDB. With `llvm-pdbutil` and
`llvm-symbolizer` installed it also checks the frame nesting and
resolves all six example instructions back to their source lines.

### Check source lines on native Windows

Run `scripts/check-windows-debug.sh` on the build host. It checks the
local and inline examples and links both objects into one Windows DLL.
Copy `target/armature-debug.dll` and `target/armature-debug.pdb` together
to the Windows checkout's `target` directory. The DLL refers to the PDB
by file name so the build host's path is unnecessary.

From the repository root on Windows x64 with Clang and the Windows SDK,
run the following in PowerShell.

```powershell
clang -O2 tests/windows_debug.c -ldbghelp -o target/windows-debug.exe
./target/windows-debug.exe
```

The [native test](../tests/windows_debug.c) calls both exports and
uses Microsoft DbgHelp to look up their source files. It checks entry,
nested calls and the return to the physical frame at the six instruction
boundaries of `double_input`. The Windows CI job downloads the matching
DLL and PDB from the Linux build.

### Windows x64 stack walking

Use `m.function` or `m.graph` to include a sorted range in `.pdata`
for each generated body. The linker resolves the start, exclusive end
and shared `.xdata` address with image-relative relocations. The
version 1 unwind record describes the saved RBP and the frame pointer
established before locals and outgoing argument space. Each typed
function currently spends one stack word on the saved RBP, including
leaf functions. A terminal trap keeps the saved RBP for stack walking.

A function that keeps values in [preserved registers](calls.md#preserved-registers)
saves all of them in the prologue, because the system can only describe
saves there.

```asm
push rbp
push rbx                     ; RBX, RSI, RDI, R12 to R15
push rsi
sub  rsp, 16                 ; only with XMM registers
mov  rbp, rsp
movaps [rsp], xmm6           ; after RBP is set, as Windows requires
```

Its record has one unwind code for each instruction. Functions with the same
saves share a record. Armature pushes an even number of registers where it
can, which keeps the stack aligned without padding. The writers
[read the codes](../src/armature/win64_saves.coil) from the prologue, so
cached and separately compiled bodies need no extra data.

For an inspection compiled for `x86_64-windows`, use
`armature::coff::Module::x86_64()` and call
`m.define_frame_artifact(name, inspected.artifact)`. This keeps relocations
and writes the same unwind record as a typed definition. It checks for
an Armature prologue: `push rbp`, `mov rbp, rsp` and only the register
saves above.
The caller must ensure the frame remains valid and all exits follow the
Win64 frame convention. The generic `define` and `define_artifact` methods
accept opaque machine code and omit unwind records. For dynamically loaded bytes the host still
has to register function tables. These records install no exception
handlers. [Protected calls](#release-owners-on-windows) have their own.

### Windows x64 C structs

For an eight-byte result with two floats or one float and one 32-bit
integer, use `F32Pair`, `F32I32` or `I32F32` in the declaration and
at each call. Windows returns all eight bytes in RAX. For by-value
parameters use [the signature planner](calls.md#planning-fixed-pairs-as-single-values)
to obtain one integer slot per compact record.

For a result consisting of two I64 or F64 fields, use the ordinary
[typed pair](calls.md#two-word-integer-results) in both the function
and its call signatures. The Windows target adds the hidden destination
in RCX, shifts user arguments and returns the address in RAX. Calls
reuse a 16-byte aligned temporary per block, loading both fields before
the next call. Do not supply an extra argument for these result widths.

For other layouts or explicit control over the buffer, follow the
manual convention below.

Use `armature::win64::Record::new` with a naturally aligned
`Layout::record` (maximum alignment 8). Include array fields and
nested records in the layout. The padded size selects the convention.
Packed records, custom alignment and C++ object semantics are outside
this interface.

| Size in bytes | One argument position | Result |
| --- | --- | --- |
| 1, 2, 4, 8 | Low bits of I64, including float fields | Low bits of RAX |
| All others | I64 address of a writable private copy | Leading I64 destination in RCX, returned in RAX |

Use `record.argument()` and `record.result()` in signatures. Prepend
the destination only when the **result** record is indirect. For example,
this function receives the address of its argument in RDX.

```coil
use armature::coff::Module;
use armature::win64::Record;
use armature::layout::{Layout, LayoutError};
use armature::ir::{Error, Function, Width};

fn pair_type() -> Result<Record, LayoutError> {
    // struct Pair { double x, y; };
    // struct Pair identity(struct Pair input);
    let d = Layout::scalar(Width::F64);
    return Record::new(Layout::record([d, d])?);
}

fn main() {
    let pair = match pair_type() {
        Ok(value) => value,
        Err(_) => { raise Error::Unsupported("invalid record"); },
    };
    let f = Function::new([Width::I64, pair.argument()], pair.result());
    let input = pair.incoming(f, 1);
    f.output = match pair.write_result(f, 0, input) {
        Ok(value) => value,
        Err(_) => { raise Error::Unsupported("record too large"); },
    };
    let m = Module::x86_64();
    let _ = m.function("identity", f)?;
    let bytes = m.finish()?;
}
```

- `incoming(sink, id)` gives a writable address for a parameter or call
  result. It stores only the declared bytes for a direct value. Ignore
  unused register bits.
- `outgoing(sink, source)?` takes an address and produces one argument
  ID. It creates a 16-byte-aligned private copy for indirect arguments.
  For an indirect call result, also supply a separate writable buffer
  as the first argument, for example `Node::AlignedSlot(size, 16)`.
- `write_result(sink, destination, source)?` returns the output ID.
  Direct results ignore the destination. Indirect results require
  disjoint storage or the same ID for a result constructed in place.

These helpers accept a Function, Block or SSA Builder. Inline copies
over 2,048 bytes fail with `PlanError::CopyTooLarge` before emitting
nodes. For larger inputs, use a loop or a runtime copy into independent
aligned storage and pass its address. Account for the total frame limit
when choosing scratch storage. See [the C round trips](../testing/win64.coil).

Run `scripts/check-coff.sh` with Clang, lld-link and Python Unicorn on
Linux. The script also accepts `LLD_LINK` or the linker bundled with a
Rust toolchain. It links a freestanding PE32+ executable without an SDK
and checks C calls, nonvolatile registers and stack usage under emulation.
The same script builds `target/win64.dll`. Copy it to that path on
Windows x64 and run the native test with Clang and the Windows SDK.

```powershell
clang -O2 -funwind-tables tests/windows.c -o target/windows.exe
./target/windows.exe
```

This loads the DLL, checks 256 inputs and uses `RtlVirtualUnwind` to
walk from a C callback through generated code back to its C caller.
