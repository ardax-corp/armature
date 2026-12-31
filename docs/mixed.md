# Compile selected functions inside a Coil package

This experiment builds a separate Linux compiler. It exercises Armature
inside Coil's native package build, including calls from ordinary Coil
code. The installed compiler and the source checkout stay unchanged.
Set `COIL_ARMATURE_LEAVES` to a comma-separated list of exact MIR names
to try specific functions, or to `*` to try every eligible package body.
Leaving it unset keeps Coil's usual compiler. The JIT is unchanged.

## Run the example

Use a Linux x86-64 host with a Coil toolkit, the matching Coil and
standard library sources, Cargo and a C toolchain. The integration
patch targets Coil commit `bffb8ce98d235a91210067cbe02b9cdc3b42670c`.
The script reads `COIL_LANG_REF` (default `HEAD`) from the local Git
repository at `COIL_LANG`. The revision must exist locally. Changes
in the compiler's internal APIs may require rebasing the patch.

```sh
export COIL_LANG=../coil-lang COIL_STDLIB=../coil-stdlib/src
export COIL_LANG_REF=bffb8ce98d235a91210067cbe02b9cdc3b42670c
scripts/build-library.sh
scripts/build-mixed.sh
scripts/check-mixed.sh
```

The check packages [the fixture](../adapters/fixtures/mixed.coil) three times
using automatic selection, named selection and the default compiler. It checks that the compiler
installed six integer, floating-point and boolean functions, declined
two checked arithmetic functions and produced identical output. To try a package manually:

```sh
LD_LIBRARY_PATH="$PWD/target" COIL_ARMATURE_LEAVES='*' \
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
Automatic mode reports a selection count for the package and leaves
ineligible functions on Coil's usual path. To see why a function was
declined, retry with its exact name, for example
`COIL_ARMATURE_LEAVES=leaf_bits,needs_check`. Named mode reports
missing names separately from known functions that require fallback.

The [Mixed Coil packages workflow](../.github/workflows/mixed.yml)
runs these checks for changes to the integration and can be started
manually for backend changes.

## Cross-compile the example

With an AArch64 Linux GNU toolchain and QEMU user mode on `PATH`, run
both packages under emulation. Set the loader prefix to the directory
containing the target's `lib/ld-linux-aarch64.so.1`. A statically linked
executable does not need the loader prefix.

```sh
CC=aarch64-linux-gnu-gcc QEMU_LD_PREFIX=/usr/aarch64-linux-gnu \
  scripts/check-mixed.sh --aarch64
```

Both builds should print the following values, one per line.

```text
251
4.5
true
false
107
251
245
255
-256
```

The fixture tests an unordered comparison with NaN, signed zero, boolean
results passed into other calls and a ninth integer-class argument passed
on the stack. With the tested revision the integer and
floating-point bodies occupied 14 and 26 bytes on x86-64, and 16 and
20 on AArch64. These sizes exclude the Coil wrappers.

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
and a second stack frame. The scalar path skips the usual block and
loop analyses and reserves no array-view scratch space. On x86-64 this
removed a 160-byte stack adjustment and reduced the wrappers for
`leaf_bits` and `leaf_blend` from 79 and 80 bytes to 58 and 59 bytes.
The experiment falls back above 1,024 MIR
values to limit spill space until the adapter reports frame sizes.

The producer verifies MIR and accepts only nontrapping scalar leaves with
forward control flow, I64, F64 or Bool parameters and one result of any
of these types. The external Coil signature stays unchanged. The wrapper
converts a word-sized Boolean argument to I32 zero or one by testing the
whole word for nonzero. For a Boolean result it takes bit zero of the I32
and zero-extends that bit to I64. The same rules apply to stack arguments
and register arguments.

The ELF reader rejects text relocations.
It relies on the trusted producer for instruction semantics. These raw
bodies carry no external data, source records or unwind tables.
