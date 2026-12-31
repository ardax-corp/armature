# Run generated functions on Linux

Start with [the Coil example](../examples/jit.coil) and its
[typed C bridge](../examples/jit_host.c). From the repository root run
`scripts/check-jit.sh` with Coil, a C compiler and `ar` on PATH.
Set `COIL_STDLIB` if your standard library lives outside
`../coil-stdlib/src`. The example compiles one function, binds two different
implementations of `scale` and checks that each mapping has its own counter.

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
   little-endian Linux x86-64 System V, AArch64 AAPCS64 and RV64 LP64D.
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

Use trusted code on one thread. Never retain or return a borrowed address
or a pointer into the image beyond its lifetime. Return normally from
callbacks. Do not throw exceptions through generated frames.

## Walk the stack

Choose `Module::unwind(host()?)` in place of `Module::new(host()?)` when
native code needs a backtrace. Add functions with `function` or `graph`.
Raw artifacts lack frame rules and are rejected in this mode. The plain
constructor skips frame collection and registration.

Each unwind plan contains a read-only, position-independent DWARF frame table.
The loader registers it with libgcc after publishing code and removes it
before unmapping, even when multiple loads share one plan. The final
executable needs libgcc's frame registration functions. The usual Linux
GCC toolchain supplies them. Stop all stack walks before closing the image.
Registration enables stack walking. Exception handlers and cleanup
actions are still unavailable for these images.

Run `scripts/check-jit-unwind.sh` to exercise a native
[backtrace](../examples/jit_unwind_host.c) through two generated functions
and their C caller. The [Coil example](../examples/jit_unwind.coil)
shows how to obtain the function offsets used to verify the walk.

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
Use ordinary `plan` and `load` to skip debugger metadata and omit the
debug runtime entirely.

### Map instructions to source lines

Use `armature::jit_debug::load_debug_lines(plan, imports, exports, rows)?`
to add DWARF 4 line information. The [example](../examples/jit_debug.coil)
registers source lines for one load and just function names for the other.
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
function end. Omitted functions still have names. Local variables and
type information are unavailable.

### Integrate another observer

`Loaded::load_observed(plan, imports, exports, install, remove)` lets an
embedder register a profiler or another debugger. The loader calls
`install(base)` after publishing code and registering frames. Return a
`Result<int, LoadError>` containing an opaque token on success. On failure,
undo any partial registration before returning the error. The loader
closes the image without calling `remove` in that case.

On close, `remove(token)` must return zero after releasing the registration
or a negative errno if removal can be retried. A failed removal leaves
the mapping intact and disables new entry calls. Retry `close` to finish.
Avoid capturing the loaded handle in the removal callback.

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
entry. `Reserve`, `Publish`, `Register`, `Deregister`, `Observe`,
`Unobserve` and `Release` carry positive
errno values. The registration wrappers check addresses. Libgcc itself
does not report registration failure.
If release fails, a live handle can retry `close`.

For native memory checks and execution of cross-compiled fixtures on an
x86-64 Linux host, run `scripts/check-jit-image.sh --cross` with AArch64 and
RV64 Linux GCC cross compilers and QEMU user emulators. The C fixture
uses 4 KiB pages. The Coil loader queries the system page size.
