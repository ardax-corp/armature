# Compile selected functions inside a Coil package

This experiment builds a separate Linux compiler. It exercises Armature
inside Coil's native package build, including calls from ordinary Coil
code. The installed compiler and the source checkout stay unchanged.
The trial uses an opt-in list of exact MIR names. It does not change
the defaults for Coil packages or the JIT.

## Run the example

Use a Linux x86-64 host with a Coil toolkit, the matching Coil and
standard library sources, Cargo and a C toolchain. The integration
patch targets Coil commit `bffb8ce98d235a91210067cbe02b9cdc3b42670c`.
The script reads committed sources from `COIL_LANG` using Git. Changes
in the compiler's internal APIs may require rebasing the patch.

```sh
export COIL_LANG=../coil-lang COIL_STDLIB=../coil-stdlib/src
scripts/build-library.sh
scripts/build-mixed.sh
scripts/check-mixed.sh
```

The check packages [the fixture](../adapters/fixtures/mixed.coil) twice,
with and without an explicit request. It checks that the compiler
installed both the integer and floating-point functions, declined a
checked addition and produced identical output. To try a package manually:

```sh
LD_LIBRARY_PATH="$PWD/target" COIL_ARMATURE_LEAVES=leaf_bits,leaf_blend,needs_check \
  target/mixed-build/debug/coil package --no-build-cache --strip-debug \
    --fold-calls off --auto-par off --root "$COIL_STDLIB" \
    adapters/fixtures/mixed.coil -o target/mixed-demo
target/mixed-demo
```

The shared library is a dependency of this experimental compiler. The
generated executable contains the machine code directly. The patch
bypasses the package cache for nonempty requests because the externally
built shared library can change independently of the compiler. The check
also uses `--no-build-cache` for the baseline.
Use `#[inline(never)]` on functions you want to observe. Inlined,
eliminated or unmatched functions have no implementation to replace.
Look for `armature: defined` on standard error to confirm dispatch.

## Embed the producer in a Rust host

Build the [archive adapter](../adapters/archive) with default features
disabled and `leaves` enabled. Use the same path to Coil's `common` and
`compiler` crates as your host. The [build script](../scripts/build-mixed.sh)
shows the directory layout and library search path. The library feature
does not require `coil-cli`.

`armature_select::compile_leaves(bodies, indices, arch, optimize)`
takes a slice of trusted native MIR bodies, the indices to try, a Linux
ELF target (`"x86_64"` or `"aarch64"`) and an optimization flag.
Results follow index order, including repeated requests. Each successful
`Leaf` owns its code bytes and required byte alignment. An inner error
declines one body. An outer error rejects the request as a whole. Install
code only after validating the results and preserve the host implementation
for every refusal. The adapter uses a scoped worker to avoid replacing the
calling thread's runtime and limits temporary object batches to 128 bodies.

The host owns ABI selection, entry wrappers, instrumentation, runtime
state and linking. The [example integration](../adapters/mixed/leaves.rs)
excludes generators, cleanup, runtime dependencies,
debug tables and instrumentation. A normal
Coil wrapper performs the entry stack check, cancellation check and any
required GC safepoint before calling the private Armature body. Both
driver entries and direct callers use this wrapper. This adds a call
and a second stack frame. The experiment falls back above 1,024 MIR
values to limit spill space until the adapter reports frame sizes.

The producer verifies MIR and accepts
only nontrapping scalar leaves with forward control flow, I64 or F64
parameters and one I64 or F64 result. A boolean can be internal to a
function. Coil's native boolean ABI widens it at the boundary, so such
signatures stay with Coil. The ELF reader rejects text relocations.
It relies on the trusted producer for instruction semantics. These raw
bodies carry no external data, source records or unwind tables.
