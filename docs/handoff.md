# Typed input from C

Use this experimental version 1.34 profile to compile a group of
standalone functions from an in-process host. It supports native F32,
F64, explicit precision changes, integer arithmetic, calls,
[variadic C calls](#variadic-c-calls-127),
[variadic calls with live owners](#variadic-calls-with-live-owners-131), branches,
[scalar selection](#scalar-selection-126),
loops, [integer switches](#integer-switches-121), [two-field results](#two-field-results-13),
[by-value pair arguments](#by-value-pair-arguments-14),
[compact F32 pairs](#compact-f32-pairs-15), [scalar memory](#scalar-memory-16),
[read-only word tables](#read-only-word-tables-134), [local stack storage](#local-stack-storage-17),
[opaque handles](#opaque-handles-18), [managed pair results](#managed-pair-results-123),
[managed pair transfers](#managed-pair-transfers-124),
[borrowed pair parameters](#borrowed-pair-parameters-132),
[borrowed pair results](#borrowed-pair-results-133),
[cleanup on failed checks](#cleanup-on-failed-checks-125),
[returning check failures](#returning-check-failures-128),
[fallible calls](#fallible-handle-calls-19),
[failure returns](#failure-returns-110), [checked arithmetic](#checked-arithmetic-111),
[bounds checks](#bounds-checks-113), [borrowed projections](#borrowed-projections-114),
[local projections](#local-projections-130),
[vector kernels](#vector-kernels-115), [128-bit integers](#128-bit-integers-116),
[wide saturation](#wide-saturation-117), [checked integer widths](#checked-integer-widths-118),
[vector values](#vector-values-119), [overlap-safe moves](#overlap-safe-moves-120) and hard traps.
A producer can pass the fields of a small aggregate
as individual scalar arguments when both ends agree. The producer owns
that choice and must preserve any public ABI.

The [FFI extension](#c-imports-and-callbacks-12) supports C imports,
callbacks and void results. Hosts can supply their own object operations
through ordinary imports. Handle cleanup on exceptions is
[opt-in](#handle-cleanup-on-unwind-122).
Hosts can supply
[source locations](#source-locations) for entries, calls and traps.
The interface is its own package. It needs `src/`, `interface/` and the
standard library, and no language adapter.
For Coil source or archives, the [direct scalar producer](coil.md#send-coil-scalars-directly-to-the-typed-interface)
also supports [managed vector reads](coil.md#read-managed-elements-directly). The [format 35 bridge](coil.md#compile-in-process-on-linux)
covers additional operations. Coil's default compiler
and its archive format are unchanged.

## Android object output

Pass `"aarch64-linux-android"` or `"x86_64-linux-android"` to the ordinary,
cached or debug typed entry points. Link the resulting [ELF64 objects](modules.md#android)
with the NDK for your minimum API level.

## iOS object output

Pass `"aarch64-apple-ios"` or `"aarch64-apple-ios-sim"` to the ordinary,
cached or debug typed entry points. Both produce [ARM64 Mach-O objects](modules.md#ios-device-and-simulator)
for iOS 14.0. Use the same target for every object in a static library.
The device and simulator use separate cache entries. Image and closed
text output are unavailable on iOS.

## WebAssembly output

Pass `"wasm32"`, `"wasm32-unknown-unknown"`, `"wasm32-wasip1"` or
`"wasm32-wasip1-threads"` to the ordinary, cached or debug typed entry point to receive
a complete WebAssembly module. See the [Wasm host contract](wasm.md)
for imports, pair and I128 layouts, callbacks, memory and source maps.
For [linker input](wasm.md#relocatable-objects), select `"wasm32-object"`
or `"wasm32-unknown-emscripten"` with the ordinary or cached entry point.
For Coil prelude calls, use the [optional runtime adapter](../adapters/coil_wasm/README.md).
Wasm uses the same cache API and compiles serially. Native unwind tables are unavailable.

## Compile several functions in parallel

When compiling a group, add `ARM_TYPED_JOBS(n)` to the flags of
`armature_compile_typed_v1` or `armature_compile_typed_debug_v1` with
bitwise OR. For example, `ARM_TYPED_JOBS(2) | 3` enables optimization and
unwind tables with up to two compilation threads. The [in-process
host](coil.md#send-coil-scalars-directly-to-the-typed-interface) accepts
`--typed --jobs 2` for both source and archive input.

Coil callers of `compile_typed` and `compile_typed_image` use
`(n << 16) | flags`. Bits 16 through 23 encode a total budget of 1 to
255 threads, including the caller. Zero and one keep uncached compilation on the streaming
path. All other reserved bits must stay zero. This option does not change
the input word format or grant access to memory operations.

The caller decodes up to 32 definitions per thread at a time. Workers
receive graph snapshots and run target lowering and, when requested,
the scalar optimization pipeline. Only the caller reads host pointers,
checks ownership, resolves source locations and installs completed bodies.
Definitions and errors follow input order. Calls remain synchronous.
A single definition and groups using exception cleanup keep serial
emission so the cleanup writer can attach landing pads. Use the default
for small inputs or when minimizing temporary storage.

### Measure typed compilation time

Run the [C benchmark](../benchmarks/typed_jobs.c) on Linux x86-64 with a
matching Coil compiler and standard library. Keep assertions enabled.

```sh
scripts/build-library.sh
cc -std=c11 -O2 -Itarget -Iinterface benchmarks/typed_jobs.c -Ltarget -larmature \
    -Wl,-rpath,'$ORIGIN' -o target/typed-jobs
target/typed-jobs
```

The benchmark compiles 128 functions containing either two or 128 integer
operations each, with optimization and unwind tables enabled. It rotates
thread counts and reports the median wall time of seven calls after a
warmup. The timer covers decoding through object assembly. Building the
input, copying the output and comparing each complete object against
streaming compilation happen outside the timer.

One run on a shared AMD EPYC 9V74 Linux host with a four-CPU quota
and Coil 0.1.0 release mode gave these medians in milliseconds.

| Operations per function | Default | 1 thread | 2 threads | 4 threads |
| ---: | ---: | ---: | ---: | ---: |
| 2 | 21.25 | 20.57 | 12.59 | 12.04 |
| 128 | 194.88 | 209.92 | 165.05 | 107.12 |

Default and one thread run the same code. The difference between those
columns illustrates timing variation under load. Measure your own function
sizes and host contention before choosing a budget.

## Reuse typed functions

The optional cache stores relocatable compiled functions. It works for
single functions, batches and [parallel compilation](#compile-several-functions-in-parallel).
Inputs are still decoded and checked, including ownership and memory
permissions. A hit avoids target lowering and, with optimization enabled,
the standard scalar passes. Groups that request cleanup on unwind use the
ordinary cleanup writer without consulting or populating the cache.

### C hosts

Create a cache once in an active runtime and keep it across calls.
Use one calling thread per cache. Pass the cache as the first argument
to either cached entry point, followed by the same arguments as in the
uncached API. The debug variant is `armature_compile_typed_debug_cached_v1`.
For a complete program see [the C test](../tests/typed_cache.c).

```c
coil_handle cache = armature_cache_new_v1(8 * 1024 * 1024);
if (!cache) abort();
for (int i = 0; i < 2; ++i) {
    coil_handle result = armature_compile_typed_cached_v1(
        cache, "x86_64", names, words, count, ARM_TYPED_JOBS(2) | 3);
    if (!result) abort();
    if (!armature_size_v1(result))
        fprintf(stderr, "%s\n", armature_error_v1(result));
    /* Copy a successful object with armature_copy_v1 before releasing it. */
    coil_handle_release(result);
}
coil_handle_release(cache);
```

`armature_cache_size_v1(cache)` counts serialized bytes and keys against
the [memory budget](cache.md#keep-a-bounded-cache-in-memory). It excludes
map and allocator overhead. A full cache clears its entries to admit a
new record. Oversized records are skipped. Nonpositive budgets disable
retention. Read cumulative counts with `armature_cache_hits_v1`,
`armature_cache_misses_v1` and `armature_cache_write_failures_v1`.
A failed write still returns the compiled function. Call
`armature_cache_clear_v1(cache)` to release entries and reset counts.
The cache and compilation results have independent handle lifetimes.

Run `target/typed-jobs --cache` after building the [benchmark](#measure-typed-compilation-time)
to compare uncached, cold and warm calls. This variant uses two threads
and a distinct live literal per function. It clears the cache before
each trial and checks all 128 misses and subsequent hits against an
uncached object. A shared Linux x86-64 host with an AMD EPYC 9V74,
a four-CPU quota and Coil 0.1.0 release mode gave these seven-trial medians.

| Nodes per function | Uncached ms | Cold ms | Warm ms | Stored bytes |
| ---: | ---: | ---: | ---: | ---: |
| 2 | 10.44 | 17.79 | 4.01 | 25,798 |
| 128 | 119.86 | 121.50 | 43.11 | 74,438 |

The fixed order can favor the last call through CPU cache effects.
A one-off compile pays for publication without benefiting from the stored
entries. Measure with your own edits and graph sizes.

### Coil hosts

Use `typed::handoff::TypedCache::new(store)` with a
[caller-owned store](cache.md). For example, supply
`armature::cache_memory::Memory::new(8388608).store()` for in-process
reuse or `armature::cache_files::files(directory)` for a **trusted**
private directory with read and write permissions.

Pass the resulting cache first to `typed::handoff::compile_typed_cached`
or `typed::handoff::compile_typed_image_cached`, then use the ordinary
arguments in their original order. Observe `cache.hits`, `cache.misses`
and `cache.write_failures`. An object writer and an image builder
can share entries for the same ABI. The [JIT fixture](../testing/jit_runtime.coil)
checks reuse across page sizes and output formats.

Changing targets, unwind settings, debug mode or the optimization
pipeline selects separate entries. Thread budgets, page layout, absolute
import addresses and source file coordinates are outside the key.
Debug builds rebind surviving call and trap IDs to the current source map.
A later input or finalization error may leave valid earlier entries cached.

## Compile a typed image

A Coil host can send the same [typed words](../interface/typed.h) to
`typed::handoff::compile_typed_image` and load the result in memory.
Use the `src`, `interface` and standard library roots. The
[managed host](../testing/jit_runtime.coil) and its
[build script](../scripts/check-jit-runtime.sh) show the complete setup.

```text
compile_typed_image(target, symbols, input, count, flags, locations, page)
    -> Result<TypedImage, string>
```

| Input | Contract |
| --- | --- |
| `target` | [FreeBSD](jit.md#freebsd) `x86_64-freebsd` or `aarch64-freebsd`, Linux `x86_64`, `aarch64`, `loongarch64`, `riscv64`, [`riscv64+v`](jit.md#select-risc-v-vectors-on-linux), [macOS](jit.md#macos) `x86_64-macos` or `aarch64-macos`, and [`x86_64-windows`](jit.md#windows-x64). |
| `symbols` | Comma-separated definition and import names in signature order, followed by any table names. |
| `input`, `count` | A trusted, aligned `ptr` to readable host `int64_t` words and the number of words. Keep them unchanged throughout compilation. |
| `flags` | Combine 1 for optimization, 2 for unwind tables and 4 for the memory extension. Optionally add [a thread budget](#compile-several-functions-in-parallel). Zero selects ordinary emission. |
| `locations` | `None` or `Some(text)` in the [source location format](#source-locations). |
| `page` | Destination page size in bytes, a power of two from 4096 through 2³⁰. For local execution use `armature::jit::page_size()?`. |

The input can be released immediately after compilation. The returned
`TypedImage` holds a reusable `plan` and a vector of function-relative
`rows`. Compilation does not reserve executable pages. Cross-compiling
works without a native loader. The [flat image API](images.md) can also
bind the result for an explicit target address.

For local execution, enumerate `image.plan.imports()`, build a
`HashMap<string, int>` of native addresses and choose the local entries to
expose. Windows always emits typed frame records, including when flags are zero.
For ordinary loading use `armature::jit::load(image.plan, imports, exports)`.
On Linux with locations use
`armature::jit_debug::load_debug_lines(image.plan, imports, exports, image.rows)`.
See [the JIT guide](jit.md) for linking the native runtime, borrowing
an entry with the right signature and closing its mapping. Each load can
bind different imports. Keep the corresponding runtime alive through
the last use of any returned owner.

### Exercise managed calls

Run `scripts/check-jit-runtime.sh` on x86-64 Linux to build an embedded
[Coil library](../testing/jit_values.coil) and run a generated update
function against it. The [bridge](../tests/jit_runtime.c) passes opaque
handles to the library's public API. The function borrows a history,
retains it while reading and appending, returns a new owner and releases
its temporary owner. Releasing the original handle leaves the returned
one usable. The test checks the destructor count, live handles and heap
usage after collection with optimization and unwind tables independently
enabled and disabled. A second version passes a temporary owner through
two calls to a [borrowed helper](#local-projections-130) and checks the
same resource counts with serial and two-worker compilation. A third
version returns a [borrowed pair result](#borrowed-pair-results-133)
containing the history view and an integer. It retains the view before
releasing the temporary owner.

For throwing hooks, use the [cleanup extension](#handle-cleanup-on-unwind-122)
and flag 2. Bind the release hook and both native unwinder imports. A
native bridge must catch the exception before returning to Coil. See the
[typed program](../tests/typed_jit_host.cpp) and [loader](../testing/typed_jit.coil).
Run `scripts/check-typed-jit.sh` to check exceptions before acquisition
and after transferring an owner to a nested call. The nested function
extracts a view and a number from a generated helper's
[borrowed pair result](#borrowed-pair-results-133) and passes them to
the inspector as a [pair argument](#borrowed-pair-parameters-132). It passes the integer that the inspector
returns to a variadic function. After unloading the code, the host
[resolves the saved call sites](jit.md#resolve-a-program-counter) and
checks that a named call and a call through a function pointer map to
the same source line. If either call throws,
the unwinder releases the child and then its parent exactly once each.
The view has no destructor. Add `--cross` on x86-64
Linux to execute the same program under QEMU on AArch64, baseline RV64
and RV64 with V enabled. The launcher checks the image profile reported
by the compiler before starting each guest. These checks use C++ hooks. The public Coil runtime test runs natively.

## Copy position-independent text from C

Use `armature_compile_typed_text_v1(target, symbols, input, count, flags)`
when a host will place a whole group of functions in a single code region.
It takes the same typed input and returns the same kind of compilation
handle as [the object interface](#build-a-host). FreeBSD targets are
`x86_64-freebsd` and `aarch64-freebsd`. Linux targets are
`x86_64`, `aarch64`, `loongarch64`, `riscv64` and `riscv64+v`. Both RISC-V profiles
use LP64D. The last profile enables
[RVV 1.0](riscv64.md) for vector kernels. Choose it only when the destination
supports V with VLEN of at least 128 bits. The byte buffer has no CPU
feature metadata or runtime dispatch. Optimization, memory
access and [parallel compilation](#compile-several-functions-in-parallel)
use the usual flags. Omit the unwind flag.

The group may contain direct calls between its definitions. Compilation
rejects imports, including unused declarations, and any layout requiring
pointer fixups, data or unwind tables. The host still supplies valid
arguments, including any memory addresses or callback pointers, according
to the typed signatures.

- Check `armature_size_v1(h)` and `armature_error_v1(h)` as for an object.
  Use `armature_copy_v1` to copy the entire byte sequence to a 16-byte
  aligned base. It contains target instructions and alignment padding.
- `armature_entry_offset_v1(h, index)` returns the byte offset from that
  base for a zero-based definition index in signature order. Zero is
  valid. Invalid indices, failed compilations and ordinary object handles
  return −1. Read any needed offsets before `coil_handle_release(h)`.
- Preserve the relative placement of the functions. For execution, the
  host must arrange compatible target hardware and ABI, synchronize the
  instruction cache, and switch writable memory to executable read-only
  permissions before calling a function. Keep the region mapped while
  any code or pointer into it remains in use.

Coil hosts can call `typed::handoff::compile_typed_text` with the same
arguments. On success the result contains the code bytes and the vector
of entry offsets in definition order. Both vectors belong to the caller.

## Budget the stack for a group of direct calls

Use `armature_compile_typed_group_v1(target, symbols, input, count, flags)`
for a stack bound on each entry into a [closed code region](#copy-position-independent-text-from-c).
The layout, copy and execution rules above apply. Select plain code (0) or
optimization (1) and add `ARM_ALLOW_MEMORY` for trusted memory operations.
This path accepts Linux and FreeBSD targets and compiles definitions serially without
unwind tables. Coil callers can use `typed::handoff::compile_typed_group`
to receive code, entry offsets and stack bounds in definition order.

All calls must be direct and stay inside the group. Imports, address
references, trap exits, indirect calls and recursive call cycles are
unsupported. Loops within a function are allowed. A loop can call the same
function repeatedly. Use [status returns](#returning-check-failures-128)
to handle checked arithmetic.

After checking the compilation handle, read
`armature_group_stack_v1(handle, index)` before releasing it. The signed
result is a conservative byte bound below the stack pointer just before
the host calls that entry. Zero is valid. A negative value indicates an
invalid index, failed compilation or wrong handle type. Reserve the host's
outgoing arguments separately. The bound includes the entry's own frame,
temporary saves, internal outgoing arguments and the deepest nested call
chain. It can overestimate usage when the largest outgoing argument
area and the deepest callee occur at different calls. A frameless
function that starts with a call can also count its first outgoing area
separately from later calls. Repeated calls
to the same callee contribute once to the peak. The compiler inserts no
runtime stack check. The host must ensure sufficient space at every entry.

For a complete Linux example, run these commands from the repository root
after [setting up the toolkit](../README.md#run-locally).

```sh
scripts/build-library.sh
scripts/check-closed-text.sh
```

The [example host](../examples/closed_text.c) compiles a sum of squares
that calls a second function twice. It checks both entry bounds against a
4 KiB host budget and copies the group into two independent
mappings, publishes both through the [Linux JIT API](../runtime/linux_jit.h)
and frees the compiler runtime before invoking either copy. The host
prints `Both copies returned 25 and -42` on success.
Only execute code from trusted inputs.

## Compile independent leaves from C

Use `armature_compile_typed_leaves_v1(target, symbols, input, count, flags)`
when each function will be placed independently. The Linux and FreeBSD targets, typed
signatures and handle lifetime are the same as for [closed text](#copy-position-independent-text-from-c).
Use flags 0 for plain code or 1 for optimization. Add `ARM_ALLOW_MEMORY`
only for trusted memory operations. This path streams one function at a
time. Worker counts and unwind tables are unsupported.

A leaf can have internal control flow, local slots and multiple results.
The batch must have no imports. Every prepared graph must be free of calls
(including callbacks), symbol addresses and trap exits. Use
[status returns](#returning-check-failures-128) for checked arithmetic.
One rejected definition fails the whole batch.

After checking the handle for errors, use `armature_copy_v1` to copy the
packed code. To extract definition `i` of `definitions`, read its byte
range and stack bound before releasing the handle.

```c
int64_t start = armature_entry_offset_v1(h, i);
int64_t end = i + 1 == definitions ? armature_size_v1(h)
                                    : armature_entry_offset_v1(h, i + 1);
int64_t stack = armature_leaf_stack_v1(h, i);
if (start < 0 || end <= start || stack < 0 || stack > budget) {
    return false;
}
// Copy end - start bytes from packed + start to a 16-byte aligned address.
```

There is no padding between functions. Install each function at its own
aligned address and follow the [execution and cache requirements](#copy-position-independent-text-from-c).
`armature_leaf_stack_v1` returns −1 for invalid indices, failed compilations
and other output types. Zero is valid. The bound counts bytes below the
caller's stack pointer immediately before the call. It includes the
aligned frame, saved registers, transient stack space and the x86-64
return address. Budget the caller's outgoing arguments separately.
See [the C fixture](../tests/typed_text.c) for a full example.

## Build a host

On x86-64 Linux, follow the [toolkit setup](../README.md#run-locally)
and run `scripts/build-library.sh`. Save this example as `target/sub.c`.
It produces a target object defining `float difference(float, float)`.

```c
#include "armature.h"
#include "typed.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    int64_t words[] = {
        ARM_TYPED_HEADER(1),
        ARM_F32, 2, ARM_F32, ARM_F32,
        1,                          // one block
        1, ARM_FSUB, 0, 1,          // one instruction, producing value 2
        ARM_RETURN, 2
    };
    coil_runtime *rt = coil_runtime_new();
    if (!rt) return 1;
    coil_handle h = armature_compile_typed_v1(
        "aarch64", "difference", words, sizeof words / sizeof words[0], 3);
    int status = 1;
    if (h) {
        int64_t n = armature_size_v1(h);
        if (n > 0) {
            void *object = malloc(n);
            if (object && armature_copy_v1(h, object, n) == n &&
                fwrite(object, 1, n, stdout) == (size_t)n) status = 0;
            free(object);
        } else {
            fprintf(stderr, "%s\n", armature_error_v1(h));
        }
        coil_handle_release(h);
    }
    coil_runtime_free(rt);
    return status;
}
```

```sh
cc -std=c11 -Itarget -Iinterface target/sub.c -Ltarget -larmature \
    -Wl,-rpath,'$ORIGIN' -o target/sub
target/sub >target/sub.o
readelf -hWs target/sub.o
```

The first argument selects the [target and ABI](#compile-a-typed-image).
The second is a comma-separated UTF-8 string of distinct nonempty symbols
in definition order followed by any imports and then any [table names](#read-only-word-tables-134).
Supply a readable, aligned array of host `int64_t`
and its length **in words**. The host must keep the array stable until
the synchronous call returns. Armature reads it directly. No pointer
survives the call. Use trusted compiler inputs. The word layout is a
host interface. It uses host byte order even during cross-compilation.

Flag bit 0 requests the optional optimization pipeline. Bit 1 requests
unwind tables. Bit 2 permits the [memory extension](#scalar-memory-16).
All other bits are reserved. See [handles and errors](#handles-and-errors)
for result ownership. On a malformed
group the result contains a diagnostic and no partial object.
The word position counts the words consumed when the error was detected.
Control-flow checks run after reading all blocks, so use the reported
source block and destination argument to locate a failing edge.

### Handles and errors

`scripts/build-library.sh` produces `target/libarmature.so` and the
generated `target/armature.h`. String arguments are NUL-terminated UTF-8.
Every entry point in this guide follows these rules.

- A zero handle indicates an embedding failure. Inspect `coil_last_error()`
  and `coil_runtime_panicked(rt)`. Stop using a panicked runtime.
- An ordinary compilation error returns a live handle with size zero
  and a diagnostic. Copy the diagnostic before the next string result
  on the thread. Ordinary errors leave the runtime usable.
- A successful result has positive size. Copying returns that size or
  zero for a null or short buffer. A failed copy writes nothing and
  can be retried. The destination must be writable for at least the
  requested object size.
- Release every nonzero handle exactly once, including error results.
  Multiple handles can coexist. Each keeps its own result alive.

## Encode a group

All tags are defined in [typed.h](../interface/typed.h). Every integer,
count, tag and value ID occupies one word. Concatenate these records
without padding. The base format below describes groups without imports.

1. `ARM_TYPED_HEADER(n)` expands to the magic number `0x41524d54`,
   major 1, minor 0, required feature mask 0, runtime ID 0 and positive
   function count `n`. For the [scalar extension](#scalar-extension-11),
   `ARM_SCALAR_HEADER(n)` sets minor 1 and mask `ARM_FEATURE_SCALARS`
   (value 1). A newer minor is accepted with the same record grammar.
   Unknown required bits, a different major or another runtime ID fail
   before code generation.
2. Write all `n` signatures first. Each contains the result type, parameter
   count and parameter types. Use `ARM_BOOL`, `ARM_I32`, `ARM_I64`,
   `ARM_F32` or `ARM_F64`. Calls use the target's scalar C convention.
3. Write all `n` bodies in the same order. Each starts with a positive
   block count. The first block inherits its parameters from the signature.
   Each later block starts with its parameter count and types.
4. For every block write its instruction count, instructions and one
   terminator. Value IDs start at zero **in each block**. Parameters come
   first, then each instruction produces the next ID. Operands must
   already exist. Pass values explicitly across edges. Function and
   block indices also start at zero. Parameter and argument lists allow
   up to 256 entries.

Each instruction starts with the tag in the first column.

| Tag | Following words | Result |
| --- | --- | --- |
| `ARM_CONST` | type, bits | Raw bit pattern, low 32 bits for I32 or F32. Bool requires 0 or 1. |
| `ARM_CALL` | function index, argument count, IDs | Declared result. Arguments match the declared types exactly. Forward calls are allowed. |
| `ARM_PROMOTE` | F32 ID | F64 |
| `ARM_DEMOTE` | F64 ID | F32 rounded at this operation |
| `ARM_FADD`, `ARM_FSUB`, `ARM_FMUL`, `ARM_FDIV` | two equal-width float IDs | Same float width |
| `ARM_FEQ`, `ARM_FLT` | two equal-width float IDs | Bool |
| `ARM_ADD`, `ARM_SUB`, `ARM_MUL` | two equal-width integer IDs | Same integer width, wrapping |
| `ARM_EQ`, `ARM_SLT` | two equal-width integer IDs | I32 zero or one. Equality also accepts two Bool IDs. |

An edge contains the target block index, argument count and argument
IDs in destination parameter order. Edges transfer all arguments
simultaneously. Use one of these terminators.

| Tag | Following words |
| --- | --- |
| `ARM_RETURN` | ID matching the result |
| `ARM_JUMP` | edge |
| `ARM_BRANCH` | Bool or I32 condition ID, true edge, false edge |
| `ARM_TRAP` | I64 reason ID, I64 site ID |
| [`ARM_SWITCH`, `ARM_SWITCH_U`](#integer-switches-121) | Selector ID, case count, fallback edge, then a key and edge per case |

A trap terminates execution at a native trap instruction. There is no
recoverable exception or language panic handler. Emit explicit guards
before wrapping arithmetic if the source language requires checked
operations. Calls may trap and cannot be discarded as pure expressions.
Use a [reporting callback](#report-a-trap-to-the-host) to record a
failure before execution stops.

## Scalar extension (1.1)

Use `ARM_SCALAR_HEADER(n)` to enable the following tags in addition
to the base instructions. The feature bit belongs in the **input
header**. The optimization and unwind flags are separate arguments.
Every unary instruction takes one earlier value ID. Every binary
instruction takes two earlier IDs of the same type. Integer means
I32 or I64, and float means F32 or F64. Signedness is per operation.

| Binary tags | Operands | Result |
| --- | --- | --- |
| `ARM_AND`, `ARM_OR`, `ARM_XOR` | Integer or Bool | Bitwise result of the same type. Both operands have already been evaluated. |
| `ARM_NE` | Integer or Bool | I32 zero or one |
| `ARM_ULT`, `ARM_ULE`, `ARM_UGT`, `ARM_UGE` | Integer | Unsigned relation as I32 zero or one |
| `ARM_SLE`, `ARM_SGT`, `ARM_SGE` | Integer | Signed relation as I32 zero or one. Signed less-than uses the base `ARM_SLT`. |
| `ARM_SHL`, `ARM_ASHR`, `ARM_LSHR` | Integer | Left, sign-filling right or zero-filling right shift |
| `ARM_ROTL`, `ARM_ROTR` | Integer | Left or right rotation |
| `ARM_SDIV`, `ARM_SREM`, `ARM_UDIV`, `ARM_UREM` | Integer | Signed or unsigned quotient or remainder |
| `ARM_SMUL_HIGH`, `ARM_UMUL_HIGH` | Integer | High half of the full signed or unsigned product |
| `ARM_FNE`, `ARM_FLE`, `ARM_FGT`, `ARM_FGE` | Float | Bool. If either operand is NaN, only `ARM_FNE` is true. |
| `ARM_FORD`, `ARM_FUNO` | Float | Bool indicating neither operand is NaN or at least one is NaN, respectively |

Shifts, rotations, division, remainder and high products preserve width.
Counts wrap modulo the bit width. Division truncates toward zero.
For a zero divisor the quotient is all ones and the remainder is the
dividend. Signed minimum divided by −1 yields signed minimum and a zero
remainder. Branch to an explicit trap for languages that require one.

| Unary tags | Operand | Result |
| --- | --- | --- |
| `ARM_BSWAP`, `ARM_CLZ`, `ARM_CTZ`, `ARM_POPCNT` | Integer | Same width. Reverse bytes, count leading zeros, trailing zeros or set bits. Both zero counts return the width for input zero. |
| `ARM_NOT` | Bool | Logical negation |
| `ARM_TO_BOOL` | Integer | Bool, true for nonzero |
| `ARM_BOOL_I32` | Bool | I32 zero or one |
| `ARM_TRUNC` | I64 | Low 32 bits as I32 |
| `ARM_SEXT`, `ARM_ZEXT` | I32 | Sign or zero extension to I64 |
| `ARM_FNEG`, `ARM_FABS`, `ARM_SQRT` | Float | Negation, absolute value or square root at input precision |
| `ARM_BITCAST` | Integer or float | Reinterpret I32 ↔ F32 or I64 ↔ F64, preserving every bit |
| `ARM_SI_F32`, `ARM_UI_F32`, `ARM_SI_F64`, `ARM_UI_F64` | Integer | Convert signed or unsigned input to the named precision |
| `ARM_SAT_I32`, `ARM_SAT_U32`, `ARM_SAT_I64`, `ARM_SAT_U64` | Float | Truncate toward zero, clamp to the indicated signed or unsigned range and return I32 or I64 bits. NaN gives zero. |

For example, to return a Bool indicating whether two unsigned 64-bit
values would overflow on multiplication, use the following array in
place of the subtraction example's input. Declare the generated function
as `_Bool overflows(unsigned long long, unsigned long long)` in C and
pass `"overflows"` as the symbol string.

```c
int64_t words[] = {
    ARM_SCALAR_HEADER(1),
    ARM_BOOL, 2, ARM_I64, ARM_I64,
    1, 2,
    ARM_UMUL_HIGH, 0, 1,  // value 2
    ARM_TO_BOOL, 2,       // value 3
    ARM_RETURN, 3
};
```

## Scalar selection (1.26)

Use `ARM_SELECT_HEADER(definitions)` for a group with scalar operations
and selections. For a custom header set minor version 26 or later and
include `ARM_FEATURE_SELECT` (33554432) alongside any other required bits.
The instruction has four words, `ARM_SELECT, condition, yes, no`. Each
operand is a previously defined value ID in the current block.

For example, pass the symbol `"pick"` and the following input to produce
`float pick(unsigned condition, float a, float b)`.

```c
int64_t words[] = {
    ARM_SELECT_HEADER(1),
    ARM_F32, 3, ARM_I32, ARM_F32, ARM_F32,
    1, 1,
    ARM_SELECT, 0, 1, 2,
    ARM_RETURN, 3
};
```

A nonzero I32 or true Bool selects the first arm. The two arms must
have the same type. Bool, I32, I64, F32 and F64 are accepted, plus
I128 with `ARM_FEATURE_I128`. Selection preserves the chosen bits,
including signed zeros and NaN payloads. Use a branch for managed
handles, or when only one of the two computations should execute.
Calls and checked operations that produce either input run before
the selection. The record itself makes no promise about branch timing.

## C imports and callbacks (1.2)

Use `ARM_FFI_HEADER(definitions, imports)` for fixed-arity C calls. It
writes version 1.2 with both `ARM_FEATURE_SCALARS` and `ARM_FEATURE_FFI`
enabled. The FFI bit (mask 2) adds an import count immediately after
the definition count. A producer that only needs the FFI bit can set
the feature mask to 2. At least one definition is required. Zero
imports are allowed.

Supply one symbol list and one signature table. Put the definitions
first, then the imports, in the same order in both. Write bodies **only
for the definitions**. The first import's index is the definition count.
Names must be unique across both groups. Use the C name on macOS and
the linker name on Windows and Linux.

| Tag | Encoding and meaning |
| --- | --- |
| `ARM_CALL` | Function index, argument count, argument IDs. An imported index emits a call that the target linker resolves. |
| `ARM_INDIRECT` | I64 pointer ID, signature index, argument count, argument IDs. Call the runtime pointer using the selected definition or import's signature. Referencing only its signature creates no linker dependency. |
| `ARM_VOID` | Signature result only. A call returning void still occupies one value ID. It denotes I64 zero. Ignoring the ID preserves the call and its effects. |
| `ARM_RETURN_VOID` | Terminator with no operands. Use this instead of `ARM_RETURN` in a void definition. |

To generate `double twice(double x)` that calls a C helper
`double adjust(double)` twice, use this group with the host above.

```c
const char *symbols = "twice,adjust";
int64_t words[] = {
    ARM_FFI_HEADER(1, 1),
    ARM_F64, 1, ARM_F64,  // definition 0
    ARM_F64, 1, ARM_F64,  // import 1
    1, 2,
    ARM_CALL, 1, 1, 0,
    ARM_CALL, 1, 1, 1,
    ARM_RETURN, 2
};
```

Pass `symbols` as the second argument to the compile function. Link the
object with a definition of `adjust` for the **destination** platform.
To call a callback instead, change the definition signature to
`ARM_F64, 2, ARM_I64, ARM_F64` and use
`ARM_INDIRECT, 0, 1, 1, 1` followed by `ARM_INDIRECT, 0, 1, 1, 2` and
`ARM_RETURN, 3`. Its C signature is now
`double twice(double (*adjust)(double), double x)`. Pass the function
pointer when running the generated code. Embedding a host function
address in a cross-compiled object is unsafe.

The reader checks argument counts and types against the declared
signature. It cannot verify the actual linked implementation or the
address supplied at runtime. Follow the [C ABI contract](calls.md#abi-contract).
For declarations ending in `...`, use [variadic calls](#variadic-c-calls-127).
See
[handle cleanup on unwind](#handle-cleanup-on-unwind-122) before allowing exceptions to escape.
Source rows can target definition entries, direct calls (including
imports), indirect calls and traps. Use the caller's definition index
for a callback site, even when its signature comes from an import.

### Report a trap to the host

The [checked division example](../examples/checked_division.h) uses the
1.2 FFI extension to generate this C interface on the destination target.

```c
#include <stdint.h>
typedef void (*Reporter)(uint64_t *context, uint64_t reason, uint64_t site);
extern uint64_t checked_divide(uint64_t numerator, uint64_t denominator,
                               Reporter report, uint64_t *context, uint64_t site);
```

Include `examples/checked_division.h` in the [host](#build-a-host)
with `-I.` from the repository root. Remove the local `words` array
and replace the compile call with the following.

```c
    coil_handle h = armature_compile_typed_debug_v1(
        "aarch64", division_symbols, division, sizeof division / sizeof division[0],
        3, "0\t55\t14\t3\tdivision.coil\n"
           "0\t62\t15\t3\tdivision.coil\n");
```

At execution time supply a valid callback, a live context pointer and
an index into your own source table. On a nonzero denominator the function
returns the unsigned quotient without calling the reporter. On zero it
calls `report(context, 7, site)`. The example assigns reason 7 to division
by zero. Armature reserves no reason codes. Write any diagnostic before
returning from the callback. A native trap follows immediately after
the call sequence, so buffered output may be lost. Do not unwind through
the callback or try to resume execution.

The source map describes the callback instruction at word 55 and
the trap at word 62 independently. The runtime site argument can vary
between calls even when the generated code and source map stay fixed.
The [Linux test](../tests/typed_division_run.c) writes all three values
to a pipe and checks that a returning reporter still leads to a trap.
Run `scripts/check-typed.sh --cross` after building the library to test
x86-64, AArch64 and RV64 with Clang, LLD and QEMU user mode.

## Variadic C calls (1.27)

Use `ARM_VARIADIC_HEADER(definitions, imports)` when calling a C
function declared with `...`, even if that call has no unnamed arguments.
Custom headers require minor 27 or later, `ARM_FEATURE_VARIADIC`
(67108864) and `ARM_FEATURE_FFI`. The import signature lists **only the
fixed parameters** and the result, in the usual result-first order.

The instruction is `ARM_VARIADIC, pointer, import, count, ids...`.

- Set `pointer` to `-1` for a named call or to an I64 value ID for an
  indirect call. The indirect form uses the signature without creating
  a linker reference to the import.
- `import` is the absolute index after the definitions. Definitions cannot
  serve as variadic signatures.
- `count` includes all arguments, both fixed and unnamed, up to 256.
  The fixed prefix must match exactly. The remaining IDs determine the
  promoted tail. Multiple calls can use different tails with one import.
  A named import cannot also be called with `ARM_CALL` or as a check reporter.

For example, this wrapper calls `snprintf(dst, size, format, n, x)`.
Use a matching format string such as `"%d %.2f"` on the destination.

```c
const char *symbols = "format_pair,snprintf";
int64_t words[] = {
    ARM_VARIADIC_HEADER(1, 1),
    ARM_I32, 5, ARM_I64, ARM_I64, ARM_I64, ARM_I32, ARM_F64,
    ARM_I32, 3, ARM_I64, ARM_I64, ARM_I64,
    1, 1,
    ARM_VARIADIC, -1, 1, 5, 0, 1, 2, 3, 4,
    ARM_RETURN, 5
};
```

For a callback, append an I64 parameter to the wrapper, increase its
arity to six, and use `ARM_VARIADIC, 5, 1, 5, 0, 1, 2, 3, 4` followed by
`ARM_RETURN, 6`. Supply the function pointer at run time.

Use `ARM_PROMOTE` for unnamed F32 and `ARM_BOOL_I32` for unnamed Bool.
Extend narrow integers to I32 with the appropriate signedness. Only I32,
I64 and F64 are accepted in the tail. Fixed parameters and results also
accept Bool and F32. Void results follow the ordinary call rule. There is
no aggregate, vector, I128 or `va_arg` support in this record. To keep handles live during a call, use
[version 1.31](#variadic-calls-with-live-owners-131).

The [target C ABI](calls.md#variadic-c-calls) determines placement.
Linux and macOS x86-64 set AL to the vector register count. Windows x64
duplicates FP arguments in the first four positions into integer registers.
Linux AArch64 uses normal scalar placement. Apple Silicon puts the tail
in eight-byte stack slots. Linux RV64 LP64D passes unnamed doubles through
integer registers or stack slots. The producer remains responsible for
the linked declaration, format string and pointer validity.

## Variadic calls with live owners (1.31)

Use `ARM_MANAGED_VARIADIC_HEADER(definitions, imports)` to combine
`ARM_FEATURE_HANDLES` and `ARM_FEATURE_VARIADIC` in a group. Custom
headers require minor 31 or later and the scalar and FFI bits.
There are no extra header words. Older readers reject this combination.

Read the scalar you want through an ordinary borrowing hook first.
For example, `log_size` takes an owned object and an I32 tag. It calls
`size_of_object` to obtain an I64, calls `log_number(int tag, ...)` with
that I64, releases the object and returns the logger's I32 result.

```c
const char *symbols = "log_size,size_of_object,log_number,drop_object";
int64_t words[] = {
    ARM_MANAGED_VARIADIC_HEADER(1, 3),
    ARM_I32, 2, ARM_OWNER, ARM_I32,
    ARM_I64, 1, ARM_BORROW,
    ARM_I32, 1, ARM_I32,
    ARM_VOID, 1, ARM_OWNER,
    1, 3,
    ARM_CALL, 1, 1, 0,
    ARM_VARIADIC, -1, 2, 2, 1, 2,
    ARM_CALL, 3, 1, 0,
    ARM_RETURN, 3
};
```

A variadic call never acquires, borrows or consumes a handle. Its
function pointer, fixed arguments, unnamed arguments and result must
follow the [scalar variadic rules](#variadic-c-calls-127). An opaque
handle is invalid in all these positions even when its representation
fits in an I64. Use `ARM_CALL` or `ARM_INDIRECT` for a handle transfer.

For throwing hooks, add [unwind cleanup](#handle-cleanup-on-unwind-122)
and enable unwind tables. Both named and indirect variadic calls release
live owners on exceptional exit. The [throwing example](../tests/typed_vararg_unwind.c)
shows the extended header. Run `scripts/check-typed-varargs.sh --cross`
and `scripts/check-typed-vararg-unwind.sh --cross` after building the library.

## Two-field results (1.3)

Use `ARM_PAIR_HEADER(definitions, imports)` to enable the scalar, FFI
and pair extensions. The pair bit (mask 4) requires minor version 3 or
later. It adds no header words. As in 1.2, only the FFI bit controls
whether an import count follows the definition count.

`ARM_PAIR(first, second)` encodes three words (7 followed by two type
tags). Each field must be `ARM_I64` or `ARM_F64`. The type represents a
naturally aligned C struct of 16 bytes with fields at offsets 0 and 8.
Field order matters. Use the type as a definition or import result, or
as **one** parameter of a non-entry block. It occupies one value ID.

| Instruction | Following words | Result |
| --- | --- | --- |
| `ARM_MAKE_PAIR` | First field ID, second field ID | Pair with those field types in declaration order |
| `ARM_FIELD` | Pair ID, literal index 0 or 1 | Selected field with its original type |

For example, replace the subtraction host's input with this array
and pass `"make_item"` as the symbol name.

```c
int64_t words[] = {
    ARM_PAIR_HEADER(1, 0),
    ARM_PAIR(ARM_I64, ARM_F64), 2, ARM_I64, ARM_F64,
    1, 1, ARM_MAKE_PAIR, 0, 1, ARM_RETURN, 2
};
```

Link the object with a C caller using the following declaration.

```c
#include <stdint.h>
struct item { uint64_t tag; double weight; };
extern struct item make_item(uint64_t tag, double weight);
```

The target selects the result registers or hidden destination. On
Windows x64 the target adds the destination pointer. Keep it out of the
input signature and call arguments. Direct and indirect calls produce
the same logical pair. Pass its ID across an edge to a matching pair
parameter, extract either field, or return it directly. Keep separate
scalar IDs when no pair is needed.

## By-value pair arguments (1.4)

Use `ARM_PAIR_ARGS_HEADER(definitions, imports)` to allow the same
two-field structs in fixed C parameter lists. This header enables
all four extensions. The new bit `ARM_FEATURE_PAIR_ARGS` (mask 8)
requires `ARM_FEATURE_PAIRS` (mask 4) and minor version 4 or later.
The FFI bit still controls the presence of the import count.

Each pair counts as **one argument** in the signature and the call.
Use one ID for the entire struct, including when a callback takes it
by value. For example, to export `double weight(struct item value)`
using the C declaration of `struct item` above, pass `"weight"` as the
symbol and supply these words.

```c
int64_t words[] = {
    ARM_PAIR_ARGS_HEADER(1, 0),
    ARM_F64, 1, ARM_PAIR(ARM_I64, ARM_F64),
    1, 1, ARM_FIELD, 0, 1, ARM_RETURN, 1
};
```

For a call with that signature at function index 2 and a pair at value
ID 5, write `ARM_CALL, 2, 1, 5`. For a callback at ID 3 with the same
signature, write `ARM_INDIRECT, 3, 2, 1, 5`. Each produces a single F64.
Use the same signature in every object, including the field order.
Passing two scalar arguments instead can change register and stack
placement.

The target plans the entire signature, including scalar arguments
after a pair. It handles register exhaustion, stack placement, and
the private aligned copies required by Windows x64. Keep padding,
copies and hidden pointers out of the input. The limit of 256 ABI
slots applies **after** expansion and padding, so a group may fit on
one target and exceed the limit on another. Loop edges to block zero
pass the original logical values.

Both pair extensions support naturally aligned I64 and F64 fields.
Nested records, packed fields, managed references and arbitrary layouts
are outside this profile.

## Compact F32 pairs (1.5)

Use `ARM_F32_PAIR_HEADER(definitions, imports)` for naturally aligned
eight-byte C structs with two fields at offsets 0 and 4. It enables all
five extensions. The new bit `ARM_FEATURE_F32_PAIRS` (mask 16) requires
minor version 5 or later and `ARM_FEATURE_PAIRS`. By-value parameters
also require `ARM_FEATURE_PAIR_ARGS`. No new words or opcodes are needed.

| C fields in declaration order | Descriptor |
| --- | --- |
| `float x, y;` | `ARM_PAIR(ARM_F32, ARM_F32)` |
| `uint32_t tag; float value;` | `ARM_PAIR(ARM_I32, ARM_F32)` |
| `float value; uint32_t tag;` | `ARM_PAIR(ARM_F32, ARM_I32)` |

Signed and unsigned tags share the I32 representation. Use
`ARM_MAKE_PAIR` with two IDs in declaration order and `ARM_FIELD`
with a literal index. Both preserve the original bits. Arithmetic on
an extracted float stays at F32 precision unless explicitly promoted.
Keep the same descriptor on both sides of each call and edge.
Two I32 fields or a combination of 32-bit and 64-bit fields are
unsupported by this extension.

For example, replace the subtraction host's input with these words
and export `sample_value` for the C declaration below.

```c
struct sample { uint32_t tag; float value; };
extern float sample_value(struct sample);

int64_t words[] = {
    ARM_F32_PAIR_HEADER(1, 0),
    ARM_F32, 1, ARM_PAIR(ARM_I32, ARM_F32),
    1, 1, ARM_FIELD, 0, 1, ARM_RETURN, 1
};
```

The same logical type works across targets. Windows x64 passes an
eight-byte struct in a single integer slot. RV64 LP64D can split a tag
and value across an integer register and a floating-point register.
If either bank is full, it passes the packed word using the integer
calling convention. Leave these choices to the signature planner.

## Scalar memory (1.6)

Use `ARM_MEMORY_HEADER(defs, imports)` and pass `ARM_ALLOW_MEMORY`
(value 4) in the flags argument of either typed compile function. The
header selects all extensions through 1.6. For a minimal producer,
minor 6 with just `ARM_FEATURE_MEMORY` (value 32) uses the base grammar
without an import count. The reader rejects memory instructions without
the feature. It also rejects groups declaring the feature without the
host flag, even if the group never executes a memory instruction.

For example, to emit `float add_to(float *p, float delta)`, replace
the array and compile call in [Build a host](#build-a-host) with the
following. The function updates the caller's float and returns the
new value. Both the load and addition use single precision.

```c
    int64_t words[] = {
        ARM_MEMORY_HEADER(1, 0),
        ARM_F32, 2, ARM_I64, ARM_F32,
        1, 3,
        ARM_LOAD, ARM_F32, 0, 0,  // ID 2 reads *p
        ARM_FADD, 2, 1,           // ID 3 adds delta
        ARM_STORE, 0, 0, 3,       // ID 4 stores and yields the sum
        ARM_RETURN, 4
    };
    coil_runtime *rt = coil_runtime_new();
    if (!rt) return 1;
    coil_handle h = armature_compile_typed_v1(
        "aarch64", "add_to", words, sizeof words / sizeof words[0],
        ARM_ALLOW_MEMORY | 3);
```

All loads take **result type, address ID, byte offset**. All stores
take **address ID, byte offset, value ID**. The address is an I64 in
the generated program. The offset is a signed 32-bit literal encoded
in one word. Use I64 addition for dynamic offsets.

| Tag | Access |
| --- | --- |
| `ARM_LOAD`, `ARM_STORE` | Bool (one byte), I32 or F32 (four bytes), I64 or F64 (eight bytes), I128 (16 bytes with `ARM_FEATURE_I128`) or a [vector value](#vector-values-119) (16 bytes) |
| `ARM_LOAD_S8`, `ARM_LOAD_S16` | Sign-extend a byte or halfword to I32 or I64 |
| `ARM_LOAD_U8`, `ARM_LOAD_U16` | Zero-extend a byte or halfword to I32 or I64 |
| `ARM_STORE8`, `ARM_STORE16` | Write the low byte or halfword of an I32 or I64 |

Stores yield the original, full-width value. A Bool load treats every
nonzero byte as true. A Bool store writes 0 or 1. Access pair fields
individually using the layout of the destination data. A pair's calling
convention does not specify the layout of a user buffer.

Use only trusted producers. The flag controls these instructions and
does not sandbox generated code or calls. The caller must supply live,
naturally aligned, accessible storage. Armature inserts no null or
bounds checks. These accesses have no ownership, atomic or volatile
semantics. See the [memory contract](memory.md#access-rules) for
aliasing and unused loads.

## Read-only word tables (1.34)

Use `ARM_TABLE_HEADER(defs, tables)` and pass `ARM_ALLOW_MEMORY` to
embed lookup tables in an object or a JIT image. Both support cached
compilation. Closed text, bounded groups and independent leaves reject
this extension.

For example, compile this group with the symbol list
`"read_scale,demo_scales"`. The function `double read_scale(void)`
loads the second word as an F64 and returns 1.5.

```c
int64_t words[] = {
    ARM_TABLE_HEADER(1, 1),
    2, INT64_C(0x3ff0000000000000), INT64_C(0x3ff8000000000000),
    ARM_F64, 0,
    1, 2,
    ARM_TABLE, 0,           // ID 0 is the address of demo_scales
    ARM_LOAD, ARM_F64, 0, 8,
    ARM_RETURN, 1
};
```

The macro selects scalar operations, memory and tables without imports.
For a custom header use minor 34 or later and include
`ARM_FEATURE_TABLES` (4294967296) and `ARM_FEATURE_MEMORY` (32).
Write the positive table count after the definition count and any FFI
import count. For each table write a positive word count followed by
that many raw 64-bit words. Continue with the cleanup release index if
enabled, then the function signatures and bodies.

Append one distinct linker symbol per table to the symbol list after all
definitions and imports. Choose names unique across linked objects.
Tables have no signatures and do not change function indices.
`ARM_TABLE` takes a zero-based table index and returns its base address as
an I64. Each table starts on an eight-byte boundary and stores words in
little-endian order on all supported targets.

Use only trusted producers. Never write through a table address or use it
after unloading its image. The producer must ensure each load stays within
the table. For a dynamic word index, [check the index](#bounds-checks-113)
against the word count before multiplying it by eight and adding the base.

## Local stack storage (1.7)

Use `ARM_SLOT_HEADER(defs, imports)` and pass `ARM_ALLOW_MEMORY` in
the host flags. The header includes all extensions through 1.7.
A minimal producer can set minor 7 and combine `ARM_FEATURE_SLOTS`
(value 64) with `ARM_FEATURE_MEMORY` (value 32). Add the FFI feature
and import count if using callbacks.

`ARM_SLOT, bytes, alignment` produces an I64 address. Both operands are
literals. Supply a positive byte count and an alignment of 8 or 16 bytes.
Use [scalar loads and stores](#scalar-memory-16) with byte offsets to
access fields. Initialize each field before reading it and stay within
the requested size. The reader checks the declaration. It cannot verify
the lifetime or bounds of arbitrary pointer uses.

For example, the following group defines
`float update(float x, void (*edit)(float *))`. The callback can update
the local float in place. Replace the array and compile call in
[Build a host](#build-a-host) with this code. The name `edit_type`
supplies a prototype and introduces no link dependency.

```c
    int64_t words[] = {
        ARM_SLOT_HEADER(1, 1),
        ARM_F32, 2, ARM_F32, ARM_I64,
        ARM_VOID, 1, ARM_I64,
        1, 4,
        ARM_SLOT, 4, 8,           // ID 2 points to local storage
        ARM_STORE, 2, 0, 0,       // initialize *p with x
        ARM_INDIRECT, 1, 1, 1, 2, // edit(p)
        ARM_LOAD, ARM_F32, 2, 0,  // ID 5 reads the updated float
        ARM_RETURN, 5
    };
    coil_runtime *rt = coil_runtime_new();
    if (!rt) return 1;
    coil_handle h = armature_compile_typed_v1(
        "aarch64", "update,edit_type", words, sizeof words / sizeof words[0],
        ARM_ALLOW_MEMORY | 3);
```

Each live slot has distinct storage for one invocation. Executing the
same instruction in a loop reuses its storage. Calls can borrow the
pointer synchronously. Never return it or let a callee retain it beyond
the invocation. The built-in targets allow up to 96 KiB for the
shared frame, including spills, alignment padding and other locals.
Use caller-owned buffers for larger objects. See the [stack layout](memory.md#local-stack-storage).

With optimization enabled, Armature can replace private fields with
scalar values, including across branches and loop backedges. This
requires consistent field types and offsets. Passing the address to a
callback, as above, keeps the object in memory. See [field promotion](typed.md#promoting-stack-fields-to-ssa)
for eligibility. Plan for the unoptimized frame when supporting both modes.

## Opaque handles (1.8)

Use `ARM_HANDLE_HEADER(defs, imports)` to check ownership of opaque
runtime values. The header selects minor 8 and the scalar, FFI and
handle extensions. For a custom header, `ARM_FEATURE_HANDLES` (mask 128)
requires `ARM_FEATURE_FFI`. No memory permission is needed to pass a
handle. The runtime ID stays zero because only the host knows the object
layout and lifetime operations.

Each handle uses one 64-bit integer argument or result on the supported
targets. A host may use a pointer or a 64-bit token. Agree on the
representation, runtime and concrete resource type at both ends. The
reader checks the following obligations before optimization.

| Declaration | Caller | Callee |
| --- | --- | --- |
| `ARM_OWNER` parameter | Give up one owner on entry | Transfer, return or release it exactly once on every path |
| `ARM_BORROW` parameter | Keep an owner live for the entire call | Use it during this call only. Retain explicitly to keep a new owner |
| `ARM_OWNER` result | Receive a new obligation | Transfer one live owner to the caller |

For example, define `Handle replace(Handle owned, Handle borrowed)`
to acquire the second handle before releasing the first. The caller
must provide independent lifetime guarantees for the two arguments.
Replace the array in [Build a host](#build-a-host) with the following
and pass `"replace,retain,release"` as the symbol list.

```c
    int64_t words[] = {
        ARM_HANDLE_HEADER(1, 2),
        ARM_OWNER, 2, ARM_OWNER, ARM_BORROW,
        ARM_OWNER, 1, ARM_BORROW,
        ARM_VOID, 1, ARM_OWNER,
        1, 2,
        ARM_CALL, 1, 1, 1, // retain(borrowed) produces owner 2
        ARM_CALL, 2, 1, 0, // release(owned) consumes owner 0
        ARM_RETURN, 2
    };
```

Link with `Handle retain(Handle)` and `void release(Handle)`. The host
implements these operations. Even when two owners carry identical bits,
each requires a separate transfer or release. A call may borrow the same
owner multiple times but cannot also consume it. An owned argument is
consumed unconditionally. For a fallible operation that preserves its
input on failure, borrow during the check and perform the transfer only
on the success edge, or use a [fallible import](#fallible-handle-calls-19)
to perform both steps in a single call. Release
all outstanding owners before a trap, including before a reporting call
that might never return.

Declare handle roles again on block parameters. Transfer each live owner
once on **each** outgoing edge, including backedges. A caller-backed
borrow can be omitted when dead or forwarded as a borrow. A branch may
move the same owner down both alternatives because only one executes.
Returning a borrow from a definition requires the
[local projections extension](#local-projections-130).
Forging a handle constant, using handles as raw memory addresses,
packing them into ordinary scalar pairs and passing them as raw I64 values
are rejected. Use [managed pairs](#managed-pair-transfers-124) to transfer
multiple owners in one C struct or [borrow fields](#borrowed-pair-parameters-132)
for a single call. Use a host function to inspect or update the object. Reacquire
any raw interior address after an operation that could invalidate it.
The reader cannot verify host implementations, raw pointer aliases,
uniqueness, foreign exceptions or cleanup inside imports.

The [producer](../tests/typed_host.c) and [test runtime](../tests/typed_handle_run.c)
implement vector updates with a runtime uniqueness check. A shared input
requires a private copy. Each append consumes its input and returns a
different handle. The loop releases the latest owner on success and on
an injected failure. See the [measured counts](design.md#opaque-handle-verification).

## Fallible handle calls (1.9)

Use `ARM_TRY_HEADER(defs, imports)` when a runtime operation returns
a new owner on success and the all-zero word on failure. The header
selects minor 9, scalar operations, FFI, handles and
`ARM_FEATURE_TRY_OWNER` (mask 256). A custom header must include the
handle and FFI bits. The host chooses how to report errors. No exception
mechanism or particular object layout is required.

In 1.9, declare an **import** with result `ARM_TRY_OWNER`. Both a direct call
and an indirect call using that prototype must be the last instruction
of their block. Follow the call with the terminator
`ARM_CHECK_OWNER, success_edge, failure_edge`. Each edge uses the usual
target, argument count and value IDs. The check tests the full 64-bit
result implicitly. There is no condition ID or extra instruction to count.

| Value | Success (nonzero) | Failure (zero) |
| --- | --- | --- |
| Call result | Pass once to an `ARM_OWNER` parameter | Unavailable |
| Each `ARM_ON_SUCCESS` input | Consumed by the callee | Pass once as an owner |
| Each `ARM_OWNER` input | Consumed by the callee | Consumed by the callee |
| Other live owners, including those lent to the call | Forward once | Forward once |

In 1.9, use `ARM_ON_SUCCESS` only for parameters of these imports. Pass a live
owner for each. The callee must leave each such owner valid on failure.
A successful update may return the same address. Always use the result
ID on success. A fallible constructor can have zero conditional inputs.

For example, define `Handle grow_or_keep(Handle original)` using an
import `Handle try_grow(Handle)`. Replace the array in [Build a host](#build-a-host)
and use the symbol list `"grow_or_keep,try_grow"`.

```c
    int64_t words[] = {
        ARM_TRY_HEADER(1, 1),
        ARM_OWNER, 1, ARM_OWNER,
        ARM_TRY_OWNER, 1, ARM_ON_SUCCESS,
        2, 1,
        ARM_CALL, 1, 1, 0,
        ARM_CHECK_OWNER,
            1, 1, 1, // success moves the result to block 1
            1, 1, 0, // failure moves the original to the same block
        1, ARM_OWNER, 0, ARM_RETURN, 0
    };
```

For separate cleanup, target different blocks. The
[producer](../tests/typed_host.c) loops over a fallible append, forwarding
the returned handle to the next iteration or releasing the surviving
input on failure. The [runtime fixture](../tests/typed_fallible_run.c)
also combines two conditional transfers with an unconditional one in a
callback. The verifier checks the declared transfers. It cannot verify
whether the host actually obeys the contract. For debug lines, record
the word of `ARM_CALL` or `ARM_INDIRECT` as usual.

## Failure returns (1.10)

Use `ARM_FAILURE_HEADER(defs, imports)` to define a fallible function
inside the generated group. This enables the 1.9 features plus
`ARM_FEATURE_FAILURE` (mask 512), which requires minor 10 or later and
`ARM_FEATURE_TRY_OWNER`. Calls use the same
[success and failure edges](#fallible-handle-calls-19) as imports.

Declare the result as `ARM_TRY_OWNER`. For each input choose whether
the callee always takes ownership (`ARM_OWNER`), borrows for the duration
of the call (`ARM_BORROW`) or takes ownership only on success
(`ARM_ON_SUCCESS`). Choose the exit according to the outcome.

- On success, use `ARM_RETURN, id` to return a live owner. The returned
  handle must be nonzero. An unchanged conditional input can itself be
  the result. Consume or release all other owners first.
- On failure, use `ARM_RETURN_FAILURE` with no operands. Release or
  transfer all ordinary owners first. Leave every conditional input
  live. The function returns zero and the caller keeps those inputs.

Preserve each conditional input's `ARM_ON_SUCCESS` role on edges, including
loop backedges. A call may borrow the input. If it consumes that input,
the enclosing function can no longer return failure. For a nested
fallible call, its failure edge preserves the original conditional role
and its success edge receives an ordinary owner. A new owner cannot
stand in for a consumed conditional input, even when the bits match.

For example, define `Handle accept(Handle value, _Bool ok)` to transfer
an existing nonzero handle on success or leave it with the caller on
failure. Replace the array in [Build a host](#build-a-host) with the
following and use `"accept"` as the symbol list.

```c
    int64_t words[] = {
        ARM_FAILURE_HEADER(1, 0),
        ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_BOOL,
        3,
        0, ARM_BRANCH, 1, 1, 1, 0, 2, 1, 0,
        1, ARM_ON_SUCCESS, 0, ARM_RETURN, 0,
        1, ARM_ON_SUCCESS, 0, ARM_RETURN_FAILURE
    };
```

The [nested example](../tests/typed_host.c) defines `typed_outer` and
`typed_stage`. The stage calls a fallible host operation and releases
two temporaries in reverse order on both paths. The caller returns the
replacement or the original as appropriate. The
[test runtime](../tests/typed_cleanup_run.c) checks release order for
both new and reused handle values.

These exits are ordinary C returns. They neither roll back writes nor
run implicit destructors. Emit cleanup calls in the required order.
Keep foreign exceptions inside the import unless you enable
[handle cleanup on unwind](#handle-cleanup-on-unwind-122).

## Checked arithmetic (1.11)

Use `ARM_CHECKED_HEADER(definitions, imports)` to enable scalar operations,
fixed C calls and `ARM_FEATURE_CHECKED` (mask 1024). The check bit alone
requires minor 11 or later. With this header each checked operation produces
one I64 value. For I32 and I128 use [version 1.18](#checked-integer-widths-118). Ordinary arithmetic keeps its existing behavior, even within
the same block.

To compile `int64_t checked_sum(int64_t, int64_t)`, replace the word array
in the [host example](#build-a-host) and change the name to `"checked_sum"`.

```c
    int64_t words[] = {
        ARM_CHECKED_HEADER(1, 0),
        ARM_I64, 2, ARM_I64, ARM_I64,
        1, 1, ARM_CHECKED, ARM_ADD, 0, 1, 77, -1,
        ARM_RETURN, 2
    };
```

The five words after `ARM_CHECKED` are the operation, two I64 operand IDs,
a literal site number and a reporter index. The example uses site 77
and traps directly (`-1`). Checks remain observable even for unused results.

| Operation | Failure and reason |
| --- | --- |
| `ARM_ADD`, `ARM_SUB`, `ARM_MUL` | Signed overflow (1) |
| `ARM_SDIV` | Minimum I64 divided by −1 (1) or zero divisor (2) |
| `ARM_SREM` | Zero divisor (2). Minimum I64 modulo −1 returns zero |
| `ARM_SHL`, `ARM_ASHR` | Count outside 0 through 63 (4). Left shift discards high bits |

For checked negation use `ARM_SUB` with a zero left operand. To report
a failure, import `int64_t report(int64_t reason, int64_t site)` and
supply its function index. In the example change the import count to
one, insert a second identical signature before the body, use names
`"checked_sum,report"` and replace `-1` with `1`. The generated code
calls the reporter on failure and traps if it returns. Use explicit
branches for local recovery or [return the failure to the caller](#returning-check-failures-128).
The reporter must use plain scalar roles.
Live owners require [cleanup on failed checks](#cleanup-on-failed-checks-125).

Emit the checked operation even when your producer knows an input is
small. The adapter uses [local integer ranges](design.md#local-integer-ranges)
before splitting blocks, including with flags 0. They follow chains of
checked and ordinary arithmetic within a block. For example, given
I64 parameter 0, these instructions return its low byte. The index is
always in range, so no trap or failure call is generated.

```c
int64_t words[] = {
    ARM_BOUNDS_HEADER(1, 0),
    ARM_I64, 1, ARM_I64,
    1, 4,
    ARM_CONST, ARM_I64, 255,
    ARM_AND, 0, 1,
    ARM_CONST, ARM_I64, 256,
    ARM_CHECKED, ARM_BOUNDS, 2, 3, 42, -1,
    ARM_RETURN, 4
};
```

Without source locations, consecutive checks using the same reporter
can share a failure block. The reporter still receives each check's own
reason and literal site. The debug entry point keeps separate machine
locations so the debugger can identify the failing expression. Supply
a source map when those instruction addresses matter.

## Returning check failures (1.28)

Use `ARM_GUARD_STATUS_HEADER(definitions, imports)` to let a caller
handle the first failed check. For a custom header use minor 28 or
later with `ARM_FEATURE_GUARD_STATUS` (134217728), `ARM_FEATURE_CHECKED`
and `ARM_FEATURE_PAIRS`. This extension cannot be combined with
`ARM_FEATURE_HANDLES`.

Set the reporter operand of `ARM_CHECKED` to `ARM_GUARD_STATUS` (−2).
The enclosing definition must return `ARM_PAIR(ARM_I64, ARM_I64)`.
On failure it immediately returns the literal site in the first field
and the nonzero reason in the second. No reporter or trap runs for that
check. Prior effects remain visible. On success the checked operation
produces its usual scalar value and execution continues. Construct
`(value, 0)` explicitly at each successful return.

For example, this wrapper implements
`struct status { int64_t value_or_site, reason; };` as its C result.
With inputs `INT64_MAX` and `1` it returns `{77, 1}`. With inputs `4`
and `5` it returns `{9, 0}`.

```c
int64_t words[] = {
    ARM_GUARD_STATUS_HEADER(1, 0),
    ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64,
    1, 3,
    ARM_CHECKED, ARM_ADD, 0, 1, 77, ARM_GUARD_STATUS,
    ARM_CONST, ARM_I64, 0,
    ARM_MAKE_PAIR, 2, 3,
    ARM_RETURN, 4
};
```

The [ordinary reason codes](#checked-arithmetic-111) apply, including
overflow (1), division or remainder by zero (2) and invalid shift counts
(4). Add the existing feature bits for [powers](#integer-powers-112),
[bounds](#bounds-checks-113) or [other integer widths](#checked-integer-widths-118).
A negative exponent returns reason 3, a product overflow reason 1 and
a failed bounds check reason 5. Site and reason always occupy I64 fields.

The mode is local to each check. A reporter index still calls the import
and `-1` still traps directly, even in a function with status returns.
A caller of a status-returning function must inspect the second field
before interpreting the first. The source map has no trap or call site
for a check that returns its failure directly.

## Propagating check failures (1.29)

Use `ARM_PROPAGATE_HEADER(definitions, imports)` for a chain of calls that
must return the first failure to the host. A custom header needs minor 29
or later, `ARM_FEATURE_PROPAGATE` (268435456) and the features required
for [guard status](#returning-check-failures-128), including
`ARM_FEATURE_GUARD_STATUS`. Handles are incompatible with this mode.

`ARM_PROPAGATE, low, reason` takes two I64 value IDs. If the reason is
zero, the instruction produces the low word. Otherwise the enclosing
function immediately returns both words unchanged, even when the
instruction's result is unused. The function must return an I64 pair.
Test the status before reading any additional output from the callee.

Here definition 1 calls definition 0. Both return `{77, 2}` on division
by zero. On success both return the quotient and a zero reason.

```c
int64_t words[] = {
    ARM_PROPAGATE_HEADER(2, 0),
    ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64,
    ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64,
    1, 3,
    ARM_CHECKED, ARM_SDIV, 0, 1, 77, ARM_GUARD_STATUS,
    ARM_CONST, ARM_I64, 0,
    ARM_MAKE_PAIR, 2, 3,
    ARM_RETURN, 4,
    1, 6,
    ARM_CALL, 0, 2, 0, 1,
    ARM_FIELD, 2, 0, ARM_FIELD, 2, 1,
    ARM_PROPAGATE, 3, 4,
    ARM_CONST, ARM_I64, 0,
    ARM_MAKE_PAIR, 5, 6,
    ARM_RETURN, 7
};
```

See [the status fixture](../tests/typed_status.c) for a caller that also
checks its own arithmetic after the call.

## Integer powers (1.12)

Use `ARM_POWER_HEADER(definitions, imports)` for signed I64 exponentiation.
It adds `ARM_FEATURE_POWER` (mask 2048) to the checked header. A minimal
producer needs minor 12 or later and both the power and checked bits.
Use `ARM_IPOW` only as the operation inside `ARM_CHECKED`. Its operands
are the base and exponent, followed by the same literal site and optional
reporter index as [other checks](#checked-arithmetic-111).

To emit `int64_t checked_power(int64_t base, int64_t exponent)`, use this
array in the [C host](#build-a-host) with symbol name `"checked_power"`.

```c
    int64_t words[] = {
        ARM_POWER_HEADER(1, 0),
        ARM_I64, 2, ARM_I64, ARM_I64,
        1, 1, ARM_CHECKED, ARM_IPOW, 0, 1, 42, -1,
        ARM_RETURN, 2
    };
```

A zero exponent returns one, including for a zero base. A negative
exponent traps with reason 3 for every base. Signed overflow traps with
reason 1. Both failures use the same site, here 42. For example,
`(-2) ** 63` succeeds and `2 ** 63` overflows. The loop needs no
external math library. It skips unnecessary squares, so raising the
minimum I64 to the first power succeeds.

The typed adapter uses [local ranges](design.md#local-integer-ranges)
even with flags 0. For example, `(x & 3) ** (y & 15)` needs no reporter
on I32 or I64 because the count is nonnegative and the largest possible
product is 14,348,907. A nonnegative count alone only removes the negative
exponent check. Conversely, for `(-1) ** y` the sign check remains even
though the products always fit. Input definitions still execute in order.

When the exponent is known to be zero or one, the typed path skips the
loop for all three integer widths. For I128 this requires a literal,
including a zero high word. Other fixed exponents up to eight use a
straight-line sequence of multiplies when the proof covers every product.
See the [C++ producer and runner](../tests/power_guards.cpp) and run
`scripts/check-power-guards.sh --cross` after building the shared library.

## Bounds checks (1.13)

Use `ARM_BOUNDS_HEADER(definitions, imports)` to check a zero-based
index against an exclusive length. The header includes scalar operations,
fixed C calls, checked arithmetic and `ARM_FEATURE_BOUNDS` (mask 4096).
For custom headers the bounds bit requires `ARM_FEATURE_CHECKED` and
minor 13 or later.

To emit `uint64_t checked_index(uint64_t index, uint64_t length)`,
use this array in the [C host](#build-a-host) with name `"checked_index"`.

```c
    int64_t words[] = {
        ARM_BOUNDS_HEADER(1, 0),
        ARM_I64, 2, ARM_I64, ARM_I64,
        1, 1, ARM_CHECKED, ARM_BOUNDS, 0, 1, 23, -1,
        ARM_RETURN, 2
    };
```

The check compares both I64 words as unsigned integers. It returns the
original index when `index < length`. Otherwise it traps with reason 5
and the supplied site, here 23. For a signed index and a nonnegative
signed length, this also rejects every negative index. Zero length always
fails. Use the same [reporter contract](#checked-arithmetic-111) as
other checks. The check remains observable when the result is unused.

A bounds check does not access memory. Use the result as an argument
to a reader or to calculate an address. The caller must guarantee that
the length is valid and the underlying storage stays live through the
access.

## Borrowed projections (1.14)

A runtime can expose a child handle without incrementing its reference
count. For example, a caller can inspect a field of an immutable object
while keeping the parent live. Use `ARM_PROJECTION_HEADER(defs, imports)`
or set `ARM_FEATURE_PROJECTIONS` (mask 8192) with `ARM_FEATURE_HANDLES`
and its dependencies. The minimum minor version is 14.

With the 1.14 header, only imports can declare an `ARM_BORROW` result. Their first argument
must be `ARM_BORROW` and every remaining argument must be a non-handle
value. Pass a borrowed function input or another projection as the first
argument. Passing a local owner is rejected because the function could
release it before the last use of the child. You can forward a child as
a borrow across branches and loop edges. To return it from a definition,
first acquire an owner.

For example, replace the array in the [C host](#build-a-host) and use
the symbol list `"get_child,child,keep"`. Provide two imports at link
time, `uint64_t child(uint64_t parent)` and `uint64_t keep(uint64_t h)`.
The first borrows the child and the second acquires one owner for the
caller of `get_child`.

```c
    int64_t words[] = {
        ARM_PROJECTION_HEADER(1, 2),
        ARM_OWNER, 1, ARM_BORROW,
        ARM_BORROW, 1, ARM_BORROW,
        ARM_OWNER, 1, ARM_BORROW,
        1, 2,
        ARM_CALL, 1, 1, 0,
        ARM_CALL, 2, 1, 1,
        ARM_RETURN, 2
    };
```

The host guarantees that every projected handle stays valid until the
enclosing generated function returns, including across callbacks and
operations on aliases. Keep the parent and child relationship stable or
pin the child for that duration. The verifier checks handle roles but
cannot enforce the runtime's lifetime guarantee. If the host cannot
provide it, use an owning import and explicit cleanup.

## Local projections (1.30)

Use `ARM_LOCAL_PROJECTION_HEADER(defs, imports)` when a generated helper
returns a view of its input, or when the source of a projection is a
locally owned handle. A custom header needs minor 30 or later,
`ARM_FEATURE_LOCAL_PROJECTIONS` (536870912), `ARM_FEATURE_PROJECTIONS`
and its dependencies. The feature adds no instructions or runtime calls.

A function returning `ARM_BORROW` must take `ARM_BORROW` first and
only non-handle arguments after it. The function can return that input
or a projection of it. This includes a view selected by a branch.
The caller determines the lifetime of the result.

| Source at the call site | Where the result can be used |
| --- | --- |
| Borrowed parameter or a view derived from it | In this function, including across block edges. A helper with the signature above may return it. |
| Owner, conditional owner or a view of either | As a borrow in the same block while the original owner is live. Nested projections have the same restriction. |

For example, use the symbol list `"view,take,child,retain,release"` in
the [C host](#build-a-host). The two generated functions use the same
one-word calling convention as the three imports.

```c
int64_t words[] = {
    ARM_LOCAL_PROJECTION_HEADER(2, 3),
    ARM_BORROW, 1, ARM_BORROW, // view(parent)
    ARM_OWNER,  1, ARM_OWNER,  // take(parent)
    ARM_BORROW, 1, ARM_BORROW, // child(parent)
    ARM_OWNER,  1, ARM_BORROW, // retain(value)
    ARM_VOID,   1, ARM_OWNER,  // release(value)
    1, 1,
    ARM_CALL, 2, 1, 0, ARM_RETURN, 1,
    1, 3,
    ARM_CALL, 0, 1, 0, // 1 borrows from owner 0
    ARM_CALL, 3, 1, 1, // 2 owns an independent reference
    ARM_CALL, 4, 1, 0, // release 0, ending the borrow
    ARM_RETURN, 2
};
```

To keep a local view across a jump, transfer the owner and project again
in the destination block, or retain the child first. A call cannot
consume an owner and borrow its view in either argument order. This also
applies to conditional transfers. Cleanup on a failed check or unwind
accounts for the original owner and any independently retained references.
A projection adds no release obligation.

The host must keep a projected handle valid while its source is live,
including across callbacks and mutations through aliases. For a borrowed
return, that guarantee continues after the helper returns. Use an owning
import when the runtime cannot preserve the relationship.

After `scripts/build-library.sh`, run `scripts/check-typed-projection.sh`
to test [a tree with distinct child handles](../tests/typed_projection.c).
Add `--cross` on x86-64 Linux to execute the AArch64 and both RV64 profiles
under QEMU. The script also produces macOS and Windows objects.

## Vector kernels (1.15)

Use `ARM_VECTOR_HEADER(defs, imports)` and pass `ARM_ALLOW_MEMORY` in the
compile flags. For a custom header set `ARM_FEATURE_VECTORS` (mask 16384)
and `ARM_FEATURE_MEMORY`. The same words work across targets. Armature
selects SSE2, NEON, RISC-V V on `riscv64+v`, or scalar instructions
according to the [target and operations](vectors.md).

For example, replace the word array in the [host](#build-a-host) with
this one, use the symbol `reverse4` and set flags to `3 | ARM_ALLOW_MEMORY`.
The emitted function has C signature
`uint32_t *reverse4(uint32_t *dst, const uint32_t *a, const uint32_t *b)`.
It adds four corresponding lanes with wraparound and reverses the sum.

```c
    int64_t words[] = {
        ARM_VECTOR_HEADER(1, 0),
        ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
        1, 1,                           // one block, one instruction
        ARM_VECTOR, ARM_I32X4, 3, 0, 1, 2,
        2,                              // two kernel steps
        ARM_ADD, 0, 1,                  // kernel value 2 = a + b
        ARM_PERMUTE, 2, 3, 2, 1, 0,     // kernel value 3 = reverse(2)
        3,                              // store kernel value 3
        ARM_RETURN, 3                   // return block value 3 (dst)
    };
```

Encode `ARM_VECTOR, shape, buffer_count, destination, sources…,
step_count, steps…, output`. The buffer count includes the destination
and 1 to 255 sources. Buffer IDs refer to I64 addresses in the enclosing
block. Opaque handles cannot serve as addresses. Each buffer must cover
16 bytes aligned for its lane type. Sources are read before any write,
including when buffers partially overlap. The instruction produces the
destination address. The caller handles bounds and tails.

Within the kernel, number sources from zero in order, then number steps
consecutively. Each binary step takes an opcode and two earlier kernel IDs.
Select any kernel ID for output, including an input for a simple copy.
Even unused steps must be valid.

| Shape | Step opcodes |
| --- | --- |
| `ARM_I8X16`, `ARM_I16X8`, `ARM_I32X4`, `ARM_I64X2` | `ARM_ADD`, `ARM_SUB`, `ARM_MUL`, `ARM_AND`, `ARM_OR`, `ARM_XOR`, `ARM_SHL`, `ARM_ASHR`, `ARM_LSHR` |
| `ARM_F32X4`, `ARM_F64X2` | `ARM_FADD`, `ARM_FSUB`, `ARM_FMUL`, `ARM_FDIV` |
| All | `ARM_PERMUTE, source, indices…` with one zero-based source lane index per output lane, repeats allowed |

Integer arithmetic wraps at lane width. Shift counts are reduced modulo
that width in each lane. See the [C execution tests](../tests/typed_vector_run.c)
for in-place and overlapping examples.

## 128-bit integers (1.16)

Use `ARM_I128_HEADER(defs, imports)` for the scalar, FFI and I128 features.
A custom header can request `ARM_FEATURE_I128` (mask 32768) independently.
Keep `ARM_FEATURE_SCALARS` for operations introduced in 1.1.

`ARM_I128` is one integer and occupies one value ID. Use it for block
parameters and, on Linux and macOS, for C `__int128` and
`unsigned __int128` arguments and results. Armature handles
[register and stack placement](calls.md#128-bit-integer-arguments) for
definitions, direct calls and callbacks. An `ARM_PAIR(ARM_I64, ARM_I64)`
describes a struct with a different ABI. Use separate signatures for
functions taking pair arguments and functions taking I128 arguments.
On Win64, keep I128 internal and expose scalar parameters and results.

For example, in the [host example](#build-a-host), replace the array
with the following words and use the symbol `mul_high_plus_one`.
The generated function takes two `uint64_t` arguments and returns the
high 64 bits of `(unsigned __int128)a * b + 1`. It works on all target profiles.

```c
    int64_t words[] = {
        ARM_I128_HEADER(1, 0),
        ARM_I64, 2, ARM_I64, ARM_I64,
        1, 6,
        ARM_ZEXT128, 0,          // 2
        ARM_ZEXT128, 1,          // 3
        ARM_MUL, 2, 3,           // 4
        ARM_CONST, ARM_I128, 1,  // 5
        ARM_ADD, 4, 5,           // 6
        ARM_WORD128, 6, 1,       // 7
        ARM_RETURN, 7
    };
```

| Instruction | Operands | Result |
| --- | --- | --- |
| `ARM_CONST` | `ARM_I128`, signed 64-bit literal | Sign-extended I128 |
| `ARM_WIDE_CONST` | Two 64-bit literal bit patterns, low word first | I128 |
| `ARM_JOIN128` | Two I64 IDs, low word first | I128 |
| `ARM_WORD128` | I128 ID, literal 0 or 1 | Low or high I64 |
| `ARM_SEXT128`, `ARM_ZEXT128` | I32 or I64 ID | Sign- or zero-extended I128 |
| `ARM_TRUNC`, `ARM_TO_BOOL` | I128 ID | Low I32 or nonzero test |

Use matching I128 operands for add, subtract, multiply, bitwise operations,
comparisons, shifts, rotations, division and remainder. Arithmetic wraps
modulo 2¹²⁸. Comparisons produce I32. Shift and rotation counts use the
low seven bits. The [division rules](typed.md#division-and-remainder)
include defined results for zero divisors and signed overflow.
Byte swap, leading and trailing zero counts and population count return
I128. `ARM_UMUL_HIGH` and `ARM_SMUL_HIGH` return bits 128 through 255
of the full product. Emit `ARM_MUL` immediately before either operation
on the same operands to share the [partial products](design.md#full-width-i128-multiplication).
With `ARM_FEATURE_SCALARS`, `ARM_SI_F32`, `ARM_UI_F32`, `ARM_SI_F64`
and `ARM_UI_F64` also accept I128. Select the destination precision
directly to [avoid double rounding](floating.md#converting-integers-to-floats).
Use [checked integer widths](#checked-integer-widths-118) to trap on overflow.

For 16-byte little-endian loads and stores, also set `ARM_FEATURE_MEMORY`
in header word 3 and pass `ARM_ALLOW_MEMORY` in the host flags. Addresses
remain I64. See the [scalar wrapper tests](../tests/typed_wide_run.c)
and [C callback tests](../tests/typed_wideabi_run.c).

## Wide saturation (1.17)

Use `ARM_SAT128_HEADER(defs, imports)` to add `ARM_FEATURE_SAT128`
(mask 65536) to the I128 header. A custom header must include
`ARM_FEATURE_I128` and use minor version 17 or later.
`ARM_SAT_I128` and `ARM_SAT_U128` take one F32 or F64 ID and return
a single I128 ID. They truncate toward zero and clamp to the signed
or unsigned range respectively. Infinities clamp to the corresponding
endpoint, NaNs become zero and unsigned conversions map negatives to zero.

For example, the following function takes a double and returns the
high word of the unsigned result. It needs no memory access permission.

```c
int64_t high_word[] = {
    ARM_SAT128_HEADER(1, 0),
    ARM_I64, 1, ARM_F64,
    1, 2,
    ARM_SAT_U128, 0,
    ARM_WORD128, 1, 1,
    ARM_RETURN, 2
};
```

## Checked integer widths (1.18)

Use `ARM_CHECKED_WIDTHS_HEADER(defs, imports)` for checked I32, I64 and
I128 operations in the same module. Each `ARM_CHECKED` takes two IDs
of the same integer width and produces a value of that width. The
[reason codes and reporter](#checked-arithmetic-111) stay the same.
The reporter always receives two I64 values, including the full site ID.

A custom header needs minor 18 or later, `ARM_FEATURE_CHECKED_WIDTHS`
(mask 131072) and `ARM_FEATURE_CHECKED`. Include `ARM_FEATURE_I128` for
I128. Older I64-only producers can continue using their existing header.
For [powers](#integer-powers-112) or [bounds](#bounds-checks-113), also
set `ARM_FEATURE_POWER` or `ARM_FEATURE_BOUNDS` in word 3.

| Rule | I32 | I64 | I128 |
| --- | --- | --- | --- |
| Signed minimum | −2³¹ | −2⁶³ | −2¹²⁷ |
| Signed maximum | 2³¹ − 1 | 2⁶³ − 1 | 2¹²⁷ − 1 |
| Valid shift counts | 0–31 | 0–63 | 0–127 |

Add, subtract, multiply and power trap on signed overflow. Dividing
the signed minimum by −1 traps, while the corresponding remainder is
zero. Shifts validate the entire count before accepting the result.
Bounds use an unsigned comparison at the operand width.

For example, this function accepts the two words of a signed I128 and
returns the high word of its checked square. A square outside the signed
range traps at site 77. The scalar signature also works on Win64.

```c
int64_t checked_square[] = {
    ARM_CHECKED_WIDTHS_HEADER(1, 0),
    ARM_I64, 2, ARM_I64, ARM_I64,
    1, 3,
    ARM_JOIN128, 0, 1,
    ARM_CHECKED, ARM_MUL, 2, 2, 77, -1,
    ARM_WORD128, 3, 1,
    ARM_RETURN, 4
};
```

See the [C boundary cases](../tests/typed_width_run.c) and
[reporter checks](../testing/typed_widths.py). Run
`scripts/check-typed.sh --cross` after building the shared library
to verify both successful results and the hardware traps on Linux.

## Source locations

Call `armature_compile_typed_debug_v1(target, names, words, count, flags, locations)`
with the same first five arguments and handle lifetime as the ordinary
entry point. Supply a UTF-8 string with one tab-separated row per site.
The fields are function index, word index, line, column and file path.
Lines and columns start at one. Use the zero-based function index and
`-1` for its entry. For a call or trap, save the **absolute zero-based
index in words** just before appending the `ARM_CALL`, `ARM_INDIRECT`,
`ARM_VARIADIC`, `ARM_CHECKED` or `ARM_TRAP` tag. Named and indirect
`ARM_VARIADIC` calls use the same key convention. A callback row points
to the call instruction after argument setup, including in a function
with unwind cleanup. The checked operation maps both the
reporter call and the native trap to this location.
Keep the runtime reason and site operands independent of this index.

For example, the [test producer](../tests/typed_host.c) puts a call in
function 3 at word 148 and a trap at word 153. A partial map is sufficient.

```c
const char *locations =
    "3\t-1\t18\t1\ttyped.coil\n"
    "3\t148\t19\t2\ttyped.coil\n"
    "3\t153\t20\t2\ttyped.coil\n";
```

The last row for a key wins. Unmatched sites, including instructions
removed by optimization, produce no row. At least one row must match.
A site at offset zero takes precedence over the entry. The target emits
DWARF lines on Linux and macOS or CodeView lines on Windows. Set flag
bit 1 (value 2) separately for unwind tables.

## Verify the producer

Run `scripts/check-typed.sh` after building the library. Add `--cross`
with Clang, LLD and QEMU user emulators to run the Linux AArch64 and RV64
objects as well. The [test producer](../tests/typed_host.c) encodes
forward calls, a precision-sensitive branch and join, a loop with
block parameters, and a guarded trap. The [C consumer](../tests/typed_run.c) checks that adding one
to 2²⁴ and subtracting 2²⁴ yields zero at F32 precision and one with
explicit promotion and final demotion.

To run the handle, slot, memory, vector and record tests on another host, set
`ARMATURE_TYPED_FIXTURES=target/typed-fixtures` when running
`scripts/check-typed.sh` on Linux. Copy that directory to the same
location in a checkout on the destination machine. Run
`scripts/run-typed-records.sh aarch64-macos target/typed-fixtures`
with Clang and Bash, substituting `x86_64-macos` or `x86_64-windows`
as appropriate. The script links and runs both unoptimized and
optimized objects with the host C compiler. On Windows, start Git Bash
from an x64 Visual Studio developer prompt so the managed-pair C++ test
can use `cl.exe` with its matching standard library. Keep Clang on PATH
for the C tests.

The [slot tests](../tests/typed_slot_run.c) compare a counter and F32 sum
stored in a local record with equivalent scalar block parameters.
A C helper checks both alignment choices, updates two live objects and
returns control to generated code.
The [memory tests](../tests/typed_memory_run.c) exercise an in-place
F32 loop with an imported call, a negative F64 offset, byte and halfword
extensions, boolean normalization, overlapping addresses and individual
record fields. A second loop calls through a stacked function pointer,
carries a boolean and two accumulators back to block zero, and reads
incoming stack arguments from both register banks.
The [compact pair tests](../tests/typed_compact_run.c) check all three
layouts, both register banks under pressure, F32 rounding, signed zero
and NaN payloads through direct and indirect C calls.
The [pair argument tests](../tests/typed_arg_run.c) cover both register
banks, stack placement, callbacks and a loop back to block zero.
In `typed_shuffle`, the callback pointer comes from the last incoming
stack slot. The callback checks repeated arguments and register swaps
in both banks and returns a boolean. The debug map associates this
indirect call with line 13 of `args.coil`.
The [pair tests](../tests/typed_pair_run.c) check all four field orders,
a join, two results live across a callback, signed zero and NaN payloads.
They also cover [returning a record unchanged](calls.md#returning-a-record-from-a-call)
on both arms of a branch. The ELF checks compare the instruction bytes
with and without debug lines and verify that the compact record call
sites still point at the actual calls. With unwind tables enabled,
they also compare frame description ranges with the emitted function
boundaries.
The [FFI tests](../tests/typed_ffi_run.c) call C functions and callbacks,
pass 18 mixed arguments and verify the order of void side effects.
The [scalar extension tests](../tests/typed_scalar_run.c) compare generated
functions with C at both integer and floating widths, with and without
optimization. They exercise zero divisors, signed overflow, masked shift
counts, NaNs, infinities, exact bitcasts and saturating conversions.

## Vector values (1.19)

Use `ARM_VECTOR_VALUES_HEADER(defs, imports)` to compute on 128 bits
without requesting access to caller memory. It enables scalar, FFI,
I128 and vector value operations. A custom header can request
`ARM_FEATURE_VECTOR_VALUES` (mask 262144) independently from minor 19
onward. Include `ARM_FEATURE_I128` when using I128.

For example, use the following words with the [host](#build-a-host)
and the symbol `reverse_words`. The two arguments to
`uint64_t reverse_words(uint64_t low, uint64_t high)` contain four
32-bit lanes. The function reverses the lanes and returns the low half.
Passing `0` and `0x12345678abcdef01` returns `0xabcdef0112345678`.

```c
int64_t words[] = {
    ARM_VECTOR_VALUES_HEADER(1, 0),
    ARM_I64, 2, ARM_I64, ARM_I64,
    1, 5,
    ARM_JOIN128, 0, 1,                    // block ID 2
    ARM_REINTERPRET, ARM_VI32X4, 2,       // block ID 3
    ARM_MAP, ARM_I32X4, 1, 3,             // one source, block ID 3
        1, ARM_PERMUTE, 0, 3, 2, 1, 0, 1, // kernel ID 1 becomes block ID 4
    ARM_REINTERPRET, ARM_I128, 4,
    ARM_WORD128, 5, 0,
    ARM_RETURN, 6
};
```

- Use the **type** tags `ARM_VI8X16`, `ARM_VI16X8`, `ARM_VI32X4`,
  `ARM_VI64X2`, `ARM_VF32X4` and `ARM_VF64X2` for loads, reinterpretation
  destinations and non-entry block parameters. A vector takes one block
  ID. Pass it along edges with the same type. At public and imported
  function boundaries pass scalar words or explicit buffers.
- Encode `ARM_MAP, shape, input_count, IDs…, step_count, steps…, output`.
  Use the **shape** and step codes from [vector kernels](#vector-kernels-115).
  Supply 1 to 255 vector IDs matching that shape. They may repeat. The
  result is a vector of the same type. Kernel IDs start at zero for
  each map. There is no destination argument or memory effect.
- `ARM_REINTERPRET, type, ID` preserves bits across vector shapes and
  between a vector and I128. Lane zero starts at the least significant
  end. Use `ARM_WIDE_CONST` followed by reinterpretation for literals.
- For `ARM_LOAD` and `ARM_STORE`, also request `ARM_FEATURE_MEMORY` and
  pass `ARM_ALLOW_MEMORY` to the compiler. Provide 16 accessible bytes
  at the effective address. Eight-byte alignment accommodates the
  portable two-word lowering. A load captures a snapshot even if a
  later call overwrites the buffer. A store returns the stored value.
  The separate `ARM_VECTOR` buffer opcode still requires
  `ARM_FEATURE_VECTORS`.

## Overlap-safe moves (1.20)

Use `ARM_MOVE_HEADER(defs, imports)` and pass `ARM_ALLOW_MEMORY` in the
host flags. Custom headers need both `ARM_FEATURE_MOVE` and
`ARM_FEATURE_MEMORY`. For example, compile these words with one
definition named `move_range` to export a function taking three I64
arguments and returning I64 zero.

```c
int64_t words[] = {
    ARM_MOVE_HEADER(1, 0),
    ARM_I64, 3, ARM_I64, ARM_I64, ARM_I64,
    1, 1, ARM_MOVE, 0, 1, 2, ARM_RETURN, 3
};
```

The three operand IDs specify the destination address, source address
and signed byte count in that order. All must be plain I64 values.
Opaque handles cannot serve as addresses or counts. Equal addresses
or a nonpositive count cause no memory access. Otherwise provide a
readable source range and a writable destination range for the full
count. Neither address needs alignment. The result is as if all source
bytes were read before any writes. The operation is non-atomic.

Armature inlines the [copy loop](memory.md#overlap-safe-copies) without
an external symbol or a call-site debug row. With optimization enabled,
[short constant moves](small-moves.md) can use straight-line loads and
stores guarded by an address comparison. The [Coil producer](direct-memory.md)
uses this instruction for `mem::raw::copy`.

## Integer switches (1.21)

Use `ARM_SWITCH_HEADER(defs, imports)` or add `ARM_FEATURE_SWITCH` to
a version 1.21 header. A switch ends a block. It produces no value.
Use `ARM_SWITCH` for signed keys or `ARM_SWITCH_U` for unsigned keys.
Both take a plain I32 or I64 selector.

For example, replace the word array in [the host](#build-a-host) with
the following and change the symbol from `difference` to `route`. The C
signature is `int64_t route(int32_t key, int64_t hit, int64_t miss)`.

```c
int64_t words[] = {
    ARM_SWITCH_HEADER(1, 0),
    ARM_I64, 3, ARM_I32, ARM_I64, ARM_I64,
    2,                               // two blocks
    0, ARM_SWITCH, 0, 4,             // no instructions, selector 0, four cases
           1, 1, 2,                  // fallback passes miss to block 1
       42, 1, 1, 1,                  // 42 passes hit to block 1
       -2, 1, 1, 1,
       -1, 1, 1, 1,
        0, 1, 1, 1,
    1, ARM_I64, 0, ARM_RETURN, 0     // block 1 returns its parameter
};
```

Every key is a literal word. For signed I32 use −2147483648 through
2147483647. For unsigned I32 use 0 through 4294967295. For I64 use
the complete bit pattern, so `-1` denotes the maximum unsigned key
with `ARM_SWITCH_U`. Keys may be unsorted. Duplicate keys are errors.
A zero case count always selects the fallback.

Each edge contains a block index, an argument count and the local IDs
to pass. The fallback comes first and is mandatory. All targets must
be declared in the input function. Each edge must satisfy the
destination's types and [ownership rules](#opaque-handles-18), including
cases that lead to the same block as the fallback. An owner can be
transferred once on each alternative. A handle cannot select a case.

The [switch builder](switches.md) merges adjacent cases with identical
edges and generates a balanced comparison tree. Each generated block
can receive up to 256 distinct inputs including the selector. No extra
host permission, runtime symbol or jump table is required.

## Handle cleanup on unwind (1.22)

The [Wasm targets](wasm.md#exceptions-and-ownership) accept the same
header and flag 2 for standard Wasm exception handling. They bypass the
body cache for these groups.

On `x86_64`, `aarch64`, `riscv64`, `riscv64+v`, `x86_64-macos`,
`aarch64-macos` and `x86_64-windows`, use
`ARM_CLEANUP_HEADER(defs, imports, release)` and set compile flag 2
(unwind tables). The release index counts from zero across all definitions
and imports. It must name a nonthrowing imported `void release(int64_t)`
with the typed signature `ARM_VOID, 1, ARM_OWNER`. When combining extensions,
set minor 22 or later and include `ARM_FEATURE_CLEANUP` (2097152),
`ARM_FEATURE_HANDLES` and `ARM_FEATURE_FFI`. Insert the release index
after the import count and any [word tables](#read-only-word-tables-134),
before the signatures.

This example takes one owner and calls a host function that may throw.
On success, the explicit release consumes the owner. On exception a
landing pad releases the owner and resumes propagation of the original
exception. Link with a C++ driver and supply the two imports with C linkage.

```c
const char *names = "invoke,probe,release";
int64_t words[] = {
    ARM_CLEANUP_HEADER(1, 2, 2),
    ARM_I64, 1, ARM_OWNER,
    ARM_I64, 0,
    ARM_VOID, 1, ARM_OWNER,
    1, 2,
    ARM_CALL, 1, 0,
    ARM_CALL, 2, 1, 0,
    ARM_RETURN, 1
};
```

The verifier identifies the obligations that remain with the caller at
each protected call. Cleanup runs in descending local value ID order.
Block parameters precede instruction results. Order block parameters
accordingly if the release sequence matters.

| At the throwing call | Who owns the handle |
| --- | --- |
| Live local owner or an owner lent as `ARM_BORROW` | The generated caller releases it |
| Incoming borrow | The original lender remains responsible |
| Argument transferred as `ARM_OWNER` | The callee must consume it even if it throws |
| Argument passed as `ARM_ON_SUCCESS` | The original owner releases it. Every callee must preserve it on throw |
| New call result | No result exists on the exceptional path |

Both imports and generated definitions can take `ARM_ON_SUCCESS` inputs.
Use the [failure return rules](#failure-returns-110) and keep every
conditional input intact until the last potentially throwing call.
Forwarding an input as `ARM_ON_SUCCESS` is safe. A throw or zero return
leaves the original caller responsible. On the success edge the transfer
has committed, so finish with nonthrowing work such as a direct release
of a temporary and a return.

For example, let an outer function pass an original handle conditionally
and a temporary unconditionally to an inner function. If the inner
function forwards the original to a throwing import, its cleanup releases
only the temporary. The outer cleanup releases the original, even if both
handles have the same bits. See [the typed host](../tests/typed_host.c)
and run `scripts/check-typed-unwind.sh` after building the library.
Use `--cross` to include AArch64 and RV64 with cross G++ and QEMU.

Passing a conditional input as `ARM_OWNER` to a potentially throwing
function is rejected, as is calling a trap reporter after consuming it.
The verifier treats direct and indirect calls as potentially throwing
except for the designated direct release hook and inline moves.

Protected calls accept scalar and pair arguments and can return a scalar,
a pair or void. Add `ARM_FEATURE_PAIRS` for pair results and also
`ARM_FEATURE_PAIR_ARGS` for pair parameters. Compact layouts require
`ARM_FEATURE_F32_PAIRS`. Pass handle arguments separately or use
[managed pair transfers](#managed-pair-transfers-124).
[The pair cleanup fixture](../tests/pair_cleanup.cpp) exercises both
return fields across an explicit release and checks the unwind path.

`scripts/check-typed-owners.sh --cross` checks these rules on random
programs with owned, borrowed and conditional handles, views, managed
pairs, nested fallible functions, loops and failing checks. The
[host](../tests/typed_owners.cpp) makes each of its calls fail in turn. It
compares every acquisition and release with an interpreter of the same
program and counts the handles left at the end. Set
`ARMATURE_OWNER_SEEDS` to run more programs.

A release hook must never throw. On Linux keep `__gcc_personality_v0` and
`_Unwind_Resume` available to the system unwinder, on Windows
`__C_specific_handler` from the C runtime. None of these can name your own
function. Windows [releases owners](modules.md#release-owners-on-windows)
for every kind of unwinding. This feature alone does not add cleanup to hard traps,
zero returns, or ordinary control flow. Keep explicit releases on those
paths. See the [Coil host example](coil.md#release-handles-when-a-hook-throws).

## Managed pair results (1.23)

Use `ARM_MANAGED_PAIR_HEADER(defs, imports)` when a C function returns
a two-field struct containing one or two owned handles. For a custom
header, set minor 23 and include `ARM_FEATURE_MANAGED_PAIRS` (4194304),
`ARM_FEATURE_PAIRS`, `ARM_FEATURE_HANDLES` and `ARM_FEATURE_FFI`.
A field can be `ARM_OWNER`, `ARM_I64` or `ARM_F64`. The platform uses
the ordinary C struct ABI with an integer word for each handle.

For example, a callback returns two owned references. Return the first
to the host and release the second. Replace the array in
[Build a host](#build-a-host) with this one and use the symbol list
`"take_first,acquire_type,release_item"`.

```c
    int64_t words[] = {
        ARM_MANAGED_PAIR_HEADER(1, 2),
        ARM_OWNER, 1, ARM_I64,
        ARM_PAIR(ARM_OWNER, ARM_OWNER), 0,
        ARM_VOID, 1, ARM_OWNER,
        1, 4,
        ARM_INDIRECT, 0, 1, 0, // callback ID 0, signature 1, no arguments
        ARM_FIELD, 1, 0,       // first owner becomes ID 2
        ARM_FIELD, 1, 1,       // second owner becomes ID 3
        ARM_CALL, 2, 1, 3,
        ARM_RETURN, 2
    };
```

Use these declarations when linking the generated object. Only the
signature of `acquire_type` is used. Supply a nonthrowing `release_item`
and release the returned handle once when finished.

```c
struct items { int64_t first, second; };
extern int64_t take_first(struct items (*acquire)(void));
extern void release_item(int64_t);
```

Immediately after `ARM_CALL` or `ARM_INDIRECT`, extract field zero and
then field one, even when one field is an unused number. The pair ID is
then consumed. Use the two projected IDs for subsequent calls, returns
or block edges. Each owner must be transferred or released independently,
even when the callback returns two references to the same object. A
zero handle has no special failure meaning here.

With [unwind cleanup](#handle-cleanup-on-unwind-122), the import remains
responsible for unfinished work if it throws. No result field exists
on that path. If a later call throws, cleanup releases the projected
owners still held by the caller, in descending local ID order.

With the 1.23 header, only import results accept owned fields. Use the
[1.24 extension](#managed-pair-transfers-124) for generated results or
by-value parameters. [Version 1.32](#borrowed-pair-parameters-132) adds
borrowed parameter fields and [version 1.33](#borrowed-pair-results-133)
adds borrowed result fields. Conditional fields and
nested records are unsupported. Run `scripts/check-typed-unwind.sh --cross`
after building the library to exercise all five layouts on Linux.

## Managed pair transfers (1.24)

Use `ARM_PAIR_TRANSFER_HEADER(defs, imports)` to accept or return one or
two owned handles in a two-field struct. The same signature works for
generated functions, imports and callbacks. A custom header needs minor
24, `ARM_FEATURE_PAIR_TRANSFERS` (8388608) and the
[managed pair result features](#managed-pair-results-123). Include
`ARM_FEATURE_PAIR_ARGS` when passing pairs by value.

For example, `adjust` accepts a handle with a weight, adds a delta to
the weight and returns both fields in reverse order. It moves the
original ownership obligation without retaining or releasing the handle.
Use this array with [the host](#build-a-host) and symbol list `"adjust"`.

```c
    int64_t words[] = {
        ARM_PAIR_TRANSFER_HEADER(1, 0),
        ARM_PAIR(ARM_F64, ARM_OWNER), 2, ARM_PAIR(ARM_OWNER, ARM_F64), ARM_F64,
        1, 4,
        ARM_FIELD, 0, 0,       // owner 2
        ARM_FIELD, 0, 1,       // weight 3
        ARM_FADD, 3, 1,        // updated weight 4
        ARM_MAKE_PAIR, 4, 2,   // result 5 consumes owner 2
        ARM_RETURN, 5
    };
```

Link the object against a C caller using these declarations.

```c
struct weighted { int64_t owner; double weight; };
struct adjusted { double weight; int64_t owner; };
extern struct adjusted adjust(struct weighted input, double delta);
```

1. At function entry, project both fields of each managed pair parameter
   in parameter order, using `ARM_FIELD` zero then one. Do this before
   any other work. Each pair uses one logical parameter ID. Skip ordinary
   parameters when deciding which pairs to project.
2. Keep the projected values separate during computation. To cross
   a block edge, pass each field to its own block parameter. Use
   `ARM_OWNER` for an owned field. Managed pairs cannot be block parameters.
3. Prepare all other arguments before packing owners. Each `ARM_MAKE_PAIR`
   consumes its owner operands once. Use consecutive packs for several
   managed arguments and transfer them all in the next `ARM_CALL` or
   `ARM_INDIRECT`. For a return, pack one pair and immediately use
   `ARM_RETURN`. The field order, scalar types and ownership positions
   must match the signature. Version 1.24 excludes borrowed and
   conditional fields.
4. After a call returning a managed pair, immediately extract fields
   zero and one as in [1.23](#managed-pair-results-123). To forward the
   returned pair, extract its fields and pack them again.

A callee takes ownership of all transferred fields even if it throws.
With [exception cleanup](#handle-cleanup-on-unwind-122), the caller
releases only the owners it kept. After a normal return, the caller
owns the returned fields. To enable cleanup, use `ARM_CLEANUP_HEADER`,
set word 2 to 24 and add `ARM_FEATURE_PAIRS`, `ARM_FEATURE_PAIR_ARGS`,
`ARM_FEATURE_MANAGED_PAIRS` and `ARM_FEATURE_PAIR_TRANSFERS` to word 3.
Pass compile flag 2 for unwind tables. See the
[host fixture](../tests/typed_host.c) and
[exception tests](../tests/typed_managed_pairs.cpp) for a nested call.

## Borrowed pair parameters (1.32)

Use `ARM_BORROW_PAIR_HEADER(defs, imports)` to lend either or both fields
of a two-word argument to a generated function, import or callback.
For a custom header, use minor 32 or later and add
`ARM_FEATURE_BORROW_PAIRS` (1073741824) to the
[transfer features](#managed-pair-transfers-124), including
`ARM_FEATURE_PAIR_ARGS`. A borrowed field uses the same ABI as
`ARM_I64`. Its sibling can be `ARM_I64`, `ARM_F64`, `ARM_OWNER` or
another `ARM_BORROW`. Returning a borrowed field requires
[version 1.33](#borrowed-pair-results-133).

For example, compile this group with symbols `read_twice,observe`.
The generated function lends the same owner twice to the imported
observer, then returns the original owner to its caller.

```c
int64_t words[] = {
    ARM_BORROW_PAIR_HEADER(1, 1),
    ARM_OWNER, 1, ARM_OWNER,
    ARM_VOID, 1, ARM_PAIR(ARM_BORROW, ARM_BORROW),
    1, 2,
    ARM_MAKE_PAIR, 0, 0,
    ARM_CALL, 1, 1, 1,
    ARM_RETURN, 0
};

struct views { int64_t first, second; };
extern int64_t read_twice(int64_t owner);
extern void observe(struct views input);
```

Prepare all other arguments first. Pack managed pairs consecutively
immediately before the call. The receiving signature decides which
owners move. A call may borrow the same owner several times, including
through a [local projection](#local-projections-130). It cannot also
transfer that owner in any argument. An incoming `ARM_ON_SUCCESS`
handle can be lent this way, but cannot move through a pair.
With [unwind cleanup](#handle-cleanup-on-unwind-122),
the lending frame remains responsible for the owner if the call throws.

At entry, extract both fields with `ARM_FIELD` in order as in version
1.24. For `ARM_PAIR(ARM_BORROW, ARM_OWNER)`, keep the first field
borrowed and release or transfer the second exactly once. Pass the
fields separately as `ARM_BORROW` and `ARM_OWNER` across block edges.
An imported function must keep its use of the borrowed field within
the call. To keep a reference longer, acquire an independent owner.

## Borrowed pair results (1.33)

Use `ARM_BORROW_RESULT_HEADER(defs, imports)` to return a view alongside
an integer, double, independent owner or second view. A custom header
needs minor 33 or later and `ARM_FEATURE_BORROW_RESULTS` (2147483648)
plus all features required by [borrowed parameters](#borrowed-pair-parameters-132)
and [local projections](#local-projections-130). Store the feature mask
in an `int64_t`.

A generated function, import or indirect call returning a borrowed field
must take `ARM_BORROW` first and only non-handle arguments after it.
Both views, if present, must derive from the first argument. Native
implementations must uphold this lifetime contract. A borrowed field
has the ABI of an `int64_t` and carries no release obligation.

For example, compile with symbols `peek_and_keep,child_node,retain_node`.
The first field lets the caller inspect a child while its parent is live.
The second field keeps that child alive independently.

```c
int64_t words[] = {
    ARM_BORROW_RESULT_HEADER(1, 2),
    ARM_PAIR(ARM_BORROW, ARM_OWNER), 1, ARM_BORROW,
    ARM_BORROW, 1, ARM_BORROW,
    ARM_OWNER, 1, ARM_BORROW,
    1, 3,
    ARM_CALL, 1, 1, 0,
    ARM_CALL, 2, 1, 1,
    ARM_MAKE_PAIR, 1, 2,
    ARM_RETURN, 3
};

struct child_refs { int64_t view, kept; };
extern struct child_refs peek_and_keep(int64_t parent);
```

In generated callers, extract both fields immediately with `ARM_FIELD`
in order 0, 1. Release or transfer an owned field exactly once. A view
of a local owner stays in the current block and expires when that owner
moves or is released. This holds through nested calls, even if a sibling
owner refers to the same object. A call cannot both borrow and move the
source. Only views backed by the caller's borrowed input can be returned.

After `scripts/build-library.sh`, run `scripts/check-typed-projection.sh --cross`
for the [parent and child example](../tests/typed_projection.c) and
`scripts/check-typed-unwind.sh --cross` for exception cleanup. Run
`scripts/check-jit-runtime.sh` to exercise the history example with Coil.

## Cleanup on failed checks (1.25)

Use `ARM_GUARD_CLEANUP_HEADER(defs, imports, release)` with flags 2 or 3
on the [unwind targets](#handle-cleanup-on-unwind-122). For a custom
header use minor 25 or later, add `ARM_FEATURE_GUARD_CLEANUP` (16777216)
and `ARM_FEATURE_CHECKED` to the unwind cleanup features and keep the same
release index. Add the usual power, bounds or width features as needed.

This function owns its first argument. If the sum fits, it releases the
handle explicitly and returns the sum. On overflow the generated failure
block releases the handle before calling `report(1, 42)`.

```c
const char *names = "owned_sum,release,report";
int64_t words[] = {
    ARM_GUARD_CLEANUP_HEADER(1, 2, 1),
    ARM_I64, 3, ARM_OWNER, ARM_I64, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    ARM_I64, 2, ARM_I64, ARM_I64,
    1, 2,
    ARM_CHECKED, ARM_ADD, 1, 2, 42, 2,
    ARM_CALL, 1, 1, 0,
    ARM_RETURN, 3
};
```

The nonthrowing release hook runs once per live `ARM_OWNER` in descending
local value ID order. Unpack managed pairs first. Borrows and intact
`ARM_ON_SUCCESS` inputs are excluded. If the reporter throws, the caller
still owns those conditional inputs. A reporter is forbidden after their
consumption. A returning reporter leads to a hard trap. Use reporter
index `-1` to trap directly after cleanup.

This applies only to `ARM_CHECKED`. Release owners explicitly before an
ordinary `ARM_TRAP` or on a successful path unless you transfer them.
See the [C producer](../tests/typed_guard_cleanup.c) and
[throwing host](../tests/guard_cleanup.cpp). After building the shared
library, run `scripts/check-guard-cleanup.sh --cross` to exercise x86-64
and both emulated targets with and without optimization and source rows.

The [pair example](../tests/pair_guard.cpp) combines this header with
managed pair transfers. Run `scripts/check-pair-guard.sh --cross` for the
same target matrix. The [JIT host](../tests/jit_guard.cpp) shows how to
preserve conditional ownership across generated frames. Run
`scripts/check-jit-guard.sh` on the Linux host.
