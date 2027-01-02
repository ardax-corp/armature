# Run generated functions on Linux, FreeBSD, macOS and Windows

On Linux, start with [the Coil example](../examples/jit.coil) and its
[typed C bridge](../examples/jit_host.c). From the repository root run
`scripts/check-jit.sh` with Coil, a C compiler and `ar` on PATH.
Set `COIL_STDLIB` if your standard library lives outside
`../coil-stdlib/src`. The example compiles one function, binds two different
implementations of `scale` and checks that each mapping has its own counter.

For a frontend that already emits typed words, use
[compile_typed_image](handoff.md#compile-a-typed-image) to prepare
a plan and optional source rows. The same [ownership rules](handoff.md#opaque-handles-18)
apply to object files and JIT images.

## Choose a host or cross target

For local execution, `armature::jit::host_target()?` returns a baseline
`TargetSpec` for the process ABI. Pass it to
`armature::image::Module::for_target(spec, true)?` and plan with
`armature::jit::page_size()?`. Use the same spec and unwind flag when
compiling worker jobs. Compare `body.platform()` with `spec.platform()`
to check the ABI and features before installing an existing body.
The writer also checks the unwind mode when it accepts the body.

For cross-compilation, parse the destination name with
`armature::targets::TargetSpec::parse(name)?` and pass the destination
page size. The [image planner](images.md) runs without a native runtime.
Only load the result in a matching process.

## Compile an image in parallel

With typed input, pass `(2 << 16) | 3` to `compile_typed_image` for two
compilation threads, scalar optimizations and unwind tables. A
[thread budget](handoff.md#compile-several-functions-in-parallel) changes
only how the plan is compiled. Run `scripts/check-jit-runtime.sh` on
Linux to compare linked bytes and source rows against serial emission
and execute the generated functions with managed Coil handles.

Use [the parallel image example](../examples/parallel-image.coil) to
submit graphs to `armature::parallel::define_all`. Keep a single
`image::Module` on the assembling thread. The callback calls
`define_compiled(name, body)` there, including for unwind-enabled modules.
Give the workers the same target and unwind mode as the image. Finish
the plan after all calls succeed. Only compilation uses worker threads.
The loader and entry-point lifetime rules below still apply.

Run `scripts/check-parallel-image.sh --cross` on x86-64 Linux with GCC
cross compilers and QEMU. It compares direct and scheduled code, import
locations and unwind data, then runs a stack walk through generated code
on x86-64, AArch64 and RV64.

## FreeBSD

Use `x86_64-freebsd` or `aarch64-freebsd`. Build the shared ELF runtime
from `runtime/linux_jit.c` and `runtime/linux_frames.c` on FreeBSD.
Link with `-lgcc_s` for frame registration. See
[`scripts/run-freebsd.sh`](../scripts/run-freebsd.sh) for an example
that throws through generated code and runs its cleanup.

## macOS

For an Intel process select `x86_64-macos`. For an Apple Silicon process
select `aarch64-macos`. Use the architecture and page size of the process
that will execute the image, including when running under Rosetta.
The [cross-build example](../examples/macos_jit.coil) uses 4 KiB for Intel
and 16 KiB for Apple Silicon. Run `scripts/check-macos-jit.sh` with Coil and
Python Unicorn installed. Copy the matching `target/<arch>-jit.bin` to the
same path on the Mac. From the checkout root, run

```sh
clang -O2 -funwind-tables tests/macos_jit.c runtime/macos_jit.c -o target/check-macos-jit
target/check-macos-jit
```

The [native test](../tests/macos_jit.c) binds a callback, checks the Mach
page protections and walks back through a generated caller. The fixture
has one known import and no absolute pointers to local storage. For a
general image, link at the final address using the target's import map.

Build [macos_jit.c](../runtime/macos_jit.c) as the `armature_jit` library.
Use `host_platform()?` to distinguish `Platform::MacX86_64` and
`Platform::AppleArm64`. After parsing the corresponding target name,
use `Module::for_target(spec, true)?` for native stack walks, then
`module.plan(page_size()?)?` and `load(plan, imports, exports)?`.
Supply Apple ABI functions for imports. Use `close()?` after the last
call and stack walk. [Cleanup](#release-owners-during-native-unwinding)
works as on Linux. So does [debugging](#debug-in-lldb), in LLDB.

The [C API](../runtime/macos_jit.h) maps writable pages and later removes
write access, synchronizes the instruction cache and enables execution only
for text. No page is ever writable and executable, for any thread.
arm64e processes are unsupported.

### Sign for the hardened runtime

An application signed with the hardened runtime, as notarization demands,
needs the `com.apple.security.cs.allow-jit` entitlement. Sign the program
that hosts the loader with [this file](../runtime/macos_jit.entitlements)
or add its key to your own.

```sh
codesign --force --sign - --options runtime \
    --entitlements runtime/macos_jit.entitlements target/check-macos-jit
```

The loader maps its pages with `MAP_JIT`. Without the entitlement the
system refuses that mapping and `armature_jit_reserve` returns the error.
An ordinary mapping would succeed there, and the process would be killed
at the first call. Programs without the hardened runtime need no entitlement.

CI runs the signed program on both architectures. GitHub's Macs do not
enforce the hardened runtime, so the refusal itself is
[not tested there yet](https://github.com/ardax-corp/armature/issues/88).
Run `target/check-macos-jit unentitled` after signing without entitlements
to check it on your Mac.

For a custom loader, publish before registering frames. If
`plan.frame_offset()` is nonzero, pass `base + plan.frame_offset()` to
`armature_jit_register_frames`. From macOS 14 the loader answers the
system unwinder's own question for the tables of an address, with a Mach
header for each image. Cleanup on Apple Silicon needs that header: the
unwinder crashes when a landing pad belongs to a function from
`__register_frame`. Older systems get each function description entry that
way, which is enough for stack walks. On Apple Silicon they return
`-ENOTSUP` for an image with cleanup, so it never loads. Keep the whole mapping live through
deregistration at the same address, and release it only afterwards.

## Windows ARM64

Build [windows_jit.c](../runtime/windows_jit.c) for Windows ARM64.
`host_platform()?` returns `Platform::WindowsArm64`. Use
`Module::for_target(TargetSpec::parse("aarch64-windows")?, true)?`
with the native page size. Imported function addresses must be aligned
to four bytes. A plan that requires LSE needs a host reporting that feature.

Follow the [Windows publication and retirement steps](#windows-x64).
On ARM64 the last eight bytes of the 16-byte header are reserved.
Each subsequent runtime function entry holds two 32-bit RVAs, one for
the start of the code and one for the unwind record. All unwind records
follow the entries. Register the table before executing any code, keep
it registered while a frame can be active, then deregister it before
release. Protected calls need an import for `__C_specific_handler`.
The [native test](../tests/windows_arm64.c) exercises both static and
registered frames with `RaiseException`.

## Windows x64

Cross-compile with [the Windows example](../examples/windows_jit.coil).
Run `scripts/check-windows-jit.sh` with Coil and Python Unicorn installed.
Copy `target/windows-jit.bin` to the same path in a Windows x64 checkout.
From the repository root in a developer shell with Clang and the Windows SDK, run

```powershell
clang -O2 -funwind-tables tests/windows_jit.c runtime/windows_jit.c -ldbghelp -o target/windows-jit.exe
./target/windows-jit.exe
```

The [native test](../tests/windows_jit.c) calls the generated function,
walks back through it from a Win64 callback and checks each region's
permissions. Its seven-word header and single callback slot are specific
to this fixture. For general images, link at the actual allocation address
with the import addresses from the destination process.

For a native embedding, build [windows_jit.c](../runtime/windows_jit.c)
as the `armature_jit` library. The Coil API uses `host_platform()?` to
identify `Platform::WindowsX64`. The older `host()?` selects Linux ABIs only.
Use `Module::windows_x64()`, `module.plan(page_size()?)?`, then
`load(plan, imports, exports)?`. Use the Win64 calling convention for
both imports and entries. The loader rejects a System V image even on
the same CPU. Windows errors from the [C API](../runtime/windows_jit.h)
are negative Win32 codes.

A custom host reserves zeroed writable memory, links the image, then
calls `armature_jit_publish(base, plan.readonly, plan.writable, plan.size)`.
This flushes the instruction cache and leaves RX text, read-only constants
and writable data. When `plan.frame_offset()` is nonzero, pass
`base + plan.frame_offset()` to `armature_jit_register_frames` before
calling any entry. The header stores a 32-bit record count and header
RVA, eight bytes of shared unwind information and sorted image-relative
function records. Leaf tail jumps need no record. After the last call
and stack walk, deregister with the same header address before releasing
the mapping. Keep the mapping alive if deregistration fails.
The Coil loader manages this lifetime through `close()?`.

The shared unwind information serves ordinary functions. Functions that
[release owners](#release-owners-during-native-unwinding) have records of
their own behind the table.

### Debug generated code on Windows

Windows has no counterpart to the registration described below for Linux
and macOS. A process cannot hand symbols, lines or variables of generated
code to a debugger. Choose by what you need.

| You need | Do this |
|---|---|
| Call stacks | Nothing. The loader registers each image with `RtlAddFunctionTable`, and debuggers read the same [dynamic function tables](https://learn.microsoft.com/windows/win32/devnotes/rtlgetfunctiontablelisthead). |
| Names in your own crash reporter or profiler | Add the functions to DbgHelp in the same process, as shown below. |
| Source lines, variables and inline frames | Compile the same functions [into an object](modules.md#windows-x64-source-maps), link a DLL with a PDB and load that while you debug. |
| A source position for a sampled address | Use a [PC map](#recover-inlined-calls). It needs no debugger interface. |

DbgHelp accepts a module without a file. After the load, give it the
image's address range and one name for each function.

```c
SymLoadModuleEx(process, NULL, "generated", NULL, base, size, NULL, SLMFLAG_VIRTUAL);
SymAddSymbol(process, base, "affine", base + offset, length, 0);
```

Call `SymUnloadModule64(process, base)` before you close the image,
because a later image can reuse its addresses. From Coil, do both in the
callbacks of `Loaded::load_observed`. A DbgHelp session belongs to one
process and its functions are not thread-safe. A debugger in another
process does not see these names.
The [native test](../tests/windows_jit.c) resolves a generated caller this
way from inside its callback.

## Embed the loader

1. Compile [linux_jit.c](../runtime/linux_jit.c) and
   [linux_frames.c](../runtime/linux_frames.c) into one static library for
   the process running Coil. Build a second library for your own host calls.
   The [build script](../scripts/check-jit.sh) shows the full commands.
   Grant `--allow-memory` for in-place linking and `--allow-dload` for
   each extern library name, including `armature_jit`. Pass each archive
   with `--link-static name=path`.
2. Use `host()?` and `page_size()?` from `armature::jit` as the target for
   `Module::new` and page size for `module.plan`. The loader supports
   little-endian Linux x86-64 System V, AArch64 AAPCS64, LoongArch64 LP64D and RV64 LP64D.
   You can [build images](images.md) for another machine and load them
   in a matching process there.
3. Call `load(plan, imports, exports)?`. Supply a `HashMap<string, int>`
   of absolute host addresses and a `Vec<string>` of local function names
   to expose. The returned `Loaded` keeps only the mapping and selected
   entry offsets. You can discard the plan or reuse it for another load.
   Keep imported functions and data alive until all dependent loads close.
4. Use `code.with_entry("step", fn (int addr) => invoke_word(addr, 20))?`
   to borrow the function address for one synchronous call. Here the C
   bridge calls an `int64_t (*)(int64_t)`. Match the actual calling convention,
   arguments and result of every entry and import. Armature cannot check
   C prototypes from addresses.
5. Call `code.close()?` to release the mapping. Closing twice succeeds.
   All aliases share the same lifetime. A close inside a callback fails
   with `Busy`. Later calls after release fail with `Closed`.

Use trusted code. Keep each `Loaded` handle on
[one thread](#synchronize-entry-execution-and-close). Never retain or return
a borrowed address or a pointer into the image beyond its lifetime. Return normally from
callbacks. A native exception must be caught inside the native bridge,
before control returns to Coil. Only throw across generated functions
built with unwind support.

## Access named data

To share state with generated code, select functions and data separately
when loading the image. In [the example](../examples/jit.coil),
`load_with_data(plan, imports, ["step"], ["count", "tag"])?`
exports a callable function, an eight-byte counter and a one-byte constant.
Import `load_with_data` from `armature::jit`. The ordinary `load` function
keeps all data private to generated code.

Call `code.with_data("count", read_count)?` to borrow the counter.
The callback receives three arguments in order.

| Argument | Coil type | Meaning |
| --- | --- | --- |
| `address` | `int` | Absolute address in this mapping |
| `size` | `int` | Number of bytes in the definition, excluding padding |
| `writable` | `bool` | True for initialized mutable data and zero-filled storage |

Check the size and write permission before passing the address to native
code. The [C bridge](../examples/jit_host.c) copies a word with `memcpy`.
Only access bytes in the reported range. Return a value or a copy and
keep all addresses inside the callback. The loader cannot enforce bounds
on accesses through a raw address. A close during a borrow returns
`Busy`, including through an alias. After retirement, access returns
`Closed`. The same single-thread and normal-return rules as `with_entry`
apply. Use [debug loading](#inspect-named-data-in-gdb) to make these
objects visible by name in GDB.

Each load has independent storage. Run `scripts/check-jit.sh` to see
the host set one counter to 100. The next generated call increments it
to 101 while a second mapping still holds 1. The example also reads
`tag` through a mapping that explicitly exports it.

## Select optional scalar instructions

`host_target()?` never selects [optional CPU features](cpu-features.md).
`host_features()` lists the ones this process can execute, from CPUID
on x86-64, hardware capabilities on AArch64 Linux, `sysctl` on Apple
Silicon and `riscv_hwprobe` on RV64.
Add each one you want before you submit definitions.

```coil excerpt
let spec = host_target()?;
if host_features().has(Feature::Popcnt) {
    spec = spec.with(Feature::Popcnt);
}
let module = Module::for_target(spec, true)?;
```

`load` checks the plan again and returns `LoadError::RequiresFeatures` with
the missing set. A client that
ships its own build of the native shim must include
`armature_jit_features()`, which returns zero if it does no detection.

## Select RISC-V vectors on Linux

`host()?` always selects the baseline ABI. To use V where available,
choose the writer before submitting any definitions. In
[the linked JIT example](../examples/jit.coil), `writer()` calls
`armature::jit::has_rvv()`. When that returns true it selects
`Module::rvv()`. Otherwise it uses `Module::new(host()?)`, which also
works on x86-64 and AArch64. Run `scripts/check-jit.sh` to build the
example with the native shim and test changes in vector availability.

For stack walking use `Module::rvv_unwind()` and `Module::unwind(host()?)`.
For typed images choose `riscv64+v` or `riscv64` on RV64. The vector
profile applies to the whole plan, even if a particular entry is scalar.
Keep a separate baseline plan if you need a fallback after compilation.

Rebuild the native shim when updating the loader. Its
`armature_jit_has_rvv()` checks Linux's V hardware capability and requires
the current vector state to be on according to `PR_RISCV_V_GET_CONTROL`.
It returns zero if either check fails, including when the kernel or
emulator lacks the query. It never changes the thread's vector settings.
The loader checks before allocating and again before each `with_entry`
callback for vector plans. On RV64 a failed check returns
`LoadError::RequiresRvv` without invoking the callback. The baseline path
skips both probes. See [RISC-V requirements](riscv64.md#opting-into-the-vector-extension)
for raw code published outside the loader.

Run `scripts/check-jit-image.sh --cross` with Linux cross compilers and
QEMU to check feature reporting and execute an RVV subtraction kernel
from a newly published page with VLEN 128 and 512. The kernel test sets
V explicitly in QEMU and uses the low-level mapping API. Separate tests
simulate Linux vector-control responses and changes between calls.

## Walk the stack

Choose `Module::unwind(host()?)` in place of `Module::new(host()?)` when
native code needs a backtrace. Add functions with `function`, `graph` or
[`define_framed`](#inspect-suspended-jit-callers).
For hand-written code use
[`define_artifact_frame(name, artifact, steps)?`](modules.md#unwind-through-hand-written-code).
An empty step list explicitly selects the initial frame rules.
`define_artifact` still requires a plain module, which skips frame
collection and registration.

Each unwind plan contains a read-only, position-independent DWARF frame table.
The loader registers it with libgcc after publishing code and removes it
before unmapping, even when multiple loads share one plan. Closing one
copy leaves the frames of the others in place. The final
executable needs libgcc's frame registration functions. The usual Linux
GCC toolchain supplies them. Stop all stack walks before closing the image.
Registration enables stack walking. For releases during exception
propagation, mark protected calls as described below.

Run `scripts/check-jit-unwind.sh` to exercise a native
[backtrace](../examples/jit_unwind_host.c) through two generated functions
and their C caller. It also walks through a hand-written forwarding
stub with both forward and backward calls. The [Coil example](../examples/jit_unwind.coil)
shows how to obtain the function offsets used to verify the walk.

## Resolve a program counter

Use `armature::pc_map::PcMap` to turn sampled instruction offsets or
saved stack frames into function names and source positions. Build it
once per debug plan. The same map works for multiple loads at different
addresses and for offline reporting after the mapping closes. It keeps
the function ranges and source rows without retaining the image bytes.

```coil
use armature::builtins::Native;
use armature::dwarf::Line;
use armature::image::Module;
use armature::ir::{Function, Width};
use armature::pc_map::PcMap;
use io::sync::println;

fn main() {
    let module = Module::new(Native::SystemV64);
    let f = Function::new([Width::I64], Width::I64);
    f.output = 0;
    let id = module.function("identity", f)?;
    let plan = module.debug_plan(4096)?;
    let image_offset = plan.entry("identity")?;
    let rows: Vec<Line> = [new Line(id, 0, "sample.coil", 7, 1)];
    let map = match PcMap::build(plan, rows) {
        Ok(value) => value,
        Err(message) => { panic message; },
    };
    if let Some(location) = map.lookup(image_offset) {
        let (name, _, source) = location;
        if let Some(row) = source {
            let _ = println(name + " at " + row.path + ":" + row.line.show());
        }
    }
    return Ok(());
}
```

For a module, pass `module.debug_plan(page)?` and a `Vec<Line>` in
function and offset order. Use `Vec::new()` for names alone. Rows use
function-relative instruction offsets. Lookup takes a byte offset
relative to the **image**. Subtract the mapping base from a sampled PC.
If you have a callable entry address instead, subtract it and add
`plan.entry(name)?`. Save the offset and the corresponding map before
closing the mapping. An address can be reused by a later load.

For a saved return address pointing just past a call, subtract one more
byte to select the call's last byte. Leave instruction PCs unchanged.
The [typed JIT example](../testing/typed_jit.coil) checks this with
[real return addresses](../tests/typed_jit_host.cpp) for both direct
and indirect calls.

Lookup uses two binary searches. It returns the definition name, byte
offset within that function, and the last source row at or before that
offset in the same function. The row is optional even when the function
is known. Alignment gaps, import stubs and data return `None`.

### Recover inlined calls

When a stack walk skips helpers that were inlined, build the map with
the same [inline sites](modules.md#inspect-inline-calls) and rows used
for debug registration. Do this before closing the image. Save each
frame's image-relative call offset while walking the stack.

```coil excerpt
let map = PcMap::with_sites(plan, info.rows, info.sites)?;
let chain = map.inline_chain(image_offset);
```

`inline_chain` returns a `Vec<InlineSite>` in backtrace order, innermost
first. Use `lookup` for the physical symbol and executing source row.
For each site, display its callee name at the current source position,
then switch to the site's file, line and column for the next caller.
Finish with the physical symbol. An empty chain means there are no
inlined frames at that byte. Check `lookup` to distinguish an ordinary
function from a gap outside the generated code.

For example, the [stack walk](../examples/jit_inspect.coil) captures
two generated return addresses. After unloading the image, the first
resolves to `forward_probe` inside `inspect_inner`. The second resolves
to `inspect_outer`. Run `scripts/check-jit-inspect.sh` on Linux to
compare the frames and source locations with GDB.

Sites use half-open byte ranges. List enclosing calls before nested
calls that begin at the same byte, including calls with identical
bounds. Each physical function with sites needs a source row. The map
stores one parent link per site and indexes changes to the active
chain. Lookup takes a binary search followed by one step per reported
call. Maps without sites skip this index.

## Release owners during native unwinding

On Linux and macOS, start with
`armature::image::Module::for_target(host_target()?, true)`. The
[example graph](../examples/cleanup_image.coil) protects two nested
calls and a second call in the outer function. The
[Coil host](../examples/jit_cleanup.coil) loads two copies with different
imports. The [C++ bridge](../examples/jit_cleanup_host.cpp) catches the
original exception and checks the owner values and release order.

On Windows, start with `Module::windows_x64()` and follow the same steps.
Bind `__C_specific_handler` from the C runtime of the process in place of
the two symbols in step 2. See [the differences](modules.md#release-owners-on-windows)
and the [C++ host](../tests/windows_jit_cleanup.cpp), which also passes one
exception through the frames of two images.

1. Build the final graph before recording block and value IDs. Follow the
   [graph cleanup rules](modules.md#protect-a-direct-graph-call), importing
   `Module`, `OnUnwind`, `ReleaseArg` and `ReleaseValue` from
   `armature::image`. Use `graph_cleanup` for the first argument,
   `graph_cleanup_args` for selected arguments or `graph_cleanup_values`
   for earlier I64 values in the same block. Only listed calls run
   cleanup actions. On success the caller still owns each resource.
   For [packed SIMD calls](modules.md#protect-a-packed-simd-call), use
   `graph_cleanup_values` and keep the owner in a separate I64 local.
2. Use `plan.imports()` to enumerate addresses to supply. In addition to
   the application functions, bind `__gcc_personality_v0` and
   `_Unwind_Resume` from the same native unwinder that registers the
   frames. The linker shares one read-only pointer to the personality
   routine across the image. It stores the call-site tables immediately
   after the frame terminator.
3. Run the entry through a native bridge that catches exceptions.
   Release callbacks must follow the C signature `void release(int64_t)`
   and must never throw. Each landing pad calls its releases in order,
   then resumes the original exception. Keep the image live throughout.
   Keep catch clauses and panic recovery in the host.

Run `scripts/check-jit-cleanup.sh` on Linux or macOS with a C++17 compiler.
On an x86-64 Linux host add `--cross` to run the same graph under QEMU
for AArch64 and RV64 using their Linux cross compilers.
`scripts/check-owner-paths.sh --cross` fails
[every host call in turn](modules.md#check-every-exit-of-an-owner) in two
copies of an image.

## Show function names in GDB

Run `scripts/check-jit-debug.sh` on a Linux host where GDB can trace its
own child. Set `GDB` to select a debugger binary. The
[example](../examples/jit_debug.coil) loads one plan twice and looks up
both the public entry and its internal callee at each load address.

1. Include [linux_debug.c](../runtime/linux_debug.c) in the
   `armature_jit` archive. Link with pthread support. Preserve the
   `__jit_debug_descriptor` and `__jit_debug_register_code` symbols so
   GDB can locate the registry. Use a single registry in the process.
2. Call `module.debug_plan(page_size()?)` instead of `module.plan`. This
   works with both `Module::new` and `Module::unwind`. The plan retains
   names, offsets and byte lengths for local functions. It emits the
   same machine code and data as a regular plan.
3. Call `armature::jit_debug::load_debug(plan, imports, exports)?`.
   A regular plan without function ranges produces a link error.
   GDB sees all local function names. Only names in `exports` are
   callable through `with_entry`. Use `info symbol ADDRESS` at a stop
   or `set breakpoint pending on` followed by `break FUNCTION` before
   the image loads.
4. Close each load as usual. The loader removes that image's symbols
   before retiring its frames and releasing memory. Other loads keep
   their own symbols, even when the names match.

The debugger reads a compact in-memory ELF file per load. Its text
section references the live mapping without copying the machine code.
For an unwind plan the debugger also receives a copy of the bound
`.eh_frame` records at their mapped address. The relative instruction
addresses remain valid across independent loads. This copy excludes
exception tables and user data.
Use ordinary `plan` and `load` to skip debugger metadata and omit the
debug runtime entirely.

### Debug in LLDB

LLDB reads the same registry on Linux and macOS. On macOS turn its reader
on first, in the session or in `~/.lldbinit`.

```text
settings set plugin.jit-loader.gdb.enable on
```

Build [macos_debug.c](../runtime/macos_debug.c) instead of `linux_debug.c`
into the `armature_jit` archive. Everything else in this section and the
next ones applies. `breakpoint set --name FUNCTION` waits for images that
load later, `image lookup --address ADDRESS` finds a function and its source
line, and `frame variable` reads locals and named parameters.

- `scripts/check-jit-lldb.sh` checks symbols, lines, scoped locals, caller
  frames and removal for two loads of one plan.
- `scripts/check-value-trace-lldb.sh` [follows one value](modules.md#follow-one-value-to-every-instruction)
  through every instruction of an object and two images.

### Inspect named data in GDB

Use `armature::jit_debug::load_debug_with_data(plan, imports, exports, data, None)?`
with a debug plan. List the names of local constants, initialized data or
zero-filled buffers in `data`. Each name must occur once. The selection
also controls which objects the host can borrow through
[`with_data`](#access-named-data). The debugger receives all local
function symbols as usual. Pass an empty data list to keep data private.

For source-level debugging, replace `None` with
`Some((rows, scopes, sites))`. Use empty lists for any absent local
scopes or inline sites. Give an empty list a concrete type before
wrapping it in `Some`, for example `let sites: Vec<InlineSite> = Vec::new();`.
The [example](../examples/jit_debug.coil) loads
two copies of the same plan. Both publish `armature_test_one`, a read-only
word, and `armature_test_last`, which stores the most recent argument.
Only the first copy has source rows and local variables.

At a stop, use `info address armature_test_last` and
`x/gd &armature_test_last` to examine the eight-byte value. For multiple
loads with the same names, use the address for the specific mapping
with `info symbol ADDRESS` and `x/gd ADDRESS`. The ELF object symbol
records an address and byte size. Choose the display format to match
the application's type. GDB reads live memory, including changes made
by generated code. Registration never copies the data into the symbol
file. Closing one mapping removes just its symbols.

Run `scripts/check-jit-debug.sh` on a Linux host where GDB can trace
a child process to check values and symbol lifetimes across both loads.

### Identify a JIT compilation unit

Use `armature::jit_debug::load_debug_unit` when the first row belongs
to a library or an inlined helper. Specify the main source path without
changing the order or file names of the executable rows.

Import `armature::dwarf::CompilationUnit` and construct the descriptor
with `new CompilationUnit("src/main.c", "/project", "Example JIT", 12)`.
Here `12` is `DW_LANG_C99` for a generator targeting C99 expression
semantics. Pass it as the fourth argument to
`load_debug_unit(plan, imports, exports, metadata, rows, scopes, sites)?`.

The three strings must be nonempty and contain no NUL bytes. Use a
nonzero 16-bit DWARF language code. Supply the directory where the
sources were built so GDB can resolve relative paths. Provide `[]`
for omitted scopes or inline sites. A rejected source map returns
`LoadError::SourceMap` and the loader retires the failed mapping.
Each load binds its own addresses and metadata, even for a shared plan.
At a generated frame, run `info source` in GDB to check the producer
and language. Close the image after use as for `load_debug_lines`.

### Inspect formal parameters in a JIT frame

Use `armature::jit_debug::load_debug_parameters(plan, imports, exports, metadata, rows, parameters, scopes, sites)?`
to expose arguments in GDB's `info args`. Supply one
`armature::dwarf::Parameters` per physical function with arguments, in
increasing function ID order. Construct each with the function ID and
a vector of `Variable` records in declaration order. Keep lexical
variables in `scopes` so they appear in `info locals`.

For a parameter that moves, supply a [location list](modules.md#track-a-moving-value)
with physical function offsets. The loader binds each image independently.
The [JIT inspection example](../examples/jit_inspect.coil) specializes
the private `inspect_inner` function to one input, so it can describe
`factor` as `Location::Constant(42)` even across a native call.

### Describe source names and visibility

To combine named data and source metadata, call
`armature::jit_debug::load_debug_info(plan, imports, exports, data, info)?`.
Construct `info` with `armature::dwarf::DebugInfo::new(rows)`. Set
`info.metadata = Some(unit)` for an explicit compilation unit and fill
`info.parameters`, `info.scopes` and `info.sites` as needed.
For [inline arguments](modules.md#show-arguments-in-inline-frames),
set `info.inline_parameters` using indices into `info.sites`. The
indices stay fixed when the loader binds the code to a new address.
Use `info.types` for [pointers and records](modules.md#inspect-pointers-and-records),
[fixed arrays](modules.md#inspect-fixed-arrays), [untagged unions](modules.md#inspect-untagged-unions)
and [tagged variants](modules.md#inspect-tagged-variants). Type indices
are local to this descriptor and stay the same when the image moves.

For each physical function with a separate source name or private
visibility, append a `Subprogram` from `armature::dwarf` to
`info.subprograms` in increasing function ID order. The
[JIT example](../examples/jit_inspect.coil) uses
`new Subprogram(second, "apply_factor", false)` for a private function
whose linker symbol is `inspect_inner`. GDB can prefer the linker
symbol in C backtraces even when DWARF carries both names. Use the
linker symbol in generated calls and in `plan.entry`. Source visibility affects
the DWARF description only. The `exports` and `data` lists still
control which entries and objects the host can borrow.

### Map instructions to source lines

Use `armature::jit_debug::load_debug_lines(plan, imports, exports, rows)?`
to add DWARF 4 line information. The [example](../examples/jit_debug.coil)
registers lines and variables for one load and symbols for both.
GDB's `info line *ADDRESS` looks up a loaded instruction. Keep source files
available to GDB at the recorded paths or configure `set substitute-path`.

Build each row as `new Line(id, offset, path, line, column)` using
`armature::dwarf::Line`. Use the ID returned by `module.function` or
`module.graph`. The byte offset is relative to the start of that function,
so the same rows work at different load addresses. Offset zero maps the
entry. Use `module.call_sites(id)?` to find named calls in the final code
or `module.symbol_sites(id)?` to include address references. Both return
pairs of instruction offsets and symbol names.

Supply at least one row, ordered by ID and strictly increasing offset
within each function. Rows must start on instructions inside the body.
Armature checks fixed-width alignment. On x86-64 the frontend must supply
instruction boundaries. Paths must be nonempty and free of NUL bytes.
Use one-based lines and columns, or zero for an unknown column. Both
numbers must fit in 32 unsigned bits. Invalid rows return
`LoadError::SourceMap` and the loader releases the mapping.

Each row covers the remaining instructions up to the next row or the
function end. Omitted functions still have names.

### Inspect JIT locals

Call `armature::jit_debug::load_debug_locals(plan, imports, exports, rows, scopes)?`
with the same [local scopes](modules.md#inspect-local-variables) used for
objects. The loader rebases the ranges separately for each mapping.
For [inspection points](modules.md#inspect-allocated-values), add
`inspected.artifact` with `define_artifact` on an unframed image module.
Pass `inspected.rows(id)` and `inspected.scopes(id)` using the ID it returns.
A [statement spanning a call](modules.md#step-over-a-call) can produce
several scopes for one source row. Preserve both lists independently.
Close the handle to unregister the debug image. Invalid scopes return
`LoadError::SourceMap` before publication.

In the [example](../examples/jit_debug.coil), a breakpoint at the first
instruction of the local function shows the incoming argument, a constant
and the saved return address. The second argument points to the live
`armature_test_last` word. The example uses `load_debug_info` to show
that memory as a union named `Last` with two fields at offset zero.
In GDB use `ptype recent` to inspect its layout and `p recent.value`
or `p recent.words` to see the same bytes as a signed 64-bit integer
or two unsigned 32-bit words.

The third argument holds the address of `armature_test_entry` in the
current mapping. The example adds
`Type::FunctionPointer([Scalar::I64], Some(Scalar::I64), false)` to
`info.types` and assigns its index to the register variable `callback`.
Use `ptype callback` to see `i64 (*)(i64)` and `p/x callback` to read
the address without invoking the function.

The scope ends after the first instruction because the allocator may
then reuse the argument registers. Use
`info locals` in GDB and `stepi` to check the change. Run
`scripts/check-jit-debug.sh` to exercise both mappings and their lifetimes.

### Inspect suspended JIT callers

The [nested JIT example](../examples/jit_inspect.coil) calls a native
probe through two generated functions. To reproduce it on Linux x86-64,
run `scripts/check-jit-inspect.sh` with GDB and `llvm-dwarfdump` installed.
The script inspects the registered ELF image for both names and checks
the value of the read-only byte `inspect_factor` in GDB.

1. Select `armature::jit::host()?` and create an
   `armature::image::Module::unwind(cpu)`.
2. Compile the outer graph with [`inspect::compile_unwind`](modules.md#inspect-a-suspended-caller).
   For the inner graph, use [`inline_debug::call_statements`](blocks.md#unwind-an-expanded-graph)
   to watch the argument during the call to `probe`. Expand `forward_probe`
   into `inspect_inner` and call `inline_debug::compile_unwind(cpu, expanded)?`.
   For each result, call `m.define_framed(name, result.body)?`. Append
   rows and scopes using the returned ID. Obtain the inline site list
   from the inner result's `sites(id)` method.

   To show the outer function's stored local, keep the ID from
   `let saved = block.push(Node::AlignedSlot(16, 16))`. Look up
   `a.slot(0, saved)` on the compiled outer graph. Here `0` is the
   block index. When the slot exists, create the debugger variable with
   `slot.variable("snapshot", Scalar::I64, 0)?`. The final argument is
   the byte offset within the slot. Store the integer in the first
   eight bytes and the seed in the next eight bytes before the call.
   To inspect both together, set `info.types` to
   `[Type::Array(Scalar::I64, 2)]` and add
   `slot.typed_variable("samples", Scalar::Type(0), 0, info.types)?`
   to the same scope. This view uses the existing slot without copying it.
   The frame pointer stays fixed even as
   the outgoing stack area changes, so one scope can cover the whole
   call. List it before the nested save and restore scopes.
3. Create a `debug_plan` with the host page size. Build
   [debug information](#describe-source-names-and-visibility) with the
   [compilation unit](#identify-a-jit-compilation-unit), rows,
   [parameters](#inspect-formal-parameters-in-a-jit-frame), subprograms,
   scopes and [inline sites](modules.md#inspect-inline-calls). Pass it to
   `load_debug_info` with the plan, imports, exports and named data.
   Use function-relative offsets even when loading several copies of a plan.
   Link the Linux JIT,
   frame registration and debugger runtimes as shown in the script.
4. Break inside the probe. Use `bt`, then `frame 1` and `info locals` to
   inspect `input_value` in the inlined `forward_probe`. Run `info args`
   to see `forwarded_factor = 42` in that frame. Its location list comes
   from the watch ranges for the probe statement. Move up through
   `inspect_inner`, where `info args` shows `factor = 42`, to
   `inspect_outer`. Run `info locals` there to see `snapshot = 1042`
   alongside the live integer and floating-point values. Check
   `p samples[0]` for the snapshot and `p samples[1]` for the original
   seed of 42. The `seed_byte` watch takes the low byte of the live
   argument. The `low_byte` local reads the first byte of the saved
   snapshot, which is 18 on little-endian targets. Use `p (int)minimum`
   to check the signed 16-bit constant -32768. Only physical
   frames participate in system unwinding. Finish the stack walk before
   closing the loaded image.

### Integrate another observer

`Loaded::load_observed(plan, imports, exports, install, remove)` lets an
embedder register a profiler or another debugger. Use
`Loaded::observe_with_data(plan, imports, exports, data, install, remove)`
to expose named objects through `with_data` on the same mapping. An ELF
observer can call `armature::jit_symbols::build_plan(plan, base, data, None)`
on a debug plan to obtain the symbol bytes. The loader calls
`install(base)` after publishing code and registering frames. Return a
`Result<int, LoadError>` containing an opaque token on success. On failure,
undo any partial registration before returning the error. The loader
closes the image without calling `remove` in that case.

On close, `remove(token)` must return zero after releasing the registration
or a negative errno if removal can be retried. A failed removal leaves
the mapping intact and disables both entry calls and data borrows.
Retry `close` to finish. Inside `remove` the handle is already retired.
Calling `close` on it returns `Busy`, while an entry call or a data borrow
returns `Closed`.

## Synchronize entry, execution and close

The loader takes no locks around generated code. Each step has one owner.

| Step | Who synchronizes |
| --- | --- |
| Load | The loading thread. No other thread has the address yet. |
| Publish the entry to other threads | The host, with a release store and an acquire load, a mutex or thread creation. |
| Enter and execute | Nobody. Any number of threads may run, throw through and walk the same image. |
| Access image data | The generated code and the host. The loader adds no ordering. Use [atomic helpers](memory.md#atomic-word-operations) for shared words. |
| Close | The host. Stop new entries, then wait for every call, stack walk and borrowed address to finish. |

A `Loaded` handle counts its borrows without atomic operations. Keep the
handle, its aliases and its final drop on one thread. `Busy` protects
against a close inside that thread's own `with_entry`, `with_data` or
observer callback. It cannot see another thread that holds the raw address.
The same applies to a thread suspended inside the image, including one
that waits in an imported function.

To run an image on several threads, call a native bridge from `with_entry`.
Let the bridge start the workers and join them before it returns. The
borrow then covers every execution. A host that owns the mapping directly
can use the C functions in [linux_jit.h](../runtime/linux_jit.h) and
[linux_frames.h](../runtime/linux_frames.h) with a reference count or an
epoch. Retire in this order on one thread.

1. Remove the entry from every place where a thread could find it.
2. Wait until no thread executes, unwinds or walks through the image.
3. Remove the debugger or profiler registration.
4. Deregister the frames.
5. Release the mapping.

Separate images are independent. One thread can load and close an image
while others execute, throw and walk through different images. Libgcc
and the [GDB registry](../runtime/linux_debug.c) lock their own tables.

Each mapping holds its own data. A [PC map](#recover-inlined-calls) holds
only offsets, so it stays valid after the image closes. Subtract the load
address when you save a sample, because a later image can reuse the
same address range.

- `scripts/check-owner-paths.sh --cross` runs four threads through one
  image while another thread loads and unloads other copies. It then unloads
  one of two copies and looks up the frames of the other.
- `scripts/check-jit-lifetimes.sh` injects a failure into every step of
  loading and closing. It also checks imports, machine and page
  mismatches, repeated load and close and a PC map saved before unload.
- `scripts/export-windows-lifetimes.sh` compiles the same program for
  Windows, with the compiler and the loader inside. Link it with
  [jit_faults.c](../tests/jit_faults.c) and MinGW. `scripts/check-wine.sh`
  shows the command.

## Permissions and errors

The loader reserves anonymous writable pages and binds the image directly
into them. It removes write access from code and constants, synchronizes
instruction caches and enables execution only on code pages. Data remains
writable. A Linux personality that implicitly makes readable pages
executable prevents loading.

`LoadError::WrongMachine` and `WrongPage` carry the requested and host values
in that order. Machines use ELF numbers. `UnsupportedHost` indicates an
unsupported platform or page size. `Link` wraps the backend error, including
missing imports. `UnknownEntry` names a missing, non-function or unexported
entry. `UnknownData` names a missing, non-data or unexported data symbol.
`Reserve`, `Publish`, `Register`, `Deregister`, `Observe`,
`Unobserve` and `Release` carry positive
errno values. The registration wrappers check addresses. Libgcc itself
does not report registration failure.

A failed load undoes the steps that already ran and returns the original
error, even when the undo fails too. The loader tries the undo twice. If both
attempts fail, the mapping leaks and stays mapped. If `close` itself fails,
the handle stays retired and you can call `close` again. It resumes at the
step that failed. Dropping the last handle makes one more attempt.

For native memory checks and execution of cross-compiled fixtures on an
x86-64 Linux host, run `scripts/check-jit-image.sh --cross` with AArch64 and
RV64 Linux GCC cross compilers and QEMU user emulators. The C fixture
uses 4 KiB pages. The Coil loader queries the system page size.
