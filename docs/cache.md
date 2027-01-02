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
5. Finish with `writer.object.code.finish()?` or [link an image](images.md).
   Inspect `cache.hits`, `cache.misses` and `cache.write_failures`
   on the handle. Failed compilations count as misses and produce no entry.

Darwin builds with unwind tables use a separate cache key from older
compact-only records. New framed bodies can be shared across Mach-O and
JIT builds. The image linker assigns the final frame addresses.

The cache stores executable code. **Only use stores whose writers you
trust.** SHA-256 detects accidental changes and entries returned for the
wrong key. Anyone who can replace the code can also replace its checksum.

## Keep a bounded cache in memory

For repeated builds in one process, create
`let memory = armature::cache_memory::Memory::new(8388608);` for an
8 MiB budget. Pass `memory.store()` to `Cache::new` in place of
`files(directory)`. Keep the memory handle across builds. All stores
from that handle share entries. Use them on one calling thread, including
when compiling a batch with multiple workers. No filesystem access is
needed.

`memory.size()` counts each serialized record plus its 64-byte key.
It excludes spare allocation capacity and map overhead. Replacing an
entry credits its previous charge. If a new record fits by itself but
would exceed the remaining budget, the store clears all entries before
inserting it. An oversized record fails publication and leaves the cache
intact. A budget below 64 bytes disables storage. Call `memory.clear()`
to drop all entries while keeping existing store handles usable.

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

### Skip scalar passes on a hit

For unoptimized graphs use
`cache.define_scalar(spec, tables, workers, jobs, slots, schedule, writer.define_compiled)?`.
Pass the original graphs as `jobs`. For example, use `false, true` for
the two switches to keep explicit stack storage and schedule blocks after
the [standard scalar passes](pipeline.md). Set `slots` to true to promote
eligible private fields. Use `schedule = false` to skip the final reorder.
The batch uses the same thread budget, counters and error order as
`define_all`. `cache.define_level(spec, tables, workers, jobs, level, writer.define_compiled)?`
does the same for an [optimization level](pipeline.md#start-from-an-optimization-level).

The cache hashes the input graph before running any passes. A hit skips
optimization, scheduling and machine code generation. On a miss, one
worker performs all three steps and the caller publishes the resulting
body. Even a single thread can use this path. Source maps that require
inspecting the transformed graph should still use `define_all` after
running passes on the caller.

This choice trades reuse across equivalent inputs for less repeated work
on identical inputs. Two graphs that differ only in an unused constant
can produce identical machine code but still take two entries. Use the
[cache benchmark](cache-scalar.md) to compare both placements.

## What invalidates an entry

The lookup key includes the graph in block order, types, operands, exact
constant bits, symbol names, annotation keys, ABI, ISA features, unwind
setting, pipeline string, code generation revision and record version.
Mutable logs and final layout addresses are excluded. Name the passes,
their order, settings and any external facts that affect lowering in
`pipeline`. Use a stable, unambiguous encoding for that string.

Changing an out-of-line callee's implementation leaves callers reusable
when its name and contract stay the same. Inlining a changed callee
changes the caller graph. Skipping graph construction requires your own
upstream dependency tracking.

The scalar path adds its own key prefix, scalar pass revision, slot
promotion setting and scheduling setting. It can share a store and
pipeline string with `define_all` without sharing entries. Include any
frontend passes or external inputs in the pipeline string as usual. An
optimization level has a prefix and a revision of its own too.

Backend maintainers should bump `CODEGEN_VERSION` in `cache_key.coil`
when emitted code or canonical graph encoding changes. Bump
`FORMAT_VERSION` in `cache_codec.coil` when the record layout changes.
Bump `SCALAR_VERSION` in `cache_key.coil` when the built-in scalar
sequence or scheduling can produce a different graph for the same input.
This last revision affects only `define_scalar`. `LEVEL_VERSION` does the
same for the optimization levels and `define_level`. Update the corresponding
golden keys in `tests/cache_key.coil`. Superseded files become unreachable
without migration.

Level revision 2 corrects mask elimination for I32 divisors with nonzero
high bits and makes packed searches opt-in. It repopulates `define_level`
entries and gives `FullPageReads` a distinct key from `Full`. Raw graph and
scalar keys stay unchanged.

Scalar revision 8 turns multiplications by a power of two into shifts.
Upgrading from scalar revision 7 repopulates `define_scalar` entries and
leaves raw graph keys unchanged.

Scalar revision 7 merges equal values that had evicted each other from the
lookup table of [value reuse](typed.md#reusing-common-subexpressions) before.
Upgrading from scalar revision 6 repopulates `define_scalar` entries and
leaves raw graph keys unchanged.

Scalar revision 6 folds constant offsets into accesses before promoting
slots, and [ignores unused addresses](typed.md#promoting-stack-fields-to-ssa)
while promoting. Upgrading from scalar revision 4 repopulates
`define_scalar` entries. This scalar revision alone leaves raw graph keys
unchanged.

Scalar revision 4 [merges equal values](pipeline.md#choosing-the-order) before
it forwards loads too, so two loads from an address that was computed twice
become one. Upgrading from scalar revision 3 repopulates `define_scalar`
entries and leaves raw graph keys unchanged.

Scalar revision 3 adds [load forwarding](graph-forward.md) before
common subexpression elimination with either slot promotion setting.
Upgrading from scalar revision 2 repopulates `define_scalar` entries.
This scalar revision alone leaves raw graph keys unchanged.

Code generation revision 36 saves registers in front of a loop
[that needs them](design.md#saves-after-an-early-return), also if the calls
come behind it. Upgrading from revision 35 repopulates both raw and scalar
entries on every target.

Code generation revision 35 writes masks, tests of zero, zero constants and
comparisons in fewer bytes. Upgrading from revision 34 repopulates both raw
and scalar entries on every target.

Code generation revision 34 emits the moves of an edge to a later block after
the last block, so that the way to the next block doesn't jump over them.
Jumps to a block that only jumps on go to its target. Upgrading from revision
33 repopulates both raw and scalar entries on every target.

Code generation revision 33 gives the block after a loop the registers of the
loop, also where another block leads to it. Upgrading from revision 32
repopulates both raw and scalar entries on every target.

Code generation revision 32 no longer clears the upper half of a register
that already has it clear. Upgrading from revision 31 repopulates both raw
and scalar entries on every target.

Code generation revision 31 shifts left by one, two or three with LEA on
x86-64 when the operand is still needed. Upgrading from revision 30
repopulates both raw and scalar entries on every target.

Code generation revision 30 keeps more values of a
[loop of one block](design.md#split-live-ranges) where the next round
expects them. Upgrading from revision 29 repopulates both raw and scalar
entries on every target.

Code generation revision 29 [keeps values in one register](design.md#register-assignments-across-blocks)
from block to block. Upgrading from revision 28 repopulates both raw and
scalar entries on every target.

Code generation revision 28 keeps values in
[preserved registers](calls.md#preserved-registers) on Windows x64.
Upgrading from revision 27 repopulates both raw and scalar entries on every
target. The record format stays at 2.

Code generation revision 27 keeps values in
[preserved registers](calls.md#preserved-registers) on Apple Silicon and
with macOS unwind tables. Upgrading from revision 26 repopulates both raw
and scalar entries on every target. Record format 2 adds the saved
registers of the compact unwind record.

Code generation revision 26 reads a vector argument from the stack once
instead of twice. Upgrading from revision 25 repopulates both raw and
scalar entries on every target. The record format stays at 1.

Code generation revision 25 no longer pushes RSI or RDI for a division on
Windows x64, which no unwind table could describe. Upgrading from revision
24 repopulates both raw and scalar entries on every target. The record
format stays at 1.

Code generation revision 24 keeps floating values in
[preserved registers](calls.md#preserved-registers) on AArch64 and RV64,
passes two-word results [straight to their uses](design.md#two-word-results)
and leaves the frame record out of [small leaf functions](design.md#leaf-functions-without-a-frame-record)
with unwind tables. Upgrading from revision 23 repopulates both raw and
scalar entries on every target. The record format stays at 1.

Code generation revision 23 [saves preserved registers later](design.md#saves-after-an-early-return)
in functions that can return without them. Upgrading from revision 22
repopulates both raw and scalar entries on every target. The record format
stays at 1.

Code generation revision 22 [splits live ranges](design.md#split-live-ranges)
in functions that keep values on the stack. Upgrading from revision 21
repopulates both raw and scalar entries on every target. The record format
stays at 1.

Code generation revision 21 fixes two kinds of wrong code. On x86-64 and
AArch64, packed vector operations could overwrite live F32 and F64 values
when the graph also had an integer-only block. On those targets and RV64
with Zba, an 8-byte struct with a floating field used the wrong register
file at a base plus index address. Upgrading repopulates both raw and
scalar entries on every target. Rebuild previously linked objects that contain either pattern. The
record format stays at 1.

Code generation revision 20 breaks false dependencies in x86-64 scalar
conversions and square roots and omits unnecessary REX prefixes. Upgrading
from revision 19 repopulates both raw and scalar entries on every target.
The record format stays at 1.

Code generation revision 16 uses MOVAPS for x86-64 F32 and F64 copies
between XMM registers. Scalar memory accesses keep their original width.
Revision 15 uses x86-64 SBB when a fused subtraction
can overwrite its left input and move the result to the right input’s
register. Revision 14 allows a scalar selection to reuse a dying
condition register. Revision 13 fixed register reuse in x86-64 carry chains
and AArch64 remainder instructions. Revision 12 fixed reuse of the right
input after x86-64 spill promotion, affecting I128 division. Rebuild
previously linked objects containing affected arithmetic.
The revision is shared across targets, so upgrading from revision 15
repopulates both raw and scalar entries on every target. The record
format remains at 1. Scalar revision 2 lets selects consume I32 flags
directly when a boolean conversion would duplicate the test.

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

`scripts/check-cache-stress.sh` runs builds for several targets in one
directory while other processes prune it, damage its entries and get
killed. Pass a number of seconds to extend the default of eight. Every
build must match a clean object. `tests/cache_stress.coil` compares direct,
threaded, cold and warm builds on every target, including relocations,
debug rows and linked images. It also changes one input at a time and
covers small memory budgets, unreliable stores, old and damaged records
and failures at each position in a batch.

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
