# Run generated functions on Linux

Start with [the Coil example](../examples/jit.coil) and its
[typed C bridge](../examples/jit_host.c). From the repository root run
`scripts/check-jit.sh` with Coil, a C compiler and `ar` on PATH.
Set `COIL_STDLIB` if your standard library lives outside
`../coil-stdlib/src`. The example compiles one function, binds two different
implementations of `scale` and checks that each mapping has its own counter.

## Embed the loader

1. Compile [linux_jit.c](../runtime/linux_jit.c) into a static library for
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
callbacks. The loader does not register debugger symbols or unwind tables.
Do not unwind through generated frames.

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
entry. `Reserve`, `Publish` and `Release` carry positive Linux errno values.
If release fails, a live handle can retry `close`.

For native memory checks and execution of cross-compiled fixtures on an
x86-64 Linux host, run `scripts/check-jit-image.sh --cross` with AArch64 and
RV64 Linux GCC cross compilers and QEMU user emulators. The C fixture
uses 4 KiB pages. The Coil loader queries the system page size.
