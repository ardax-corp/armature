# Raw memory through the typed Coil host

> **Support is suspended.** The code described here stays in the repository
> but is not built, tested or extended. See the [adapter status](../adapters/README.md).

After [building the Rust host](coil.md#build-and-try-the-rust-host), use
`--typed --allow-memory` to compile trusted Coil functions that call
`mem::raw::load8`, `load16`, `load32`, `load64`, the matching stores or
`mem::raw::copy`.
The following example compiles [raw.coil](../adapters/fixtures/raw.coil)
directly from source, links the generated object with a C test and runs
it on x86-64 Linux.

```sh
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/raw.coil
roots=exchange8,exchange16,exchange32,exchange64,read_after_write,move_range,move_twice
"$host" --source --root ../coil-stdlib/src "$src" "$roots" x86_64 \
    --typed --allow-memory --optimize --debug-lines --unwind-tables >target/direct-memory.o
cc -std=c11 -O2 tests/typed_direct_memory.c target/direct-memory.o -o target/test-memory
target/test-memory
```

With `--source`, the flag grants memory access to **all source modules**
during frontend compilation and authorizes raw accesses in the selected
MIR bodies. The same flag also enables raw pointer imports and stack
storage for array construction. Only use it with trusted code.

When loading an archive, the host requires a separate grant even if the
frontend received permission when creating the archive.

```sh
coil compile --allow-memory --root ../coil-stdlib/src --auto-par off --fold-calls off \
    "$src" -o target/direct-memory.ccoil
"$host" target/direct-memory.ccoil "$roots" riscv64 --typed --allow-memory \
    --optimize >target/direct-memory-rv64.o
```

## Access contract

The caller supplies 64-bit addresses of live, accessible, ordinary memory.
There are no null, bounds, lifetime or synchronization checks. All accesses
are little-endian and may be unaligned. Narrow loads zero-extend. Stores
write the low bits and produce Coil's zero unit word. For example,
`exchange32(address, value)` loads the previous unsigned 32-bit value,
stores the low 32 bits of `value` and returns the previous value as a
64-bit word. This sequence is non-atomic.

For loads and stores the host accepts plain single-result MIR host invocations 270–277
with I64 arguments and result, one argument for loads and two for stores.
It emits [typed memory instructions](handoff.md) directly on x86-64 and
AArch64. Both RV64 targets use byte operations, shifts and bitwise OR to
avoid misaligned multi-byte accesses. No runtime symbols are needed.
The source map retains function entries. Inlined memory operations have
no call or trap records.

## Overlap-safe copies

`mem::raw::copy(dst, src, count)` accepts three I64 arguments. A positive
count copies that many bytes as if the original source bytes were saved
before writing. The two ranges can overlap in either direction. A zero
or negative count touches neither address. The result is Coil's zero
unit word. The fixture's `move_range` wrapper returns the original count,
while `move_twice` reads a byte, copies in both directions and then reads
another byte.

The producer encodes host invocation 280 as one `ARM_MOVE` instruction
and requests typed interface 1.20 with both memory and move features.
Groups without copies retain their earlier compatible version.

## Atomic words

Pass `--typed --allow-memory --atomic-runtime` to call the target's
[atomic helpers](memory.md#atomic-word-operations). The first two flags
alone only enable ordinary memory access. The third authorizes the
following C imports for the selected group.

| Coil operation | Imported name | Arguments |
| --- | --- | --- |
| `mem::raw::cas64` | `armature_cas64` | address, expected, desired |
| `mem::raw::fetch_add64` | `armature_fetch_add64` | address, delta |

Each argument and result occupies one 64-bit word. Both functions return
the previous value with sequentially consistent ordering. Compare-exchange
succeeds when the result equals the expected word. Addition wraps modulo
2⁶⁴. Use live, writable, eight-byte aligned storage and make every
concurrent access atomic. Discarding the result keeps the memory effect.

The in-process host emits only the imports used. Keep their symbols
distinct from your definitions and other imports. Link a single helper
object into the program. After building the [archive driver](coil.md#compile-selected-functions-from-a-coil-archive)
and [in-process host](coil.md#build-and-try-the-rust-host), run this
example on Linux x86-64.

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/atomic.coil \
    compare_word,increment_word,publish_word x86_64 \
    --typed --allow-memory --atomic-runtime --optimize --debug-lines --unwind-tables \
    >target/direct-caller.o
target/armature-emit x86_64 --atomic-runtime >target/direct-helpers.o
cc -O2 -pthread tests/atomics.c target/direct-caller.o target/direct-helpers.o -o target/direct-threads
target/direct-threads
```

For archives, replace the source and root arguments with the path to
the trusted `.ccoil` file. Keep both permission flags. For cross-compilation
use the same target for both commands except on RV64. There, compile
the caller for `riscv64` or `riscv64+v` and the helpers for `riscv64+a`.
The linked program requires the A extension in addition to the caller's
requirements. For custom symbols use the [archive driver's explicit host
bindings](coil.md#link-atomic-word-operations).

## Verification

Run `scripts/check-direct-memory.sh --cross` to compare source and archive
objects for all seven targets, check permission failures and execute the
C test on all Linux targets. Omit `--cross` for x86-64 Linux execution
only. The test checks every alignment modulo eight, high bits, adjacent
bytes, partially overlapping accesses and signed copy lengths with and
without optimization.
Set `ARMATURE_TYPED_FIXTURES` to keep macOS and Windows objects for native
tests.

Run `scripts/check-direct-atomics.sh --cross` for the atomic fixture.
It checks grants, imported symbols, source and archive agreement, call
locations, unwind ranges and the observed results. Contention checks
run on x86-64 Linux. Native macOS and Windows jobs also exercise threads.
