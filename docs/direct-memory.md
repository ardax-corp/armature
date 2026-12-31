# Raw memory through the typed Coil host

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
The direct producer rejects atomic host invocations. Separate atomic
helper bindings are available in the
[archive object driver](coil.md#link-atomic-word-operations).

## Verification

Run `scripts/check-direct-memory.sh --cross` to compare source and archive
objects for all seven targets, check permission failures and execute the
C test on all Linux targets. Omit `--cross` for x86-64 Linux execution
only. The test checks every alignment modulo eight, high bits, adjacent
bytes, partially overlapping accesses and signed copy lengths with and
without optimization.
Set `ARMATURE_TYPED_FIXTURES` to keep macOS and Windows objects for native
tests.
