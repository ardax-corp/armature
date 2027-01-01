# Integer dispatch from Coil MIR

> **Support is suspended.** The code described here stays in the repository
> but is not built, tested or extended. See the [adapter status](../adapters/README.md).

With `--typed --optimize --balance-switches`, the
[in-process host](coil.md#build-and-try-the-rust-host)
can replace a chain of equality branches with a single
[typed switch](handoff.md#integer-switches-121). Try it on x86-64 Linux
after building the host and shared library.

```sh
host=target/archive-build/debug/armature-inprocess
roots=typed_sparse,typed_if_chain,typed_join
"$host" --source --root ../coil-stdlib/src adapters/fixtures/direct_switch.coil \
    "$roots" x86_64 --typed --optimize --balance-switches --debug-lines --unwind-tables >target/dispatch.o
cc -std=c11 -O2 tests/typed_direct_switch.c target/dispatch.o -o target/test-dispatch
target/test-dispatch
```

The [fixture](../adapters/fixtures/direct_switch.coil) contains a sparse
seven-case match, a sixteen-test `if` chain and a match whose results feed a
checked addition. The same optimization applies to MIR loaded from a Coil
archive. The host recognizes the actual branches emitted by Coil. The
current Coil frontend already builds search trees for simple integer
matches with eight or more distinct literal cases. Those trees stay intact.

## When the optimization applies

The host looks for at least seven tests of the same I64 value against
different I64 literals. Either operand order is valid. Equality branches
take the case on true and inequality branches take it on false. The
first block may do other work before the tests. Each following test
must consist entirely of the constant, comparison and branch and must
have just the preceding test as its predecessor along a forward edge.
A chain stops when one of these conditions fails.

The host preserves the original predecessor for each case and for the
fallback when collecting phi arguments. It keeps the original branches
if any outgoing argument needs a discarded constant or comparison, if
the keys repeat or if the selector and outgoing arguments together
need more than 256 distinct values. Groups using managed handle hooks
keep their original branches so ownership checks see the original edges.

The host sorts the keys, omits the comparison blocks and emits signed
`ARM_SWITCH`. Only groups using this record require typed version 1.21.
Calls and checked arithmetic keep their original source locations.
The [switch builder](switches.md) uses at most four comparisons for seven
sparse keys and five for sixteen. A balanced tree can increase code size
and make early hits more expensive. Use it when misses and late hits
are frequent and check the result against your workload. The host keeps
this transformation off by default, including with `--optimize` alone.
The `--balance-switches` flag requires both `--typed` and `--optimize`.

## Verification

Run `scripts/check-direct-switch.sh --cross` to compare source and archive
objects with and without optimization on all targets. The script checks
flag validation and debug line entries. On Linux the same C oracle
exercises the direct typed producer with balancing on and off and the
format 35 importer. Omit `--cross` for x86-64
Linux execution only. Set `ARMATURE_TYPED_FIXTURES` to retain macOS and
Windows objects for native tests.

## Code size and dispatch cost

The balanced form favors long searches. For a common first case or a
size-sensitive build, keep the default branch order. The table shows
function bytes and instructions executed by Unicorn for `typed_if_chain`
with `--typed --optimize`. Each row includes one hit per case in source
order and four misses. The mean gives each input equal weight. These
counts do not predict branch mispredictions or wall time.

| Linux target | Order | Bytes | First hit | Mean | Maximum |
| --- | --- | ---: | ---: | ---: | ---: |
| x86-64 | Original | 291 | 4 | 24.05 | 39 |
| x86-64 | Balanced | 641 | 20 | 17.55 | 25 |
| AArch64 | Original | 284 | 4 | 25.15 | 41 |
| AArch64 | Balanced | 612 | 20 | 18.55 | 29 |
| RV64 | Original | 284 | 4 | 25.35 | 41 |
| RV64 | Balanced | 604 | 20 | 18.20 | 28 |

Reproduce the comparison from the repository root with the in-process
host, Python test dependencies and `readelf` installed. The script checks
the result for every input and toggles only `--balance-switches`.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/direct_switch.coil -o target/dispatch.ccoil
python3 -B testing/direct_switch.py target/dispatch.ccoil
```
