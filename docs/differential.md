# Reproduce a generated code failure

Run from the checkout with the [local toolkit and stdlib](../README.md#run-locally).
The harness uses Python 3.12 in CI. Use the same Python version, Coil
toolkit and checkout for comparisons.

```sh
python3 -m pip install unicorn==2.1.4 capstone==5.0.6
scripts/differential.sh --seed 0 --count 48
```

Each seed selects one function or graph and one set of runtime inputs.
CI covers seeds 0 through 47. For a longer local run, start at another
seed and increase the count. The following run covers 48 through 2047.

```sh
scripts/differential.sh --seed 48 --count 2000
```

## What is checked

The [generator and interpreter](../testing/cases.py) use Python integers
with explicit wrapping and signed comparisons. The [Coil test driver](../testing/compile.coil)
constructs the same IR and calls `generate` or `generate_graph`. It compiles
each case separately for x86-64 System V and AArch64 AAPCS64. The driver
only reads fixtures created by this harness. Its integer records are
private test data and have no compatibility guarantee.

- Cases mix 32- and 64-bit arithmetic, comparisons, conversions, unused
  nodes, repeated operands and values live across indirect calls.
- Graphs vary the number of blocks and edge widths. They include
  permutations, repeated arguments, forward branches and bounded loops.
  Each loop executes at most four times.
- The [runner](../testing/differential.py) compares the return value, final
  memory word and ordered trace of stores and ten-argument callbacks.
  The callback checks stack alignment and overwrites volatile registers.
  The runner also checks that the function returns with the stack restored.
- Before running the seeds, the harness replaces a register move in a
  swap with a no-op on each architecture. Both corrupted programs must
  disagree with the interpreter. This probe exercises the reducer too.
  If instruction selection changes the swap sequence, update the probe
  to remove a move in the new sequence.

The current generator uses integer parameters, a single shared memory word,
and a fixed callback signature. Keep the dedicated narrow-memory, ABI and
Coil adapter tests in `scripts/test.sh --cross` as additional coverage.

## Isolate a failure

The runner reports the seed, target and mismatch category. It tries
bypassing blocks and replacing node uses with earlier same-width values.
It retains a reduction only when the interpreter terminates and the same
failure category remains on that target. The result is a smaller example
when possible, with no guarantee of minimality. A compiler timeout saves
the original case directly.

For example, if seed 52 failed on AArch64, use the first command for the
original and the second for the saved case. Both commands check both
targets. Keep the original seed because it supplies the arguments and
initial memory even during replay.

```sh
scripts/differential.sh --seed 52 --count 1
scripts/differential.sh --seed 52 --replay target/reduced-aarch64-52.txt
```

The runner stops at the first mismatch. Copy the file out of `target/`
before repeating a failing run if you need to preserve it. Turn a confirmed
failure into a focused regression test alongside the existing fixtures.
