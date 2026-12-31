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

## Sample measurements

Armature `697a2d2` on an AMD EPYC 9V74 Linux x86-64 host with GCC 14.2.0
and the [precision baseline's Coil executable](precision.md#baseline-with-separate-passes)
produced adapter SHA-256
`cc983bdfbe38db7dac12c05b183f6f36e8f7b98a4de055a7a0b33b8f41042d2a`.
I ran each benchmark separately with the defaults above, prefixing its
command with `taskset -c 2` to keep processes on one CPU. Timings are
median ± median absolute deviation over five samples.

| Flags | Compile µs | Compiler KiB | Unique ns | Shared ns | Program KiB unique / shared |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0 | 926 ± 210 | 14612 | 30.6 ± 2.1 | 57.2 ± 7.5 | 624 / 620 |
| 1 | 1424 ± 241 | 15640 | 33.9 ± 5.0 | 47.1 ± 5.1 | 624 / 624 |

The vector objects were byte-identical with 349 bytes of function code.
The timings therefore give no evidence of faster generated code from
enabling optimization. Each unique update requested 76 bytes and each
shared update requested 152 bytes. All allocations were freed.

| Flags | Success ns | Reporter exception ns | Observer exception ns |
| --- | ---: | ---: | ---: |
| 2 | 38.0 ± 1.7 | 1154 ± 79 | 1440 ± 81 |
| 3 | 33.7 ± 0.6 | 1107 ± 67 | 1696 ± 235 |

Both guard functions occupied 552 code bytes each, excluding unwind tables.
All three paths released exactly three owners per call. The timing difference
between the two exceptional paths includes the observer, reporter and
different throw sites. This comparison cannot isolate landing pad cost.
