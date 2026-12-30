# Typed scalar input from C

Use this experimental version 1.0 profile to compile a closed group of
standalone functions from an in-process host. It supports native F32,
F64, explicit precision changes, integer arithmetic, calls, branches,
loops and hard traps. A producer can pass the fields of a small aggregate
as individual scalar arguments when both ends agree. The producer owns
that choice and must preserve any public ABI.

This profile has no managed references, pointer operations, runtime
dependencies, external calls or implicit cleanup. Hosts can supply
[source locations](#source-locations) for entries, calls and traps.
Use the [format 35 bridge](coil.md#compile-in-process-on-linux)
for Coil source or archives. Coil's default compiler
and its archive format are unchanged.

## Build a host

On x86-64 Linux, follow the [toolkit setup](coil.md#compile-in-process-on-linux)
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
cc -std=c11 -Itarget -Iadapters target/sub.c -Ltarget -larmature \
    -Wl,-rpath,'$ORIGIN' -o target/sub
target/sub >target/sub.o
readelf -hWs target/sub.o
```

The first argument selects the [target and ABI](coil.md#cross-compile-a-coil-object).
The second is a comma-separated UTF-8 string of distinct nonempty symbols
in definition order. Supply a readable, aligned array of host `int64_t`
and its length **in words**. The host must keep the array stable until
the synchronous call returns. Armature reads it directly. No pointer
survives the call. Use trusted compiler inputs. The word layout is a
host interface. It uses host byte order even during cross-compilation.

Flag bit 0 requests the optional optimization pipeline. Bit 1 requests
unwind tables. All other bits are reserved. The [C handle and diagnostic
rules](coil.md#call-the-library-from-c) also apply here. On a malformed
group the result contains a diagnostic and no partial object.
The word position counts the words consumed when the error was detected.
Control-flow checks run after reading all blocks, so use the reported
source block and destination argument to locate a failing edge.

## Encode a group

All tags are defined in [typed.h](../adapters/typed.h). Every integer,
count, tag and value ID occupies one word. Concatenate these records
without padding.

1. `ARM_TYPED_HEADER(n)` expands to the magic number `0x41524d54`,
   major 1, minor 0, required feature mask 0, runtime ID 0 and positive
   function count `n`. A newer nonnegative minor is accepted with this
   same record grammar. A different major, nonzero required bits or
   another runtime ID fails before code generation.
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

A trap terminates execution at a native trap instruction. There is no
recoverable exception or language panic handler. Emit explicit guards
before wrapping arithmetic if the source language requires checked
operations. Calls may trap and cannot be discarded as pure expressions.

## Source locations

Call `armature_compile_typed_debug_v1(target, names, words, count, flags, locations)`
with the same first five arguments and handle lifetime as the ordinary
entry point. Supply a UTF-8 string with one tab-separated row per site.
The fields are function index, word index, line, column and file path.
Lines and columns start at one. Use the zero-based function index and
`-1` for its entry. For a call or trap, save the **absolute zero-based
index in words** just before appending the `ARM_CALL` or `ARM_TRAP` tag.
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
