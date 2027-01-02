# Running scalar passes on compiler threads

Use `armature::parallel::define_scalar(spec, tables, workers, jobs, slots, schedule, writer.define_compiled)?`
to run the standard [scalar graph passes](pipeline.md) on the thread that
compiles each function. As with [batch compilation](modules.md), use the
same target and unwind settings when creating the writer. The positive
thread count includes the calling thread. It installs definitions in
input order and returns the number installed on success.

Each thread builds its own pass list. Set `slots` to enable private stack
field promotion and `schedule` to apply `armature::loops::reorder` after
the scalar passes. Use `define_level(spec, tables, workers, jobs, level, writer.define_compiled)?`
for an [optimization level](pipeline.md#start-from-an-optimization-level)
instead. For a custom pass sequence, transform the graphs in
your frontend before calling `define_all`.

## Measuring pass placement

Run the [benchmark](../scripts/bench-parallel.sh) on Linux.

```sh
scripts/bench-parallel.sh --scalar --slots --schedule --workload mixed --functions 128 --repeat 5
```

At each thread count the benchmark compares two ways to compile the
same inputs.

- **serial** runs `transform_graph_many(g, scalar_graphs(slots))` and optional
  reordering on the caller for the entire batch, then passes the transformed
  jobs to `define_all`. Code generation uses the selected thread count.
- **worker** passes the original graphs directly to `define_scalar`. Each
  thread transforms its group of graphs, then generates their code. Going
  back and forth for every function costs more, because the passes and the
  code generator do not fit in a core's caches together.

The runner uses the one-thread serial pass run as the reference and
checks every complete object byte for byte. It starts a fresh process
for each sample and rotates the order between trials. `define_ms` covers
passes, optional scheduling, worker dispatch, code generation and
installation, but neither making nor freeing the input graphs. Wall time, CPU time and peak resident memory cover the
whole process, including graph construction, object finishing and file
output.

The small workload has one block per function. Large functions repeat
a two-arm branch and join eight to twelve times, then call an external
symbol. Mixed inputs contain one large function in every four. The
`--slots` option adds a private store and load to each small function and
each large branch arm, and enables promotion in both configurations.
Use `--scalar` alone to keep the original graphs. Use `--no-build` to
reuse the packaged executable for another target or workload.

## Example results

The command above produced these medians on a shared AMD EPYC 9V74
Linux host with a four-CPU quota, Coil 0.1.0 release mode and x86-64
Linux output with unwind tables. All 30 objects were identical at
30,920 bytes each.

| Threads | Passes | Define ms | Wall ms | CPU ms | Peak KiB |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1 | serial | 90.10 | 95.67 | 95.13 | 12,980 |
| 1 | worker | 85.20 | 91.33 | 90.92 | 13,192 |
| 2 | serial | 83.40 | 90.19 | 103.84 | 14,068 |
| 2 | worker | 53.81 | 61.70 | 98.84 | 14,336 |
| 4 | serial | 79.02 | 87.81 | 130.50 | 14,664 |
| 4 | worker | 62.29 | 71.76 | 180.92 | 15,228 |

Two threads with worker passes gave the shortest median definition time
in this run. Compared with serial passes at two threads, they reduced it
by 35% and used 268 KiB more peak memory. Four threads consumed more CPU
time and memory. Measure with representative graphs and host contention
when choosing a thread budget.
