# Measuring cache placement around scalar passes

A frontend using the standard [scalar pipeline](pipeline.md) can look up
a compiled function as soon as its input graph is ready. Use
`cache.define_scalar(spec, tables, workers, jobs, slots, schedule, writer.define_compiled)?`.
A hit skips scalar passes, optional block scheduling and code generation.
The caller still builds and hashes the graph, reads and checks the record
and installs the body. Use a [trusted cache directory](cache.md).

The scalar cache key includes the original graph, scalar pipeline
revision, slot promotion and scheduling flags, along with the normal
target and pipeline settings. Its entries are distinct from those of
`cache.define_all`. An edit that disappears during optimization can still
invalidate a scalar entry. Conversely, hashing a smaller optimized graph
can save work if the frontend already needs to run its own passes.

## Reproduce the comparison

Run on a Linux host with a local filesystem.

```sh
scripts/bench-parallel.sh --cache --slots --schedule --workload mixed --functions 128 --repeat 5
```

The runner compares two placements at each thread budget.

- **serial** runs all scalar passes on the caller, reorders blocks if
  requested, and calls `cache.define_all` on the transformed graphs.
- **worker** calls `cache.define_scalar` on the original graphs. The
  compilation threads run the same passes and scheduling on misses.

Both use the [same synthetic inputs and timing boundaries](parallel-scalar.md).
The mixed workload has one large function with branches and a call per
four functions. The slot option adds private stores and loads to both
inputs. The timer includes key generation, cache I/O and installation but
excludes graph construction, object finishing and output.

Each trial starts with an empty directory for each placement and thread
count. A second process reopens it for the warm build. Cold and warm
refer to Armature's entries. The runner leaves the operating system's
filesystem cache alone. It requires all misses followed by all hits,
zero failed writes, and byte-for-byte equality with an uncached serial
pass build. Use `--no-build` to reuse the packaged benchmark with another
target or workload.

## Example results

Two runs of the command above on a shared AMD EPYC 9V74 Linux host
with a four-CPU quota produced the following ranges of five-trial
medians. Both used Coil 0.1.0 release mode and x86-64 Linux output with
unwind tables. All 120 cached outputs matched the 30,920-byte reference.

| Threads | Passes | Cold define ms | Warm define ms | Warm peak KiB |
| ---: | --- | ---: | ---: | ---: |
| 1 | serial | 111.35–140.72 | 54.28–103.55 | 11,724–11,728 |
| 1 | worker | 125.55–167.52 | 13.86–14.38 | 8,812–8,908 |
| 2 | serial | 134.61–144.54 | 53.62–77.35 | 11,724–11,728 |
| 2 | worker | 80.58–117.43 | 11.41–13.70 | 8,924–8,996 |
| 4 | serial | 150.05–162.37 | 68.75–96.85 | 11,756–11,776 |
| 4 | worker | 107.58–126.23 | 12.85–15.21 | 9,044–9,052 |

Looking up the original graph reduced warm time and memory at every
thread count in these runs. A fully warm build has no compilation work
to distribute. Cold results varied with host load, especially at one
thread. Compare both cases on the intended workload and filesystem.
