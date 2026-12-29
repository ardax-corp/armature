# Compile a Coil function to an ELF object

The experimental adapter imports one optimized function from `coil dissect`
and converts it to [typed blocks](blocks.md). It lives in `adapters/` so
applications using Armature directly do not depend on Coil's MIR format.
The existing Coil compiler still builds the adapter and runs the frontend.
The adapter emits a standalone C-callable function. It does not change
the default engine or build the rest of the application.

## Try it on Linux

Install the [toolkit and stdlib](../README.md#run-locally), including
`coil-dissect` from the same toolkit as `coil`. From the Armature checkout
run the following commands on x86-64 or AArch64.

```sh
mkdir -p target
scripts/coil-object.sh adapters/fixtures/integer.coil series "$(uname -m)" target/series.o
cat > target/use-series.c <<'EOF_C'
#include <inttypes.h>
#include <stdio.h>
extern int64_t series(int64_t x, int64_t n);
int main(void) {
    printf("%" PRId64 "\n", series(3, 5));
    return 0;
}
EOF_C
cc target/use-series.c target/series.o -o target/use-series
target/use-series
```

The program prints `787`. To cross-compile the branch example, specify
the target directly. The host can inspect either object with binutils.
Running the linked executable requires the matching machine or an emulator.

```sh
scripts/coil-object.sh adapters/fixtures/integer.coil choose aarch64 target/choose-arm.o
readelf -hWs target/choose-arm.o
```

## Bring your own function

Run `scripts/coil-object.sh SOURCE FUNCTION ARCH OUTPUT.o` with a runnable
Coil entry file, a plain function name and `x86_64`, `aarch64` or [`riscv64`](riscv64.md).
The output exports that name. Use `int64_t` in the C declaration for
each parameter and the result. The script replaces the output on success.
It expects an existing output directory. Set `COIL_STDLIB` to an absolute
stdlib source path if it isn't in a sibling checkout.

The function must survive optimization. Call it from `main` and mark it
`#[inline(never)]` as in [the fixture](../adapters/fixtures/integer.coil).
The wrapper disables call folding and selects one function by name.
If the name is ambiguous or the optimizer eliminates the function,
inspect the dump first.

```sh
coil dissect --root ../coil-stdlib/src --fold-calls off --fn series adapters/fixtures/integer.coil
```

Support depends on the resulting MIR, including transformations applied
by the installed compiler. This prototype accepts the following subset.

| Construct | Accepted form |
| --- | --- |
| Signature | I64 parameters, one I64 result, entry block bb0 |
| Integer expressions | `iconst.i64`, `iadd`, `isub`, `imul`, `iand`, `ior`, `ixor` |
| Division | `idiv` and `irem` with a nonzero, earlier `iconst.i64` divisor in the same block. Division by −1 is excluded |
| Shifts | `ishl` and arithmetic `ishr` with an earlier `iconst.i64` count from 0 to 63 in the same block |
| Conditions | Integer `icmp` with `eq`, `ne`, `slt`, `sle`, `sgt`, `sge`, `ult`, `ule`, `ugt` or `uge` |
| Control flow | `phi.i64`, `jump`, `brif`, `return` |

Calls, runtime-managed values, memory operations, floating point
and other unlisted instructions are unsupported. Each MIR phi becomes a
block parameter. The adapter also passes values through intermediate
blocks when later uses need them. These extra arguments count toward the
native limit of 256 parameters per block on all three targets. Unreachable
blocks, missing phi inputs and invalid definitions fail import.

## Integer traps

Coil panics on invalid shift counts. Armature's [native shift operations](typed.md#shifts-and-rotations)
mask the count. The adapter rejects dynamic counts and constants outside
0–63 until it can preserve Coil's panic behavior. For a working example,
compile `unpack` from the [fixture](../adapters/fixtures/integer.coil).

Armature's [division and remainder](typed.md#division-and-remainder)
have defined results even for zero divisors and signed overflow. To avoid
losing a required Coil panic, the adapter rejects dynamic or zero divisors
and `idiv` by −1. It accepts `irem` by −1 because Coil also returns zero
for every dividend in that case. See `split_words` in the fixture for
division by 3 and remainder by 5.

The adapter currently emits wrapping addition, subtraction and multiplication.
Only use inputs where those operations stay in the signed I64 range.
[Issue #28](https://github.com/ardax-corp/armature/issues/28) tracks runtime
traps and checked arithmetic.

## Integration and testing

With `adapters` on the module search path, call
`coil::mir::import_mir(dump, name)` to obtain a `Result<Graph, string>`.
Pass a successful graph through your own transforms or to any graph
backend. The dump is a diagnostic text format that can change between
toolkits. This path is intended for small functions and compatibility
testing. A production integration will need a versioned compiler interface
and measurements that exclude text formatting and command startup.

Run `scripts/check-adapter.sh` to compare the native Armature objects with
Coil's native and WebAssembly engines. `scripts/test.sh --cross` also
executes all three architectures against independent Python references.
