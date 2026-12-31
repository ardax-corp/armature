# Managed updates and exception cleanup

These Linux x86-64 benchmarks compile [typed programs](handoff.md) through
the shared library. Follow the [toolkit setup](coil.md#compile-in-process-on-linux)
and build the library from the revision you want to measure. Run from the
checkout with a C11 compiler, C++17 compiler, GNU binutils and Python 3.10+.

```sh
scripts/build-library.sh
scripts/bench-managed.py --json target/managed.json
scripts/bench-cleanup.py
```

These fixtures provide their own host hooks. Use them to check generated
control flow and ownership traffic. Absolute timings include those hooks
and the benchmark checks. They do not predict costs in the Coil runtime.
The [precision measurements](precision.md) cover unboxed records and F32
code separately.

## Vector updates

The [typed driver](../benchmarks/managed.c) creates a vector containing
the integers 1 through 16 with room for one more. Both paths append the same
input, sum the result and drop it. The shared path retains a second owner
until the generated update returns. The update must copy to preserve that
owner's data. The unique path can update in place. Neither path needs to
grow its backing storage.

| Per invocation | Unique | Shared |
| --- | ---: | ---: |
| Uniqueness checks | 1 | 1 |
| Retains | 0 | 1 |
| Releases | 1 | 3 |
| Copies | 0 | 1 |
| Vector allocations | 1 | 2 |
| Vector frees | 1 | 2 |

One warmup and five measured samples alternate flag order. Each process
validates 128 calls before timing 200,000 updates including creation and
final release. Use `--iterations`, `--repeat` and `--warmups` to adjust
these counts. The compiler timer covers the typed compilation call.
Peak RSS covers each entire compiler or executable process. The JSON
report includes object hashes, flags and individual samples.

Counters cover dynamic operations on the fixture's own vectors. The copy
path releases both references to the original and one to the copy.
Optimization flags 0 and 1 must preserve these observable operations.

## Exceptions and live owners

`scripts/bench-cleanup.py` builds the [guard fixture](../tests/typed_guard_cleanup.c)
twice with unwind tables enabled, first with flag 2 and then with flag 3
for optimization. The [C++ harness](../benchmarks/cleanup.cpp) passes two
owners and one borrow. The generated function acquires one more owner.
Every invocation must release all three owners exactly once and leave
the borrow untouched.

* `success` adds 41 and 1 and releases the three owners in acquisition order.
* `guard` overflows a signed addition. The generated failure block releases
  the owners in reverse order before the reporter throws. The harness
  checks the reason and the full 64-bit source site.
* `observer` throws from the imported observer after successful addition.
  The generated landing pad must release the owners during unwinding.

Each process checks 100 warmup calls before measuring 10,000 invocations.
Five samples alternate the order of plain and optimized binaries.
`target/cleanup.json` records the library hash, flags, function size,
dynamic hook counts per sample, timings and median absolute deviation.
Use `--iterations`, `--repeat` and `--output` to change the run.
Time includes C++ exception handling where applicable. The handles here
are tokens. This experiment cannot measure the exception allocator or
the cost of freeing real managed objects.
