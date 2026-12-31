# Reuse compiled functions between builds

Armature can reuse an individual function after a process restart. The
cache is optional. Use it when the cost of graph hashing, reading and
decoding a record is lower than the cost of compiling the function.
The [working example](../examples/cached.coil) builds an object with
one callee and many callers.

## Build with a local cache

1. Choose a private directory on a local filesystem with atomic rename.
   Grant the Coil program read and write access. For a packaged driver,
   use `--allow-read --allow-write`.
2. Create `Cache::new(files(directory), pipeline)` using
   `armature::cache::Cache` and `armature::cache_files::files`. Use one
   handle per worker. Separate processes can publish to the same directory.
3. Run your passes and pass the final graph to
   `cache.compile(spec, tables, graph)?`. The result is a
   [compiled body](modules.md#compile-functions-independently) on hits and
   misses alike. Neither path appends sites to the input graph's logs.
4. Call `writer.define_compiled(name, body)?` in source order on the
   writer from `spec.open_compiled(tables)?`, or use a matching module
   directly. The destination assigns IDs, checks signatures, resolves
   named references and places unwind information. Attach current source
   and variable information using the new IDs and body site offsets.
5. Finish with `writer.object.code.finish()?` or link a Linux image as
   usual. Inspect `cache.hits`, `cache.misses` and `cache.write_failures`
   on the handle. Failed compilations count as misses and produce no entry.

The cache stores executable code. **Only use stores whose writers you
trust.** SHA-256 detects accidental changes and entries returned for the
wrong key. Anyone who can replace the code can also replace its checksum.

## Compile a batch

Use `cache.define_all(spec, tables, workers, jobs, writer.define_compiled)?`
with the [same inputs as parallel compilation](modules.md#compile-a-list-of-graphs).
For example, supply `jobs` as a `Vec<(string, Graph)>` in definition order.
The return value counts installed functions. You can also use the
[archive driver flags](coil.md#reuse-archive-functions-and-compile-in-parallel).

The cache probes up to 32 functions per thread at a time. It sends only
distinct misses to the compiler. Store callbacks and object installation
run on the calling thread. Lookups can run ahead of a failure, so keep
lookups free of publication side effects. The first failing definition
stops installation. Earlier functions remain installed. The counters
include work up to and including that definition. A failed publication
can be retried for another occurrence of the same graph.

## What invalidates an entry

The lookup key includes the graph in block order, types, operands, exact
constant bits, symbol names, annotation keys, ABI, ISA features, unwind
setting, pipeline string, code generation revision and record version.
Mutable logs and final layout addresses are excluded. Name the passes,
their order, settings and any external facts that affect lowering in
`pipeline`. Use a stable, unambiguous encoding for that string.

Changing an out-of-line callee's implementation leaves callers reusable
when its name and contract stay the same. Inlining a changed callee
changes the caller graph. A frontend that wants to skip graph construction
or optimization needs its own dependency tracking upstream. This cache
starts after those steps.

Backend maintainers should bump `CODEGEN_VERSION` in `cache_key.coil`
when emitted code or canonical graph encoding changes. Bump
`FORMAT_VERSION` in `cache_codec.coil` when the record layout changes.
Update the golden key in `tests/cache_key.coil` for either change. Both
revisions enter the key, so old files become unreachable without migration.

## Storage and eviction

The file store creates the directory on first publication. Each
`<key>.armcache` record contains a relocatable function plus a checksum
over the ASCII key and encoded bytes. Records above 64 MiB are skipped.
A publisher reserves a temporary directory, closes the completed file
and renames it into place. A crash can leave a staging directory behind.
The store makes no power-loss durability guarantee.

Call `armature::cache_files::prune(directory, max_bytes)` to keep newer
entries that fit the byte budget, or `clear(directory)` to remove all
published entries. Both return the number removed. These operations skip
unrelated files and staging directories. Run pruning between builds for
a predictable bound. Concurrent writers can add files during pruning.

For another store, supply `new Store(lookup, publish)` from
`armature::cache_store`. The lookup callback takes a 64-character
lowercase hexadecimal string and returns `Option<Vec<byte>>`. Publication
takes the same key and opaque bytes and returns a success flag. Treat
read failures as misses and publish complete records atomically. A
failed write still returns the compiled body to the caller. Missing,
truncated or corrupt entries trigger ordinary compilation.

## Reproduce the checks

Run `scripts/check-cache.sh x86_64 128` to compare separate processes
for direct emission, an empty cache, an unchanged rebuild and a change
to one callee. It checks hit counts and compares the complete objects
with clean builds. The timer includes graph construction, cache I/O and
object assembly. It excludes process startup and writing the final object.
Use `scripts/check-cache-files.sh` to race publishers and exercise pruning.

One sample on a shared Linux x86-64 AMD EPYC 9V74 host with Coil 0.1.0
in release mode produced the following results. Each row was a fresh
process. The warm and edited objects matched the corresponding direct
objects byte for byte.

| Build | Hits | Misses | Elapsed ms |
| --- | ---: | ---: | ---: |
| Direct | — | — | 37.74 |
| Empty directory | 0 | 128 | 72.45 |
| Unchanged | 128 | 0 | 15.05 |
| One callee changed | 127 | 1 | 10.33 |
| Direct after edit | — | — | 54.34 |

The empty-cache build paid for hashing, encoding and publishing 128
files. Times vary with filesystem and host load. The hit counts show
which functions were reused even when timings fluctuate.
