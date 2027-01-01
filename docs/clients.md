# Use Armature from another project

There are two ways to embed Armature. Both are checked in CI from a directory
that holds only the files listed here.

| Client | Needs | Input | Output |
| --- | --- | --- | --- |
| [C host](../examples/client/host.c), or any language with a C FFI | `libarmature.so`, `armature.h`, [`typed.h`](../interface/typed.h) | [Typed words](handoff.md) | Objects, closed code, stack bounds |
| [Coil program](../examples/client/native.coil) | `src/` on the module path and the Coil standard library | [Functions](typed.md) and [graphs](blocks.md) | [Objects](modules.md), [images](images.md), [loaded code](jit.md) |

To load code in a Linux process, add `runtime/linux_jit.c`. A Coil program
also links `runtime/linux_frames.c`.

## Try the examples

Follow the [toolkit setup](../README.md#run-locally), then run

```sh
scripts/build-library.sh
scripts/check-client.sh
```

Each client writes the same three objects: one function, one graph with a
loop, and one object with several functions and an import.
[The C program](../examples/client/program.c) links and calls them. Each
client then compiles the code for its own process and runs it. Add `--cross`
to run the AArch64 and RV64 objects under QEMU. This needs Clang and LLD.

## What to rely on

**Ownership.** Armature reads the input only during the call. A C host
releases every handle once, including failed ones. See
[handles and errors](handoff.md#handles-and-errors). Loaded code stays mapped
until its owner closes it, and entry addresses are valid only inside
`with_entry`.

**Errors.** Malformed or unsupported input gives a diagnostic and no partial
object. The process and the library stay usable. Diagnostics are for people,
so do not parse them.

**Targets.** Both clients can write objects for every target named in
[typed images](handoff.md#compile-a-typed-image) from any host. Handle cleanup
on exceptions is limited to Linux ELF. Loading code requires a matching process.

**Versions.** The [typed input](handoff.md) carries a version. A library reads
every 1.x minor version up to its own. It also reads a newer minor version
that requires no feature it lacks, and rejects unknown features and other
major versions. The Coil API, the [cache format](cache.md) and the layout of
debug tables have no compatibility promise, so build a program against one
revision. A cache written by another revision is safe to keep. Its entries miss.

**Experimental.** All interfaces are experimental before a 1.0 release. The
typed C input is the one with compatibility tests.
