# Compile a Coil function to a native object

> **Support is suspended.** The code described here stays in the repository
> but is not built, tested or extended. See the [adapter status](../adapters/README.md).

The experimental adapter imports one optimized function from `coil dissect`
or a [binary MIR section](#binary-mir-from-a-compiler-driver)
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

## Cross-compile a Coil object

Both drivers take the same [target names](modules.md#select-a-target-at-runtime).
On a Linux host, select a different output ABI without installing a target
SDK. For example, compile the same loop for macOS and Windows.

```sh
mkdir -p target
for arch in aarch64-macos x86_64-macos x86_64-windows; do
    scripts/coil-object.sh adapters/fixtures/integer.coil series "$arch" \
        "target/$arch-series.o" --optimize --unwind-tables
done
```

The wrappers require a `.o` suffix even for Windows COFF. Link with the
destination platform's linker and a C caller declaring
`int64_t series(int64_t x, int64_t n)`. Supply plain symbol names.
The Mach-O writer adds the C leading underscore. On Windows use
`int64_t` for Coil integers, since C `long` is only 32 bits.

After [building the archive driver](#compile-selected-functions-from-a-coil-archive),
compile a group with direct calls and mixed integer, Boolean and double
arguments for Apple Silicon.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/group.coil -o target/group.ccoil
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    aarch64-macos target/group-apple.o --optimize --unwind-tables
```

Use these new targets for standalone scalar functions, [two-word results](#return-two-scalar-words)
and [larger flattened tuples](#return-three-to-sixteen-scalar-words). The current Coil
runtime bridge (`--coil-rc`, `--coil-unwind` and per-context storage)
requires Linux. [Atomic helpers](#link-atomic-word-operations) and archive `--debug-lines`
support Linux, [macOS](#debug-a-macos-archive) and [Windows](#debug-a-windows-archive).
On macOS `--unwind-tables` requests compact unwind records. Windows
always emits unwind data for typed functions. The adapter does not
retarget platform-dependent constants, library names or host-specific
choices already made by the frontend. Check these before cross-linking.

## Emit system unwind tables

Append `--unwind-tables` to either Linux object wrapper to let system
tools [walk generated frames](modules.md#linux-stack-walking). Place
it after any positional handler or runtime mode. It works with
`--optimize` in either order.

```sh
scripts/coil-object.sh adapters/fixtures/integer.coil series x86_64 target/series.o --optimize --unwind-tables
readelf -wf target/series.o
```

For the archive driver, `--coil-unwind SYMBOL` routes Coil panics to
your runtime hook. Add `--unwind-tables` when you also need a system
backtrace. The flag leaves trap site numbering and the hook ABI intact.
Continue to supply the cleanup hook where required.

## Optimize imported code

Append `--optimize` to either object wrapper. With a trap handler, put
its name before the flag. The default skips these additional Armature
passes to keep compilation work low.

```sh
scripts/coil-object.sh adapters/fixtures/integer.coil series x86_64 target/series-opt.o --optimize
scripts/coil-object.sh adapters/fixtures/integer.coil divide aarch64 target/div-opt.o report --optimize
```

For the [archive driver](#compile-selected-functions-from-a-coil-archive), put the flag
after any runtime mode and its arguments. For example, after building
the driver and compiling the reduction fixture, compare code sizes with

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/reduce.coil -o target/reduce.ccoil
scripts/archive-object.sh target/reduce.ccoil total,parity riscv64 target/plain.o \
    --coil-unwind report_panic 2>target/plain.sites
scripts/archive-object.sh target/reduce.ccoil total,parity riscv64 target/opt.o \
    --coil-unwind report_panic --optimize 2>target/opt.sites
cmp target/plain.sites target/opt.sites
size target/plain.o target/opt.o
```

The adapter first lowers Coil checks and ownership operations. It then
runs [constant folding](typed.md#integer-constant-folding),
[branch propagation](blocks.md#propagating-branch-conditions-across-blocks),
[empty jump removal](blocks.md#bypassing-empty-jumps), block merging,
[scalar division reduction](typed.md#reducing-scalar-division-by-constants),
[load forwarding](graph-forward.md),
[local common subexpression elimination](typed.md#reusing-common-subexpressions) and
dead value removal on each graph before loop layout.
This applies to generated closure dispatchers too. Each pass result is
verified. The source site table keeps its original IDs, so it can contain
unused entries when a check is proven safe. A handler referenced only by
unreachable paths may disappear from the object's undefined symbols.
An operation proven to overflow still takes its failure path.

Code size and runtime improvements depend on the input. Many scalar
functions already arrive simplified by Coil. Use the same target and
frontend options when comparing both modes.

## Compile a floating-point loop

Coil `float` corresponds to C `double`. The [floating fixture](../adapters/fixtures/floating.coil)
includes a loop with a floating accumulator, an integer counter and a
comparison that selects the next arithmetic operation. Compile and link it
from the repository root on Linux.

```sh
mkdir -p target
scripts/coil-object.sh adapters/fixtures/floating.coil blend_steps "$(uname -m)" target/blend.o
cat > target/use-blend.c <<'EOF_C'
#include <stdint.h>
#include <stdio.h>
extern double blend_steps(double a, double b, int64_t n);
int main(void) {
    printf("%.2f\n", blend_steps(2.0, 3.0, 4));
    return 0;
}
EOF_C
cc target/use-blend.c target/blend.o -o target/use-blend
target/use-blend
```

The program prints `4.75`. For cross-compilation, replace `"$(uname -m)"`
with the destination architecture and use its C toolchain for the link.
On RV64 select the [LP64D calling convention](riscv64.md) with F and D
instructions enabled.

## Preserve float32 rounding

Coil represents `float32` as an F64 value with explicit single-precision
rounding instructions in this MIR format. Use C `double` for arguments and
results of these imported functions. For an actual C `float` signature,
use the core [F32 API](floating.md). For vector inputs, see the
[single-precision reductions](#preserve-single-precision-arithmetic).

```sh
scripts/coil-object.sh adapters/fixtures/floating.coil single_mix "$(uname -m)" target/single.o --optimize
cat > target/use-single.c <<'EOF_C'
#include <stdio.h>
extern double single_mix(double a, double b);
int main(void) {
    printf("%.0f\n", single_mix(16777217.0, 1.0));
    return 0;
}
EOF_C
cc target/use-single.c target/single.o -o target/use-single
target/use-single
```

The program prints `33554432` with default rounding. The first argument
rounds to 16777216 on entry. The expression `a * b + a` rounds the product
and then the sum separately. Both importers lower each `fround32.f64.f64`
to an F64-to-F32 conversion followed by exact widening back to F64.
This preserves the rounding points even with `--optimize`.

### Convert between a C float and its bits

The text and binary MIR readers and the direct typed producer lower
Coil’s `prelude::ffi::{f32_bits, f32_from_bits}` directly.
No runtime helper or memory access permission is required.
The [floating fixture](../adapters/fixtures/floating.coil) provides two
C-callable examples.

| C declaration | Behavior |
| --- | --- |
| `int64_t encode_single(double x)` | Round to a C `float` and return the 32-bit representation, zero-extended to I64. |
| `double decode_single(int64_t bits)` | Interpret the low 32 bits as a C `float` and widen to F64. Ignore the upper bits. |

For example, negative zero encodes as `0x80000000`. Decoding
`0x13f800000` yields 1.0. NaNs remain NaNs, but floating-point conversions
can change their payloads. For exact transport of arbitrary bit patterns,
keep the integer representation until a floating-point value is needed.

```sh
scripts/coil-object.sh adapters/fixtures/floating.coil encode_single riscv64 target/encode.o
scripts/coil-object.sh adapters/fixtures/floating.coil decode_single riscv64 target/decode.o
nm -u target/encode.o target/decode.o
```

Neither object should list an undefined symbol.

## Pass Booleans from C

Use C `_Bool` for Coil `bool` arguments and results on all three Linux targets.
Existing `uint32_t` interfaces that use exactly 0 and 1 remain compatible.
See the [ABI contract](calls.md#abi-contract). The
[Boolean fixture](../adapters/fixtures/boolean.coil) includes a loop that
flips a flag once per iteration.

```sh
mkdir -p target
scripts/coil-object.sh adapters/fixtures/boolean.coil flag_loop "$(uname -m)" target/flags.o
cat > target/flags.c <<'EOF'
#include <stdint.h>
extern _Bool flag_loop(_Bool initial, int64_t iterations);
int main(void) {
    return flag_loop(1, 3) != 0 || flag_loop(1, 4) != 1;
}
EOF
cc target/flags.c target/flags.o -o target/flags
target/flags
```

The example exits with status zero when both results match.

## Bring your own function

Run `scripts/coil-object.sh SOURCE FUNCTION ARCH OUTPUT.o` with a runnable
Coil entry file, a plain function name and a [target name](#cross-compile-a-coil-object).
The wrapper applies [loop-aware layout](blocks.md#loop-aware-layout)
after adding guards. The output exports that name. Match `int` with C `int64_t`,
`bool` with `_Bool` and `float` with `double`, including the result. The script replaces the output on success.
It expects an existing output directory. Set `COIL_STDLIB` to an absolute
stdlib source path if it isn't in a sibling checkout.

The function must survive optimization. Call it from `main` and mark it
`#[inline(never)]` as in [the fixture](../adapters/fixtures/integer.coil).
The wrapper disables call folding and selects one function by name.
The name filter can match a substring. If the name is ambiguous or the
optimizer eliminates the function, inspect the dump first.

```sh
coil dissect --root ../coil-stdlib/src --fold-calls off --fn series adapters/fixtures/integer.coil
```

Support depends on the resulting MIR, including transformations applied
by the installed compiler. This prototype accepts the following subset.

| Construct | Accepted form |
| --- | --- |
| Signature | I64, F64 and Bool parameters, one result of any of these types, entry block bb0 |
| Booleans | `bconst true`, `bconst false`, `bnot`, `iand`, `ior`, `ixor`, `word.i64.bool` (0 or 1) |
| Integer expressions | `iconst.i64`, `iadd`, `isub`, `imul`, `ipow`, `ineg`, `iand`, `ior`, `ixor` |
| Division | Signed `idiv` and `irem` with literal or dynamic divisors |
| Shifts | `ishl` and arithmetic `ishr` with literal or dynamic counts |
| Conditions | Integer `icmp` with `eq`, `ne`, `slt`, `sle`, `sgt`, `sge`, `ult`, `ule`, `ugt` or `uge` |
| Floating expressions | `fconst.f64 bits=…`, `fneg`, `fadd`, `fsub`, `fmul`, `fdiv`, [`fpow` and `frem` with `--libm`](#floating-power-and-remainder) |
| Floating conditions | `fcmp.oeq`, `fcmp.une`, `fcmp.olt`, `fcmp.ole`, `fcmp.ogt`, `fcmp.oge` |
| FFI bit conversions | `host.ffi_f32_bits`, `host.ffi_f32_from_bits` |
| [Numeric intrinsics](#numeric-intrinsics) | `host.num_sqrt`, `host.num_mul_fits`, `host.num_wrapping_add`, `host.num_wrapping_sub`, `host.num_wrapping_mul`, `host.num_wrapping_neg` |
| Numeric casts | `fcvt.f64.i64`, `ftrunc.i64.f64`, `fround32.f64.f64` |
| Selection | `select.i64`, `select.bool`, `select.f64` with a Boolean condition and two values of the specified type |
| Control flow | `phi.i64`, `phi.f64`, `phi.bool`, `jump`, `brif`, `return` |

Comparisons can produce Boolean results, feed logical operations or flow
through a merge. An integer comparison used only by `brif` stays available
for direct branch lowering. Use `word.i64.bool` to widen a Boolean to I64.

Coil can optimize an `if` expression into a [scalar selection](../adapters/fixtures/select.coil).
For example, `select.f64 v2, v0, v1` picks `v0` when `v2` is true and `v1`
otherwise. Both inputs have already been computed, so an earlier checked
operation can trap even when its result isn't picked. Selection preserves
the exact bits of the chosen value, including signed zeros and NaN payloads.
The text and archive readers lower each scalar selection to one
`Node::Select` in the current block. The text reader checks the type
suffix even when the result is unused.

Floating constants use unsigned decimal encodings from the dump, preserving
negative zero and NaN payloads. Of the listed predicates, only `fcmp.une`
returns true for unordered inputs. Casting a float to an integer truncates
toward zero, clamps overflow to the signed 64-bit range and maps NaN to
zero. See the [floating-point environment](floating.md#operations) for
rounding and exception assumptions.

The default text importer rejects general calls. Runtime-managed values, memory operations, native C `float` signatures
and other unlisted instructions are unsupported. Each MIR phi becomes a
block parameter. The adapter maps sparse MIR IDs to dense
[function-wide IDs](blocks.md#function-wide-value-ids) and verifies
dominance. Conversion for native targets adds arguments to intermediate
blocks only for live values. These extra arguments count toward the
native limit of 256 parameters per block on all three targets. Unreachable
blocks, missing phi inputs and invalid definitions fail import.

## Numeric intrinsics

The text and binary MIR readers and the [direct typed producer](#send-coil-scalars-directly-to-the-typed-interface)
recognize six scalar `prelude::num` operations.
All lower to ordinary Armature IR without linking a runtime helper.

| Coil operation | Result |
| --- | --- |
| `sqrt(x)` | F64 square root, preserving negative zero |
| `wrapping_add(a, b)`, `wrapping_sub(a, b)`, `wrapping_mul(a, b)`, `wrapping_neg(a)` | I64 arithmetic modulo 2⁶⁴ |
| `mul_fits(a, b)` | Boolean indicating whether the signed product fits I64 |

For example, in `wrapping_add(a, b) + b`, only the final addition can
raise an overflow trap. An overflowing product passed to `mul_fits`
returns false. See the [numeric fixture](../adapters/fixtures/numeric.coil)
for the imports. The adapter checks operand types and arity. No host binding
or `--libm` flag is required.

Compile the wrapping example from text MIR and inspect its dependencies.

```sh
scripts/coil-object.sh adapters/fixtures/numeric.coil wrap_mix x86_64 target/wrap_mix.o --optimize
nm -u target/wrap_mix.o
```

The undefined symbol list should be empty. For `guarded_wrap`, supply a
[trap handler](#integer-traps) to report the checked addition at MIR site 3.
The text reader accepts Coil's unsigned 32-bit block and value IDs. Its
private temporaries for `mul_fits` cannot be referenced by input MIR.

## Floating power and remainder

Pass `--libm` to compile Coil's floating `**` and `%` operators. These
operations call the target C library's `double pow(double, double)` and
`double fmod(double, double)`. For example, `-13.5 % 4.0` yields `-1.5`.
The remainder uses a quotient truncated toward zero. Integer division,
remainder and exponentiation keep their [arithmetic checks](#integer-traps).

After [building the archive driver](#compile-selected-functions-from-a-coil-archive),
run the [fixture](../adapters/fixtures/math_ops.coil) on x86-64 Linux.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/math_ops.coil -o target/math_ops.ccoil
scripts/archive-object.sh target/math_ops.ccoil power_of,remainder_of,power_mod \
    x86_64 target/math_ops.o --libm --optimize --debug-lines
cc -std=c11 -O2 tests/math_ops.c target/math_ops.o -lm -o target/check-math
target/check-math
```

For one function from text MIR, use
`scripts/coil-object.sh adapters/fixtures/math_ops.coil power_mod x86_64 target/power_mod.o --libm`
or `coil::mir::import_with_libm(dump, name, handler)`. Use an empty
handler string to omit the trap hook. Reserve the names `pow` and `fmod`
for the library. Cross builds need a math library at **target link time**.
The destination library determines rounding and NaN results.

The standalone archive driver treats `--libm` as two
`HostBinding` entries. To supply your own functions, omit `--libm` and
provide `--host 110 my_pow f64,f64,f64` for power or
`--host 132 my_fmod f64,f64,f64` for remainder, or both. These bindings
also apply to the corresponding explicit math host calls. The default
importers reject unbound operators. With `--debug-lines`, each emitted
math call uses its recorded MIR source position when available.

## Recursive calls

For a single self-recursive `(i64) -> i64` function, use
`coil::mir::import_recursive_i64(dump, name, label)`. Supply the numeric
MIR call target for the function itself. The symbol list in `coil dissect`
can use a different number. The importer trusts this binding and rejects
calls with another label, arity or argument type. Use the same name when
emitting the graph with `graph_for` so the linker resolves the recursive calls.

The [Fibonacci harness](../scripts/bench-fib.sh) knows both calls in its
single-function fixture are recursive. Avoid inferring bindings this way for
general programs. The adapter keeps integer overflow guards and uses the
native stack without a Coil runtime stack limit check.

## Integer traps

The adapter checks signed I64 arithmetic by default. The standalone object
stops at a [trap instruction](blocks.md#runtime-traps) on failure. To
print a message or invoke your runtime first, pass a handler symbol as the
fifth argument. For example, this builds a function for signed division.

```sh
scripts/coil-object.sh adapters/fixtures/integer.coil divide x86_64 target/divide.o report
```

Link the object with a function whose C signature is
`uint64_t report(uint64_t reason, uint64_t site)`. A handler may terminate
the process. If it returns, execution still traps. The adapter defines
the following reason codes.

| Reason | Coil panic | Trigger |
| --- | --- | --- |
| 0 | runtime helper failure | Missing [per-context static slot](#use-per-context-coil-statics), [failed row hook](#handle-a-failed-row-length-or-read) or [failed string compaction](#handle-failed-string-compaction) |
| 1 | integer overflow | Signed addition, subtraction, multiplication, exponentiation or negation outside I64, or MIN divided by −1 |
| 2 | division by zero | Zero divisor in division or remainder |
| 3 | negative exponent | Integer exponent below zero, including for bases 0 and ±1 |
| 4 | shift count out of range | Count below zero or above 63 |
| 5 | index out of bounds | Negative index or index at least the vector length in a [borrowed read](#read-a-vector-element) |

The site is the numeric part of the destination MIR value. For example,
`v17 = idiv v0, v1` supplies 17. Interpret it within the imported function
and the exact MIR dump used for compilation. It can change across builds.
For binary archives, see [source spans](#report-source-locations-for-traps)
and [panic propagation](#propagate-a-panic-to-coil).

When an imported `ipow` uses a literal I64 exponent of zero or one,
the adapter returns one or the base, respectively. Both input definitions
are still validated, including their types and dominance. This avoids an
unreachable reporter and keeps the site table limited to possible failures.

Other integer powers use a loop that squares the base and multiplies
the accumulator for each set bit of the exponent. The loop skips the
last square so a valid result such as `MIN ** 1` cannot trigger an extra
overflow. Both products report the site of the original `ipow`.
Zero to the power zero returns one. The loop accepts the full nonnegative
I64 exponent range and needs no external arithmetic helper.

MIN remainder −1 returns zero. A valid left shift can discard high bits.
The adapter omits guards when [local integer ranges](design.md#local-integer-ranges)
prove that a check always succeeds. For example, using `count & 63` as
an I64 shift count needs no count check. Using `count & 64` can still
produce 64, so the check stays. A potentially failing operation stays
even if its result goes unused. The adapter checks only the instructions
present in the supplied MIR.

The underlying [typed operations](typed.md) keep their wrapping,
masked and total arithmetic semantics for other frontends. See
[issue #28](https://github.com/ardax-corp/armature/issues/28) for remaining
runtime integration work.

## Compile selected functions from a Coil archive

Use this optional Linux driver to compile selected functions from a trusted
`.ccoil` file, including [two-word results](#return-two-scalar-words) and
[larger flattened tuples](#return-three-to-sixteen-scalar-words).
It calls Coil's archive reader, checks the
memory strategy bindings and passes the selected bodies to the
[binary MIR adapter](#binary-mir-from-a-compiler-driver). This avoids
formatting and parsing diagnostic text. The selector reads the archive
without running the input program. As with Coil itself, archive checks
do not establish provenance. Use archives from a build you trust.

The selector is a small Rust tool because it calls the existing compiler's
Rust APIs. It needs a recent stable Rust toolchain, Cargo and a matching
Coil source checkout. The adapter, instruction selection and object writer
are written in Coil. Other Armature APIs have no Rust build dependency.

Install the [toolkit and standard library](../README.md#run-locally).
For an edge toolkit, run these commands from the Armature checkout.
If you already have matching sources, set `COIL_LANG` to that directory
instead. The default is `../coil-lang`.

```sh
git clone --branch edge --depth 1 https://github.com/ardax-corp/coil-lang.git .tools/coil-lang-edge
COIL_LANG=.tools/coil-lang-edge scripts/build-archive.sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/group.coil -o target/group.ccoil
scripts/archive-object.sh target/group.ccoil --list | grep weighted
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    x86_64 target/weighted.o
readelf -Ws target/weighted.o
```

The list has the entry label (or `-` when absent), a tab and the exact
body name. Supply names in the desired output order, separated by commas.
Only functions retained by the compiler can be selected.

For fixed-arity overloads, use the full key printed by `--list`. In
`adjust#1.0`, the first number is the parameter count and the second
distinguishes overloads with the same arity. The ordinal belongs to
this build. Use `--closure` on an ordinary wrapper to follow calls by
label and expose a simple name to C. In this [example](../adapters/fixtures/overloads.coil),
`double apply_both(int64_t, double)` calls both the integer and floating
overloads. Each retains its own linker symbol and signature.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/overloads.coil -o target/overloads.ccoil
scripts/archive-object.sh target/overloads.ccoil --list | grep adjust
scripts/archive-object.sh target/overloads.ccoil --closure pick_inputs \
    x86_64 target/overloads.o --optimize --debug-lines
cc -O2 tests/overloads.c target/overloads.o -o target/check-overloads
target/check-overloads
```

The reader verifies the base name against the inner MIR body and the
arity against its parameter list. Rest-argument overloads are unsupported.

For a generic specialization, quote the entire public key from `--list`.
The reader accepts a `$inst$` suffix with simple ASCII identifiers and
`::` paths, such as `prepend$inst$armature::ir::Node`. Coil also emits
`$mono$<definition ID>$<type ID>` with one or more type IDs separated
by `$`. These decimal IDs are local to the build. Select a stable wrapper
like `pick_inputs` with `--closure` to include both its integer and
floating-point clones without embedding IDs in your build script.
The body and cleanup pad still use the base name. Each specialization keeps its own
symbol and call signature. Parameter and result types come from the MIR
body. Nested type expressions and dictionary suffixes are unsupported.
See [sharing vector elements](#share-elements-while-building-a-vector)
for an example that links two specializations together.

The archive driver accepts `@NAME` in place of a numeric entry label in
`--import`, `--function` and `--capture`. Use the exact archive name,
including its module path. For example, `--import @weighted_pick select_amount f64,bool,f64,i64`
binds the archive function to the linker symbol `select_amount`. The
selector resolves names while reading the archive and rejects missing or
ambiguous names. The standalone section emitter still takes numeric labels.

With `--closure`, give one or more root names. The driver follows direct
MIR calls and function values created by `alloc.fn`, including lambdas.
It resolves each entry label and emits roots in the requested order,
then dependencies in breadth-first order. The first reference in MIR
block and instruction order breaks ties. Shared helpers and recursive functions appear
once. For this example the equivalent explicit selection is
`weighted_total,bump_base,weighted_pick`. All selected functions are
exported, so group roots that share helpers in one invocation to avoid
duplicate symbols at link time.

An explicit [binding](#link-a-second-object-or-c-helper) with `--import`
stops traversal at that label. A root cannot also be imported. Host calls
still need their usual lowering or `--host` binding. The driver does not
infer indirect call targets. Unsupported instructions in any selected body
fail the whole build. Omit `--closure` to require an exact list of bodies
and catch every missing binding.

The command accepts all [built-in object targets](modules.md#select-a-target-at-runtime). After the output
path you may pass the handler and the same `--sites`, `--host`, `--extern`, `--static`,
`--callback`, `--function`, `--capture`,
`--allow-memory` and `--import` options as the file driver. An error leaves any existing
output object unchanged. For functions running inside Coil, see
[per-context statics](#use-per-context-coil-statics). See also [factory bindings](#return-a-closure-to-its-caller).

The archive and native MIR versions are independent. If the reader rejects
a newer archive, rebuild the selector using the same Coil revision as the
producer. If the MIR version changes, the adapter needs an explicit format
review. Run `scripts/check-archive.sh` after building to exercise all six
targets, compare grouped and split execution on the host and test failure
handling. The source-map tests use Python 3, GNU binutils and the LLD linkers
from PATH or the Rust toolchain. GDB, LLVM symbolization tools and
`dsymutil` enable additional checks when available. This driver produces a C-callable object. It does not initialize
the Coil runtime, load external libraries or package a complete application.

### Reuse archive functions and compile in parallel

Use `--jobs N` to give target lowering a positive thread budget, including
the assembling thread. With `--jobs N --optimize`, workers also run scalar
optimization and block layout for each function, including builds with
`--debug-lines`. The calling thread handles selection, import, source
location resolution and final assembly.

With no extra options the archive driver emits each graph directly. Try
a small budget first, since moving graphs between threads adds overhead.

For incremental builds, build the optional second emitter with file
write access. The ordinary emitter keeps its read-only capability. With
the group archive above, build the tools once and run the object command
twice to reuse the generated code.

```sh
COIL_LANG=.tools/coil-lang-edge scripts/build-archive.sh --cache
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    x86_64 target/weighted.o --optimize --debug-lines --unwind-tables \
    --jobs 2 --cache-dir target/weighted-cache
```

Rebuild the tools when changing compiler revisions. Choose a [trusted cache directory](cache.md).
Without `--jobs`, the cache uses a single thread. With `--jobs N`, the
driver submits distinct misses to workers and installs every definition
in selection order. With `--optimize`, the driver looks up each imported
graph before scalar optimization. A hit skips optimization, block layout
and target lowering even in single-threaded builds. Each cache file holds
a relocatable body, so an edit to a callee with a stable contract need
not invalidate its callers.

Optimized debug builds use a separate set of cache entries in the same
directory. Calls and symbol addresses retain temporary names identifying
their original MIR operations. The driver reads the surviving references
in machine order, [binds their external names](modules.md#compile-functions-independently)
and attaches source locations from the current build. Moving a call to
another line or changing its import name can therefore reuse the body.
The resulting object contains the current names and debug lines. Trap
reports also use the current input.

The archive script selects `target/armature-emit-cached` only for
`--cache-dir`. To work with raw native MIR, pass the same flags to that
binary or use the ordinary `target/armature-emit` for `--jobs` alone.
An unavailable directory costs cache hits but does not prevent emission.
Run `scripts/check-archive-reuse.sh` after the cache-enabled build to
compare ordinary, parallel, warm and partially damaged builds.

## Run scalar startup code

Use `--closure` and `--startup PREFIX` to compile standalone functions
that depend on dynamic scalar initialization. The object exports a C
function called `PREFIXinit`. **Call it once before using the exported
functions**, before starting concurrent callers. It does not run
automatically at link or load time. Calling it again repeats the startup
calls and their side effects.

This [example](../adapters/fixtures/snapshots.coil) reads a clock twice,
then initializes a Boolean and a floating-point static using the elapsed
time. The [C caller](../tests/startup.c) supplies a deterministic clock,
calls `void demo_init(void)` and checks that the result is 0.25 seconds.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/snapshots.coil -o target/snapshots.ccoil
scripts/archive-object.sh target/snapshots.ccoil --closure started_at,elapsed_seconds,swap_bias,swap_origin \
    x86_64 target/startup.o --startup demo_ --host 122 test_clock i64 \
    --debug-lines --unwind-tables --optimize
cc -O2 tests/startup.c target/startup.o -o target/check-startup
target/check-startup
```

The archive driver follows startup bodies and their dependencies,
even when the requested functions do not call them directly. It resolves
the startup table by archive body ID. The generated entry runs the listed
calls and scalar stores in order. Saved scalar words that precede all
calls go in initialized data. Later restores execute at their position in
the sequence. Other scalar storage starts at zero.

Choose a nonempty ASCII identifier prefix. The object owns the slots
named `PREFIX0`, `PREFIX1` and so on for the referenced archive indices.
Use one startup object per program. Compiler-generated setup symbols can
collide if several startup objects are linked together. The startup entry
has no source line of its own. Its imported bodies use the usual source
maps and unwind settings.

This mode supports scalar MIR, explicitly bound host calls and
[statically linked C functions](#combine-startup-with-c-externs).
Startup that requires managed objects can prevent compilation of the group.
Use [snapshot storage](#embed-scalar-statics-from-a-snapshot) when the saved
values alone suffice. Choose one storage mode per build.

### Combine startup with C externs

With `--startup`, supply [`--extern`](#link-a-scalar-c-extern) for **every
C declaration in the archive**, including declarations outside the selected
functions. The archive's setup normally opens libraries and looks up all
these names. Explicit bindings let the selector keep scalar initializers in
order and omit the compiler-generated library lookup and its error paths.
The target linker resolves the symbols used by the selected bodies. Each
emitted call still has its binding checked against its MIR signature.

This [fixture](../adapters/fixtures/startup_ffi.coil) initializes a timestamp,
an elapsed duration, a Boolean and a floating-point value before the first
C call. The [caller](../tests/startup_ffi.c) supplies the clock and two
replacement functions, so the example needs no runtime loader.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off --allow-libc \
    adapters/fixtures/startup_ffi.coil -o target/start-ffi.ccoil
scripts/archive-object.sh target/start-ffi.ccoil --closure distance,interval \
    x86_64 target/start-ffi.o --startup demo_ --host 122 ticks i64 \
    --extern labs distance_abs i64,i64 --extern fabs interval_abs f64,f64 \
    --optimize --debug-lines --unwind-tables
cc -std=c11 -O2 tests/startup_ffi.c target/start-ffi.o -o target/check-start-ffi
target/check-start-ffi
```

Call `demo_init()` once even when the only setup was library lookup.
In that case the generated entry returns immediately. Missing bindings,
ambiguous symbols across libraries and unrecognized setup sequences fail
the build. Use this path only if your program can rely on link-time
resolution and does not depend on dynamic loading side effects or errors.

## Embed scalar statics from a snapshot

Use `--snapshot-statics PREFIX` with the [archive driver](#compile-selected-functions-from-a-coil-archive)
when standalone functions should share writable storage initialized from
the compiler's saved values. This avoids looking up slot numbers and writing
C initializers. The selector reads the snapshot without executing the archive.
Only scalar slots referenced by the selected MIR bodies are emitted, including
dependencies selected by `--closure`.

For example, build the [statics fixture](../adapters/fixtures/statics.coil)
and link a C caller on x86-64 Linux.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off --allow-libc \
    adapters/fixtures/statics.coil -o target/statics.ccoil
scripts/archive-object.sh target/statics.ccoil bump,reset_to,set_scale,toggle,magnitude \
    x86_64 target/snapshot.o --snapshot-statics demo_ --extern labs labs i64,i64 \
    --debug-lines --unwind-tables --optimize
nm --defined-only target/snapshot.o
cc -O2 -DSNAPSHOT tests/statics.c target/snapshot.o -o target/check-snapshot
target/check-snapshot
```

This build defines `demo_0`, `demo_1` and `demo_2` with initial values 7,
1.25 and true. Each symbol occupies one eight-byte aligned writable word.
Initializers preserve all 64 bits, including the sign of floating-point zero.
The prefix must be a nonempty ASCII identifier. The suffix is the decimal
slot number for this archive and can change when rebuilding.

Choose a distinct prefix for each independent object. To share state between
separately compiled objects, define the slots in one object and use
[`--static`](#bind-scalar-statics) with the matching names in the others.
Synchronize concurrent access externally.

This option restores **saved scalar values only**. It does not execute
startup calls or their side effects. Use it when the saved state is sufficient
for the selected functions. A required scalar without a saved word fails
compilation. For dynamic scalar initialization, use [startup code](#run-scalar-startup-code).
Heap objects require runtime integration. Bind C externs explicitly as usual. Use one storage mode
per invocation, choosing snapshot storage, external symbols or
[per-context slots](#use-per-context-coil-statics).

## Bind scalar statics

Use `--static SLOT SYMBOL TYPE` when you want a standalone object to share a
scalar variable with the program that links it. Look for `loadstatic` and
`storestatic` in `coil dissect --mir` for the **same archive** you will
compile. Slot numbers can change on rebuild. Give each slot one distinct
linker symbol and check the types against the following table.

| Binding | C definition example | Coil value |
| --- | --- | --- |
| `i64` | `int64_t shared_counter = 7;` | `int` |
| `f64` | `double shared_scale = 1.25;` | `float` |
| `bool` | `uint64_t shared_enabled = 1;` | `bool` |

Provide writable, eight-byte aligned storage for each symbol. All three
types occupy eight bytes. Boolean loads test whether the low byte equals
one. Boolean stores replace the whole word with zero or one.

To run the [fixture](../adapters/fixtures/statics.coil) on x86-64 Linux
after building the archive driver, link the definitions and checks from
[tests/statics.c](../tests/statics.c).

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off --allow-libc \
    adapters/fixtures/statics.coil -o target/statics.ccoil
coil dissect --mir target/statics.ccoil
scripts/archive-object.sh target/statics.ccoil bump,reset_to,set_scale,toggle,magnitude \
    x86_64 target/statics.o --static 0 shared_counter i64 --static 1 shared_scale f64 \
    --static 2 shared_enabled bool --extern labs labs i64,i64 --debug-lines --unwind-tables
readelf -wL target/statics.o
cc -O2 tests/statics.c target/statics.o -o target/check-statics
target/check-statics
```

To inspect the assignment to `scale`, run
`gdb -ex 'break adapters/fixtures/statics.coil:18' -ex run target/check-statics`.
Use `x/i $pc` to see the address calculation and `bt` to see the C caller.

The embedding program initializes these symbols before calling any generated
function. Every caller sees the same storage. Synchronize concurrent writes
and reads externally. Use this mode only when shared lifetime is appropriate.
The object does not run Coil initializers or provide per-runtime storage.
Managed references, extern loader slots and the runtime ownership modes
are excluded. Binding a named scalar requires no `--allow-memory` flag.

For the Coil API, start with `Imports::new()` and call
`options.globals.push(new StaticBinding(0, "shared_counter", Width::I64))`
before `import_configured` or `import_c_group`. Both `Imports` and
`StaticBinding` live in `coil::section`. If constructing `Imports`
positionally, supply the new final vector of static bindings.

## Use per-context Coil statics

When Coil owns the storage, put `--coil-static SLOT TYPE` after
`--coil-rc` or `--coil-unwind SYMBOL`. Inspect the archive with
`coil dissect --mir` to find the slot numbers for this build. Declare
each accessible slot once as `i64` (int), `f64` (float) or `bool`.
The importer checks the declared width against each load and store.
Only scalar-returning bodies without ownership transfer can access
these slots. Managed values and loader handles remain unsupported.

Using the archive from [Bind scalar statics](#bind-scalar-statics),
run the same functions with two independent contexts on x86-64 Linux.

```sh
scripts/archive-object.sh target/statics.ccoil bump,reset_to,set_scale,toggle \
    x86_64 target/context.o --coil-unwind report_slot \
    --coil-static 0 i64 --coil-static 1 f64 --coil-static 2 bool \
    --optimize --unwind-tables 2>target/context.sites
cc -O2 tests/context_statics.c target/context.o -o target/check-context
target/check-context
```

Pass the format 35 native context as the first argument. Coil supplies
the initialized eight-byte words and their count. Keep the table valid
for the duration of the call and synchronize shared access externally.
[The C harness](../tests/context_statics.c) models only the context prefix
needed by these functions. Each access checks the current length before
using the table. An absent slot traps with `--coil-rc`. With
`--coil-unwind` it calls `report_slot(context, 0, site)` and returns
a zero placeholder if the hook returns. Resolve the site in
`target/context.sites`.

For the Coil API, pass a final `Vec<(int, Width)>` of slot and width pairs
to `coil::section::import_coil_rc_slots(section, names, handler, locations, slots)`
or `coil::section::import_coil_cleanup_slots(section, names, symbol, queue, slots)`.
Use an empty queue name when no deferred cleanup is needed.

## Link a scalar C extern

Use `--extern NAME SYMBOL RESULT[,PARAM...]` once for each C function
called by the selected bodies. `NAME` is the C symbol recorded in Coil's
MIR. `SYMBOL` is the symbol your linker will resolve. You can supply a
compatible wrapper under a different name. The driver checks the
recorded signature against your binding, including argument order.

For example, [weight](../adapters/fixtures/externs.coil) calls two C
functions. On x86-64 Linux, build and run it with the system libraries.

```sh
coil compile --root ../coil-stdlib/src --allow-libc --fold-calls off --auto-par off \
    adapters/fixtures/externs.coil -o target/externs.ccoil
scripts/archive-object.sh target/externs.ccoil weight x86_64 target/weight.o \
    --extern labs labs i64,i64 --extern fabs fabs f64,f64 --debug-lines
cc tests/externs.c target/weight.o -lm -o target/check-weight
target/check-weight
```

This opt-in path replaces dynamic symbol lookup with a direct call.
Use it when the target linker can provide the intended implementation.
The archive records symbol names but the binding does not distinguish
libraries exporting the same name. The caller is responsible for matching
the C ABI and library behavior. Cross builds need target libraries at
link time only.

Use the C function's argument and result widths in `--extern`.
Coil-facing entry points keep their usual scalar representations.

| Coil extern type | Binding | C type | Conversion at the call |
| --- | --- | --- | --- |
| `int` | `i64` | `int64_t` | Passed directly |
| `int8` | `i8` | `int8_t` | Pass the low 8 bits and sign-extend the result |
| `int16` | `i16` | `int16_t` | Pass the low 16 bits and sign-extend the result |
| `int32` | `i32` | `int32_t` | Pass the low 32 bits and sign-extend the result |
| `uint8` | `u8` | `uint8_t` | Pass the low 8 bits and zero-extend the result |
| `uint16` | `u16` | `uint16_t` | Pass the low 16 bits and zero-extend the result |
| `uint32` | `u32` | `uint32_t` | Pass the low 32 bits and zero-extend the result |
| `uint64` | `u64` | `uint64_t` | Preserve all 64 bits in both directions |
| `float` | `f64` | `double` | Passed directly |
| `float32` | `f32` | `float` | Narrow the argument and widen the result to double |
| `bool` | `bool` | `uint8_t` | Pass 0 or 1 and test the returned byte for nonzero |
| `ptr`, `ptr<T>` | `ptr` | `void *`, `T *` | Pass a raw address with `--allow-memory` |
| No result | `void` | `void` | Call for effects only |

For example, bind [wrap_uint16](../adapters/fixtures/extern_integers.coil)'s
callee with `--extern step_uint16 step_uint16 u16,u16`. Passing -1 to
the wrapper passes 65535 to C. A returned 0xffff becomes 65535 with
`u16` and -1 with `i16`. The importer checks signedness against the
archive and rejects conflicting declarations for a single C symbol.

Library users can construct each binding with
`coil::externs::CBinding::parse(name, symbol, types)?` using the same
comma-separated list. Pass the vector to
`coil::section::import_c_group(section, names, options, functions, captures, contracts, trace, bindings)?`.
Use `typed::sites::Trace::new(options.locations)` for ordinary imports.
The result holds the graphs and their trap sites.

Use `void` only in the first position. For instance, the
[event fixture](../adapters/fixtures/extern_void.coil) calls two C
functions in order. Bind them with `--extern observe observe void,i64,f64`
and `--extern signal_done signal_done void`. The latter takes no arguments.
Both calls remain observable under `--optimize`. See also
[void definitions in Armature](calls.md#calling-and-defining-void-functions).

The `bool` rule applies to calls from Coil into C. For example,
`--extern choose_flag read_byte bool,bool,i64` binds a declaration in
[extern_bool.coil](../adapters/fixtures/extern_bool.coil) to
`uint8_t read_byte(uint8_t enabled, int64_t bits)`. Both 2 and 128
represent true. Higher bits in the return register are ignored.
Use C `_Bool` for the [Coil-facing entry point](#pass-booleans-from-c).

For example, [scale_two](../adapters/fixtures/extern32.coil) has the
C-callable entry point `double scale_two(double x, int64_t n)`. It calls
`float ldexpf(float x, int n)` on the supported Linux targets. Bind the
latter with `--extern ldexpf ldexpf f32,f32,i32`.

```sh
coil compile --root ../coil-stdlib/src --allow-libc --fold-calls off --auto-par off \
    adapters/fixtures/extern32.coil -o target/extern32.ccoil
scripts/archive-object.sh target/extern32.ccoil copy_sign,scale_two,exponent x86_64 target/extern32.o \
    --extern copysignf copysignf f32,f32,f32 --extern ldexpf ldexpf f32,f32,i32 \
    --extern ilogbf ilogbf i32,f32 --optimize
cc tests/extern32.c target/extern32.o -lm -o target/check-extern32
target/check-extern32
```

The importer recognizes the format 35 sequence that loads, retains and
roots three loader handles. Scalar argument calculations can follow in
the same block. The call must immediately clear and release those roots.
Other handle lifetimes, variadic calls, managed buffers, strings,
structs and callbacks through C extern declarations remain unsupported.

### Pass raw pointers through C calls

Use `ptr` for both untyped and typed raw pointers. The selected Linux
targets pass these addresses in a 64-bit word. The binding checks the
pointer tag separately from `i64`. It cannot check the pointee type.
The archive driver requires `--allow-memory`, which also enables
[ordinary memory operations](#compile-raw-memory-operations). In library code
set `options.access` to `MemoryAccess::Bytewise` for a portable choice.

In [this example](../adapters/fixtures/extern_ptr.coil), `lookup` returns
an interior pointer into a caller-owned array. `read_offset` takes the
address from one C call and passes it through two more.

```sh
coil compile --root ../coil-stdlib/src --allow-libc --fold-calls off --auto-par off \
    adapters/fixtures/extern_ptr.coil -o target/ptr.ccoil
scripts/archive-object.sh target/ptr.ccoil lookup,read_offset x86_64 target/ptr.o \
    --allow-memory --extern offset_cell offset_cell ptr,ptr,i64 \
    --extern first_cell first_cell ptr --extern read_cell read_cell i32,ptr
cc tests/extern_ptr.c target/ptr.o -o target/check-ptr
target/check-ptr
```

Pass only valid native addresses or null when the C function allows it.
Keep the storage alive for every use, including uses of returned aliases.
This path passes the address unchanged. It cannot pin, copy or write back
a Coil collection. Never supply a managed handle as a raw address.

## Debug a Coil archive

Use `--debug-lines` with the [archive driver](#compile-selected-functions-from-a-coil-archive)
to add [DWARF source maps](modules.md#linux-source-maps) to Linux
or [macOS](#debug-a-macos-archive) objects and CodeView source maps to
[Windows](#debug-a-windows-archive) objects. To walk the stack through generated functions, also pass
`--unwind-tables`. After building the driver, try this from the
repository root on x86-64 Linux.

```sh
coil compile -g1 --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/group.coil -o target/group.ccoil
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    x86_64 target/group-debug.o --optimize --debug-lines --unwind-tables
readelf -wL target/group-debug.o
cat > target/group-main.c <<'C'
extern double weighted_total(long, double);
int main(void) {
    return weighted_total(2, 1.5) != 20.5;
}
C
cc -g target/group-main.c target/group-debug.o -o target/group-debug
gdb -q -ex 'break adapters/fixtures/group.coil:19' -ex run -ex bt target/group-debug
```

GDB stops at the call to `weighted_pick` inside `weighted_total`.
Type `continue` to finish. Use the same source revision and working
directory as the archive producer, or configure GDB's source path.

The driver maps a function entry to its earliest known outer source
location. Each surviving direct call, callback invocation, `--extern` or `--host`
call with a known MIR position gets its own row. This includes calls
across an `--import` boundary and calls whose results are discarded.
In `--coil-rc` and `--coil-unwind` groups the same mapping covers managed direct calls,
including calls redirected to [mixed pair implementations](#mix-raw-and-retained-option-results).
An intrinsic lowered to instructions or an inline loop has no call
row. For example, `--allow-memory` inlines a memory copy unless you
supply `--host 280`.

Each surviving standalone `--static` load or store with a known position
also gets a row at the first instruction that computes its symbol address.
For example, the read and write on line 11 of
[statics.coil](../adapters/fixtures/statics.coil) share a line number.
The next read maps to line 12. Context-relative `--coil-static` accesses
have no symbol relocation and get no separate row.

You can set independent
breakpoints on lines 28 and 29 of [dependencies.coil](../adapters/fixtures/dependencies.coil)
when compiling `--closure twice`, even with `--optimize`. Inlined code
uses the outer call site. Generated helper calls and calls without
recorded positions have no separate row. A debugger displays the
previous row until the next known location in that function. These
sparse rows support breakpoints and backtraces. Statement-by-statement
stepping, local variables and inline frame reconstruction remain pending.

The archive must carry recorded line information. Recompile with
`-g1` or `-g2` if the selection has none. File paths containing tabs,
line breaks or NUL are unsupported. The archive selector reads recorded
coordinates without reopening the source files. The text MIR wrapper
lacks this source table. Panic reporting via `--sites` and
`--coil-unwind` remains independent.

## Debug a macOS archive

On a Linux host with Clang, LLD and LLVM tools, use the same
`target/group.ccoil` and `target/group-main.c` from the preceding example.
This builds a freestanding image for inspecting source addresses. Its entry
point has no C runtime startup code.

```sh
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    aarch64-macos target/group-apple.o --optimize --debug-lines --unwind-tables
clang --target=arm64-apple-macos11 -ffreestanding -fno-stack-protector \
    -c target/group-main.c -o target/group-main-apple.o
ld64.lld -arch arm64 -platform_version macos 11.0 11.0 -e _main \
    target/group-main-apple.o target/group-apple.o -o target/group-apple
dsymutil target/group-apple -o target/group-apple.dSYM
llvm-dwarfdump --verify target/group-apple.dSYM
llvm-dwarfdump --debug-line target/group-apple.dSYM
```

For Intel, use `x86_64-macos`, `x86_64-apple-macos11` and `-arch x86_64`.
To run the example on a Mac, copy the generated object and C caller to
the Mac, link with the system compiler and run `dsymutil` there. For
Apple Silicon, use the following commands in the directory containing
both files.

```sh
cc -arch arm64 group-main.c group-apple.o -o group-demo
dsymutil group-demo
lldb -o 'breakpoint set --file group.coil --line 19' -o run group-demo
```

Keep the original Coil source available to LLDB. The recorded paths
are relative to the build directory when the frontend used relative paths.

## Debug a Windows archive

Use `x86_64-windows` and `--debug-lines` to emit
[CodeView records](modules.md#windows-x64-source-maps). The linker
creates the PDB. On a Linux build host with LLD and LLVM tools,
use the `target/group.ccoil` archive from the
[Linux example](#debug-a-coil-archive) to inspect a freestanding
image. This image uses a function as its entry point for address
inspection only. It has no C runtime startup code.

```sh
scripts/archive-object.sh target/group.ccoil --closure weighted_total \
    x86_64-windows target/group-win.o --optimize --debug-lines
lld-link /machine:x64 /nodefaultlib /entry:weighted_total /subsystem:console \
    /debug:full /pdb:target/group-win.pdb /out:target/group-win.exe target/group-win.o
llvm-pdbutil dump -l --symbols target/group-win.pdb
llvm-objdump -d target/group-win.exe
```

Look for the two calls in `weighted_total`. They correspond to lines
18 and 19 in `adapters/fixtures/group.coil`. Pass either call instruction
address to `llvm-symbolizer --obj=target/group-win.exe ADDRESS` to check
the mapping. A normal Windows application should link the object
alongside its own entry point and runtime. In a C caller, declare
`double weighted_total(int64_t, double)`.

LLD resolves relative paths against its working directory. Run it from
the source checkout or map the recorded source paths in your debugger
when moving the executable and PDB to another machine.

## Compile in process on Linux

A compiler host can keep one Armature runtime attached to its thread
and compile several independent modules without spawning the emitter or
writing intermediate MIR files. This is an experimental bridge for
**trusted format 35 sections**. The C interface version and the MIR
format version are independent. For a producer with native F32 and
explicit precision changes, the [typed C interface](handoff.md)
accepts standalone functions directly. Managed values still require
the [archive driver](#compile-selected-functions-from-a-coil-archive).

### Build and try the Rust host

Install the toolkit, standard library and matching Coil sources as for
the [archive driver](#compile-selected-functions-from-a-coil-archive).
From the Armature checkout on x86-64 Linux, run

```sh
scripts/build-adapter-library.sh
COIL_LANG=.tools/coil-lang-edge scripts/build-inprocess.sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/group.coil -o target/group.ccoil
target/archive-build/debug/armature-inprocess target/group.ccoil \
    weighted_total aarch64 --optimize --unwind-tables > target/weighted-arm.o
readelf -hWs target/weighted-arm.o
```

The [example host](../adapters/archive/src/inprocess.rs) loads a trusted
archive and follows direct dependencies of the comma-separated root
names. Pass the destination [target name](#cross-compile-a-coil-object)
next, then an optional trap handler symbol, then flags. The only output
on stdout is a complete object. Check the process exit status before
using the redirected file. The binary looks for `libarmature.so` in
`target/adapter/` relative to its build location.

### Compile from source without creating an archive

Use `--source` to run Coil's Rust frontend and the Armature backend in
the same process. After building the host above, run

```sh
target/archive-build/debug/armature-inprocess --source \
    --root ../coil-stdlib/src adapters/fixtures/group.coil \
    weighted_total aarch64 --optimize --unwind-tables --debug-lines > target/from-source.o
readelf -wL target/from-source.o
```

This command compiles the source project, selects `weighted_total` and
its direct dependencies, then emits an AArch64 Linux object. It runs
neither `main` nor the generated object. As with other compiler tools,
use trusted projects. Repeat `--root DIR` before the source path for
each module root. The current directory is the project directory.
Explicit roots replace the default search roots. This small host uses
the compiler pipeline directly, with call folding and automatic
parallelization off. It does not process the Coil CLI's package settings,
capability flags or build cache. `--optimize` controls Armature passes.

The [source frontend](../adapters/archive/src/frontend.rs) sets the
destination before parsing target-gated code. Linux profiles use GNU
triples, macOS profiles use Apple Darwin triples, and Windows uses
`x86_64-pc-windows-gnu`. Both RISC-V profiles report `riscv64` to
`target::arch()`. The `+v` profile enables V instructions in the backend.
When loading a prebuilt archive these conditions have already been
evaluated for its original target. Use source mode when they matter.

Both source and archive mode accept `--debug-lines`. This adds DWARF
on Linux and macOS or CodeView on Windows. The driver uses the earliest
known outer source position for each function entry and tracks surviving
calls through optimization. Expect gaps between those locations. The
object contains no local variable descriptions. Request `--unwind-tables`
separately for stack walking. Omit `--debug-lines` to skip collecting
the full source map in source mode.

### Send Coil scalars directly to the typed interface

After [building the host](#build-and-try-the-rust-host), pass `--typed`
to send a group of scalar functions through Armature's
[typed interface](handoff.md). With `--source`, this avoids encoding
or decoding a native MIR archive section. For example, compile and run
the [scalar and loop fixture](../adapters/fixtures/direct.coil) on
x86-64 Linux.

```sh
host=target/archive-build/debug/armature-inprocess
roots=typed_accumulate,typed_compare,typed_scale,typed_different
roots+=,typed_checked_add,typed_checked_sub,typed_checked_mul,typed_checked_neg
roots+=,typed_checked_div,typed_checked_rem,typed_checked_left,typed_checked_right,typed_series
roots+=,typed_pick_int,typed_pick_float,typed_pick_bool,typed_truncate,typed_checked_choices,typed_flag_word
roots+=,typed_checked_power,typed_two_powers
"$host" --source adapters/fixtures/direct.coil "$roots" x86_64 \
    --typed --optimize --unwind-tables --debug-lines >target/direct.o
cc -std=c11 -O2 tests/typed_direct_run.c target/direct.o -o target/direct
target/direct
readelf -wL target/direct.o
```

The test exits zero on success. `typed_round` is included automatically
because `typed_accumulate` calls it. To cross-compile, replace
`x86_64` with the [destination name](#cross-compile-a-coil-object)
and use the destination's linker and runner. A trusted archive is also
accepted in place of `--source FILE.coil`. It is decoded once and the
selected bodies then use the same typed path.

For either input, add `--typed --jobs N` to set the backend thread budget,
including the calling thread. Choose a value from 1 through 255. For
example, append `--jobs 2` to the host command above to compile functions
with up to two threads. Omitting `--jobs` preserves serial compilation.
The in-process host requires `--typed` for this option. Single functions
and groups using exception cleanup stay serial. See the [typed thread
budget](handoff.md#compile-several-functions-in-parallel) for details.

The experimental producer accepts scalar and [two-word results](#return-pairs-directly)
with `int`, `float` and `bool` machine types, plus opt-in
[opaque handles](#pass-managed-handles-directly). Supported operations include
constants, scalar comparisons, logical negation, integer AND/OR/XOR,
floating addition, subtraction, multiplication, division and negation,
direct calls, [callback dispatch](#dispatch-borrowed-function-parameters-directly),
branches, joins and loops.

The [numeric intrinsics](#numeric-intrinsics) and
[F32 bit conversions](#convert-between-a-c-float-and-its-bits) also work
with `--typed`. The producer checks each host operation’s argument count,
input types and single-result signature. It emits ordinary typed instructions.
You can use all eight operations in a freestanding object without `--libm`
or `--allow-memory`. For example, build the
[numeric fixture](../adapters/fixtures/direct_num.coil) on Linux x86-64.

```sh
host=target/archive-build/debug/armature-inprocess
roots=num_add,num_sub,num_mul,num_neg,num_fits,num_chain,num_sqrt,num_bits,num_from_bits,num_round
"$host" --source adapters/fixtures/direct_num.coil "$roots" x86_64 \
    --typed --optimize --debug-lines --unwind-tables >target/direct-num.o
cc -std=c11 -O2 tests/direct_num.c target/direct-num.o -o target/direct-num
target/direct-num
```

To inspect the size of the signed product check, run
`nm -S -t d target/direct-num.o | grep ' T num_fits$'` with GNU nm.
The second column is the function size in bytes. Change the target in
the example to cross-compile. These measurements compare the same
fixture before and after reusing the comparison result as a Boolean
(14ee14e and d85a72a). Both builds use `--optimize`.

| Linux target | With debug lines and unwind tables | Without either flag |
| --- | ---: | ---: |
| x86_64 | 41 → 33 | 36 → 28 |
| aarch64 | 44 → 36 | 32 → 24 |
| riscv64 | 56 → 52 | 28 → 24 |

These are symbol sizes, excluding the debug and unwind sections themselves.
Requesting unwind tables can also change the function prologue and epilogue.

Run `scripts/check-direct-num.sh --cross` with Clang, LLD and QEMU to
compare source and archive output on all built-in targets and run the
Linux cases. Inlined numeric operations keep the function entry row
without adding call or trap rows. For example, in
[`typed_checked_wrapped`](../adapters/fixtures/direct.coil) a wrapping
sum may overflow silently. The following ordinary addition still reports
its own MIR destination and source location if it overflows.

With `--typed --optimize --balance-switches`, the producer can turn
seven or more integer equality tests on one value into a
[balanced switch](direct-switch.md).
It preserves each arm’s arguments at joins. Short chains and tests with
intervening side effects keep their original branches.

A Coil `if` expression can become a scalar MIR `select`. The direct
producer accepts `int`, `float` and `bool` choices with a Boolean
condition. Both inputs to a MIR select have already been computed.
The selected value preserves its bits, including negative zero and NaN
payloads. For example, `typed_pick_float` has the C signature
`double typed_pick_float(_Bool condition, double a, double b)`.
The producer requests [typed 1.26](handoff.md#scalar-selection-126)
when a group contains a scalar select. Values live across the selection
stay in the same block, so the selection adds no block parameters.
Callback choices still use a continuation with space for the selected
value and up to 255 additional arguments.

Conversions follow Coil's scalar semantics.

- `bool as int` produces zero or one. Logical negation returns a Boolean.
- `int as float` converts a signed 64-bit integer to a double.
- `float as int` truncates toward zero and clamps to the signed 64-bit
  range. NaN gives zero. Positive and negative infinity give the maximum
  and minimum respectively.
- Coil currently represents `float32` as a rounded double. The producer
  emits an explicit F32 demotion and F64 promotion at each rounding point.
  The external ABI still uses C `double`.
- An explicit MIR word cast between I64 and F64 preserves all bits.
  Use a numeric cast for a change of numeric value.

Signed integer addition, subtraction, multiplication, negation, division,
remainder, [integer exponentiation](handoff.md#integer-powers-112) and
shifts use [checked operations](handoff.md#checked-arithmetic-111).
To receive the [failure reason](#integer-traps) and the function-local
MIR destination ID, insert a reporter symbol after the target, for example
`x86_64 report --typed`, and link an `int64_t report(int64_t, int64_t)`
implementation. Returning from the reporter triggers a native trap.
With `--debug-lines`, the reporter call and trap refer to the arithmetic
expression when Coil has a source span.

For [raw loads, stores and copies](direct-memory.md), pass
`--typed --allow-memory`. Add `--atomic-runtime` to bind
[compare-exchange and fetch-add](direct-memory.md#atomic-words).

For [floating power and remainder](#floating-power-and-remainder), pass
`--typed --libm`. The host imports only the symbols the selected group
uses. Keep those names separate from your functions and trap reporter.
Link with the target math library. For example, on x86-64 Linux,

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/math_ops.coil power_of,remainder_of,power_mod x86_64 \
    --typed --libm --optimize --unwind-tables --debug-lines >target/direct-math.o
cc -std=c11 -O2 tests/math_ops.c target/direct-math.o -lm -o target/direct-math
target/direct-math
```

For fixed C calls, use one [`--extern NAME SYMBOL RESULT[,PARAM...]`](#link-a-scalar-c-extern)
per declaration. In source mode, pass `--allow-libc` for trusted sources
using `extern "c"`. With an archive, that grant is checked when compiling
the archive. For example, on x86-64 Linux,

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/extern32.coil copy_sign,scale_two,exponent x86_64 \
    --typed --allow-libc --debug-lines --unwind-tables --optimize \
    --extern copysignf copysignf f32,f32,f32 --extern ldexpf ldexpf f32,f32,i32 \
    --extern ilogbf ilogbf i32,f32 >target/direct-extern.o
cc -std=c11 -O2 tests/extern32.c target/direct-extern.o -lm -o target/direct-extern
target/direct-extern
```

All [scalar binding types](#link-a-scalar-c-extern) are supported.
Use a distinct destination symbol for each binding and match the actual
target C prototype. Add `--allow-memory` for raw pointers. The caller owns pointer
validity and lifetime. Direct linkage bypasses Coil's dynamic loader.
The host accepts only the recognized loader setup and cleanup, and
rejects variadic calls, by-value structs and unrelated cleanup.

The exact compiled MIR determines eligibility. General heap allocation,
indirect calls, results wider than two words, general cleanup bodies and panic
propagation are outside this subset. An unsupported
operation fails the group with a diagnostic and no object. Omit
`--typed` to use the existing format 35 path when it supports that group.
There is no automatic retry. Coil's default backend is unchanged.

Build the archive tools with `COIL_LANG=.tools/coil-lang-edge scripts/build-archive.sh`
in addition to the host. Run `scripts/check-direct.sh --cross` to compare
both paths on Linux with Clang, LLD and QEMU user mode. Omit `--cross`
for host execution and cross-emission only. Set `COIL` to the matching
compiler binary if it is outside your path.

### Embed read-only scalar constants directly

Use `--typed --freeze-statics` with a trusted `.ccoil` archive when a
function reads constants evaluated by Coil at compile time. For example,
Coil's `math::atan` reads floating-point constants from the saved snapshot.
After [building the host](#build-and-try-the-rust-host), try this on x86-64 Linux.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/frozen.coil -o target/frozen.ccoil
target/archive-build/debug/armature-inprocess target/frozen.ccoil \
    frozen_bias,frozen_scale,frozen_enabled,frozen_atan x86_64 \
    --typed --freeze-statics --optimize --debug-lines --unwind-tables >target/frozen.o
cc -O2 tests/frozen.c target/frozen.o -o target/check-frozen
target/check-frozen
```

The host replaces each eligible read with an integer, float or boolean
constant before typed lowering. This preserves floating-point bits and
source positions. The object needs no static storage or startup code for
those reads. By default the typed path rejects static reads. The flag
requires an archive because `--source` has no compile-time snapshot.

Each slot must have one consistent scalar type and exactly one raw value
in the snapshot restores. The host rejects writes in the selected group
and checks the entire archive for writes to any slot it would freeze.
When the group reads statics, runtime initializers and startup calls also
prevent freezing because they could change the values. For shared writable
storage use [`--snapshot-statics`](#embed-scalar-statics-from-a-snapshot)
or use the archive driver's `--startup` for dynamic initialization.

### Embed constant arrays in a typed object

Use `--typed --freeze-tables PREFIX` on a trusted reference-counted archive
to include scalar constants and read-only arrays of 64-bit integers or
floats. This includes the behavior of `--freeze-statics`. Choose a distinct
C identifier prefix per linked object. Each table has an external symbol
formed by appending its decimal static slot number to the prefix.

For example, run Coil's own `math::exp` on x86-64 Linux. Its two 128-word
tables are embedded once each. The `--libm` option supplies the remaining
`pow` import. The test compares the generated exponential against C's `exp`.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/exp_tables.coil -o target/exp_tables.ccoil
target/archive-build/debug/armature-inprocess target/exp_tables.ccoil \
    frozen_lookup,frozen_exp x86_64 --typed --freeze-tables demo_ \
    --libm --optimize --debug-lines --unwind-tables >target/exp_tables.o
cc -O2 tests/exp_tables.c target/exp_tables.o -lm -o target/check-exp
target/check-exp
```

The adapter accepts a nonempty array of raw scalar words with one snapshot
reference. Every load of its slot in the archive must have a matching
retain, cleanup registration, scalar index and release in one block.
Repeated reads may share the same table. References that escape, stay live
across blocks or share storage with another snapshot object are unsupported.
The [typed table interface](handoff.md#read-only-word-tables-134) supplies
the base address. The generated code checks each index before scaling it by
eight. Out-of-range reads trap with reason 5 and the original MIR site.
This option grants no access to unrelated raw memory operations.

### Dispatch borrowed function parameters directly

Use `--typed --callback FUNCTION INDEX SYMBOL RESULT,i64[,PARAM...]`
when the embedding runtime supplies a Coil function value. Name the
function that invokes the callback and the zero-based position of the
function parameter in its MIR signature. The runtime keeps the function
and its captures alive until the call returns. Pass an opaque 64-bit
token in that position. The generated code calls the named C dispatcher
with the token first and the original arguments in order. Only the
runtime needs to know how to interpret the token. For a raw C function
pointer, see [indirect calls](handoff.md#c-imports-and-callbacks-12).

For example, `compose_word(f, x)` computes `f(f(x)) + x`. Its first
binding below calls `apply_word(token, x)` and passes the result into
a second call using the same token. The other bindings show Boolean
and floating-point results. Build the [in-process host](#build-and-try-the-rust-host)
and run this example on x86-64 Linux.

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/callbacks.coil \
    bump,scale,positive,chain_word,relay_amount x86_64 --typed --optimize \
    --debug-lines --unwind-tables \
    --callback compose_word 0 apply_word i64,i64,i64 \
    --callback choose_amount 1 test_word bool,i64,i64 \
    --callback choose_amount 2 apply_amount f64,i64,f64,i64 >target/callbacks.o
cc -std=c11 -O2 -DDISPATCH_MAIN tests/dispatch.c target/callbacks.o -o target/callbacks
target/callbacks
```

The [C provider](../tests/dispatch.c) chooses implementations by token.
Include `bump`, `scale` and `positive` explicitly because only the C
provider calls them. The host discovers the other direct callees from
`chain_word` and `relay_amount`. It follows forwarded handles through
argument reordering, so `chain_word` and `relay_word` need no bindings.
Every forwarded parameter must reach a bound invocation, and all uses
must agree on the dispatcher and signature.

Functions accepting a callback must return one scalar. Dispatcher
results and explicit arguments may use `i64`, `bool` or
`f64`. Tokens can come from parameters or [named function values](#choose-a-function-in-the-direct-producer).
For [scalar captures](#borrow-scalar-captures-directly), the token is a
borrowed environment address. Returning a token, passing dictionaries
or combining these bindings with managed ownership hooks is unsupported.
See [archive callback dispatch](#dispatch-function-parameters) for
separately compiled consumers and providers.

To inspect the call chain, keep `--debug-lines --unwind-tables` in the
host command above and link the resulting object with the [stack walk
test](../tests/direct_callback_unwind.c) on Linux.

```sh
cc -std=c11 -O2 -fomit-frame-pointer tests/direct_callback_unwind.c \
    target/callbacks.o -o target/callback-stack
target/callback-stack
gdb -q -batch -ex 'break apply_word' -ex run -ex bt target/callback-stack
```

The test walks through three generated frames on each invocation. At
the breakpoint, expect `compose_word` at line 20, `relay_word` at line 38
and `chain_word` at line 48 of `callbacks.coil`, followed by C `main`.

### Choose a function in the direct producer

A Coil branch can choose between borrowed functions. A loop can carry
that choice into the next iteration. For a call through the chosen value,
bind every possible source parameter to the same dispatcher and signature.
If the function only forwards the choice, the eventual caller's binding
is sufficient. The host checks both incoming paths and loop backedges.
The current Coil frontend represents these choices with MIR phi nodes.

To pass a named function from Coil, add
`--function @NAME HANDLE DISPATCHER RESULT,i64[,PARAM...]`. The handle is
a signed 64-bit integer unique within the dispatcher. You can also use
a numeric label from the same archive in place of `@NAME`. The host
selects the target automatically and checks its signature against the
dispatcher after removing the initial handle argument.

In the [choices fixture](../adapters/fixtures/choices.coil), `pick_word`
calls one of two parameters, and `pick_loop` changes the selected function
between calls. `named_choice` passes `bump` and `decrease` to `pick_word`.
The [C provider](../tests/choices.c) implements the mapping from 11 to
`bump` and 22 to `decrease`. Run on x86-64 Linux after building the host.

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/choices.coil \
    named_choice,pick_loop x86_64 --typed --optimize \
    --function @bump 11 invoke_choice i64,i64,i64 \
    --function @decrease 22 invoke_choice i64,i64,i64 \
    --callback pick_word 1 invoke_choice i64,i64,i64 \
    --callback pick_word 2 invoke_choice i64,i64,i64 \
    --callback pick_loop 1 invoke_choice i64,i64,i64 \
    --callback pick_loop 2 invoke_choice i64,i64,i64 >target/direct-choices.o
cc -std=c11 -O2 -DCHOICES_MAIN tests/choices.c target/direct-choices.o -o target/run-choices
target/run-choices
```

The program prints three results for each input from −2 through 16.
The caller keeps borrowed tokens alive for the entire call. Named values
compile to constants with no runtime allocation. Only capture-free targets
with no partially applied arguments are supported. For counted MIR the
producer checks the private root saves, clears, releases and exception
cleanup before removing them. Each save and its matching clear must
occur in one block. Custom cleanup is unsupported.

### Borrow scalar captures directly

With `--typed --allow-memory`, the in-process host can store a lambda’s
captures in its creator’s stack frame. It emits the dispatcher in the
same object. The dispatcher reads the saved values and calls the lambda
with the captures followed by its ordinary arguments. The resulting
object needs neither an allocator nor a C dispatcher for these calls.

In the [capture example](../adapters/fixtures/captures.coil), `captured`
saves an integer, a double and a Boolean. `apply_twice` borrows the
environment for both calls. After [building the host](#build-and-try-the-rust-host),
run on x86-64 Linux.

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/captures.coil \
    captured x86_64 --typed --allow-memory --optimize --debug-lines --unwind-tables \
    --capture-in captured invoke_capture i64,i64,i64 \
    --callback apply_twice 0 invoke_capture i64,i64,i64 >target/direct-captures.o
cc -std=c11 -O2 -DCAPTURES_MAIN tests/captures.c target/direct-captures.o -o target/run-captures
target/run-captures
```

The first three lines are `318`, `259` and `206`. The dispatcher type
starts with the result, then the I64 environment address, then the
ordinary argument types. Use the same symbol and signature at every
callback binding that invokes the environment.

| Option before the dispatcher name and type | Targets |
| --- | --- |
| `--capture-in FUNCTION` | The single distinct captured lambda constructed by the named function |
| `--capture-all-in FUNCTION` | All captured lambdas constructed by that function, in MIR order |
| `--capture LABEL` | A numeric label, a comma-separated list of labels or an `@NAME` from the selected group |

Multiple targets can share a dispatcher even if their captured types
differ. For [two lambdas](../adapters/fixtures/two_captures.coil), use
`--capture-all-in two invoke_two i64,i64,i64` and
`--callback apply 0 invoke_two i64,i64,i64` with root `two`.
The dispatcher checks an eight-byte tag before reading any fields and
traps on unknown tags. Single-target environments omit the tag.
Each environment holds 1–16 scalar fields (`i64`, `bool` or `f64`) at
eight-byte intervals. Tags and layouts are private to the object.

Keep the environment alive for the entire call. Use only a matching
environment with its dispatcher. An integer handle from `--function`
cannot share that dispatcher. Captured references, partial application,
escaping environments and custom cleanup are unsupported. The host
checks the compiler's root bookkeeping before removing it.

In a [loop](../adapters/fixtures/iteration.coil), a construction outside
the entry block can reuse one stack slot when all uses finish in that
block. For root `repeated`, use `--capture-in repeated invoke_i i64,i64,i64`
and `--callback visit 0 invoke_i i64,i64,i64`.

### Carry scalar captures around a loop

In [carried.coil](../adapters/fixtures/carried.coil), each iteration
creates a closure **before** calling one from a previous iteration.
`carried` looks back one step and `lag` looks back two. Both start
with a callback borrowed from the caller. Bind the seed and the new
closures to the same dispatcher. On x86-64 Linux, run this in Bash
after [building the host](#build-and-try-the-rust-host).

```sh
host=target/archive-build/debug/armature-inprocess
args=(--callback consume 0 invoke_old i64,i64,i64)
for f in carried lag run_carried run_lag; do
    args+=(--capture-in "$f" invoke_old i64,i64,i64)
done
"$host" --source --root ../coil-stdlib/src adapters/fixtures/carried.coil \
    run_carried,run_lag x86_64 --typed --allow-memory --optimize \
    --debug-lines --unwind-tables "${args[@]}" >target/direct-carried.o
cc -O2 -DCARRIED_MAIN tests/carried.c target/direct-carried.o -o target/run-carried
target/run-carried
```

The test prints 46 lines in pairs and checks a 10,000-iteration run.
With a seed of 7 and two iterations, the pair is 7 and 14.

The host recognizes a loop with one entry, a conditional header,
one body and one exit. One borrowed callback initializes every history
position. Each iteration shifts the history by one and inserts a single
new scalar closure. Branching histories, multiple new environments and
escaping callbacks are unsupported.

For a history of depth `d`, Armature reserves `d + 1` stack slots so
construction leaves the oldest snapshot intact until its last use.
The slots rotate without allocating on each iteration. Including the
shared dispatcher’s eight-byte tag, the snapshots occupy 32 bytes in
`carried` and 72 bytes in `lag`, independent of the iteration count.
These sizes exclude the rest of the frame and the caller’s seed.

### Return scalar captures directly

Use `--factory FUNCTION DISPATCHER RESULT,i64[,PARAM...]` when a local
function returns a newly captured closure. The signature describes
the dispatcher. Armature adds the storage argument to the factory
automatically. The caller reserves a separate stack slot for each call,
even for two calls to the same factory. No allocator is required.

In [factory.coil](../adapters/fixtures/factory.coil), `combine` calls
`adder` and `adjust`, then uses the first closure again after invoking
the second. Run this on x86-64 Linux after
[building the host](#build-and-try-the-rust-host).

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/factory.coil \
    combine x86_64 --typed --allow-memory --optimize --debug-lines --unwind-tables \
    --factory adder invoke_factory i64,i64,i64 \
    --factory adjust invoke_factory i64,i64,i64 >target/direct-factory.o
cc -O2 -DPRINT_COMBINE tests/typed_direct_factory.c target/direct-factory.o -o target/run-factory
target/run-factory
```

This checks both closures and prints `combine(n)` for −10 through 20.
For example, `combine(4)` returns 13.

When calling the generated factory from C, pass an eight-byte-aligned
writable buffer as the **last** argument. The factory returns the same
address as an I64 handle. Allow eight bytes per scalar plus eight bytes
when multiple targets share the dispatcher. Here `adder` needs 16 bytes
and `adjust` needs 24. Keep each buffer live and distinct until its last
invocation. Pass the handle only to its matching dispatcher. The
[example C caller](../tests/typed_direct_factory.c) checks both buffer
boundaries and the returned addresses.

### Choose or forward a returned closure

A factory can choose between closures, merge the results of nested
branches or return another factory’s result. Bind **every** factory in
a forwarding chain to the same dispatcher. In
[factory.coil](../adapters/fixtures/factory.coil), `preset` calls
`configured`, which selects arguments for `nested`. Each passes the
original output buffer through to the next call.

Run this in Bash on x86-64 Linux after building the host.

```sh
host=target/archive-build/debug/armature-inprocess
args=()
for f in pick_op joined nested configured preset; do
    args+=(--factory "$f" invoke_choice i64,i64,i64)
done
"$host" --source --root ../coil-stdlib/src adapters/fixtures/factory.coil \
    run_choice x86_64 --typed --allow-memory --optimize --debug-lines --unwind-tables \
    "${args[@]}" >target/direct-choice.o
cc -O2 -DPRINT_CHOICES tests/typed_direct_factory_choices.c target/direct-choice.o -o target/run-choice
target/run-choice
```

The [C example](../tests/typed_direct_factory_choices.c) checks all
five factories and prints `run_choice(n)` for −10 through 20. At −1, 0
and 1 the results are −7, 7 and 14.

For each C output buffer, use the largest capture reachable from that
factory, including forwarded results. Add the shared dispatcher tag
once. The generated Coil caller computes these sizes automatically.

| Factory | Maximum scalar fields | Total bytes including tag |
| --- | ---: | ---: |
| `pick_op`, `joined` | 2 | 24 |
| `nested`, `configured`, `preset` | 3 | 32 |

Every path must construct or forward exactly one closure. Factories
accept up to 255 scalar parameters, leaving one argument for the buffer.
Loops inside factories and recursive forwarding are unsupported. A
scalar caller can consume results in a single block or carry them
around a loop as described below.

### Keep factory results across loop iterations

In [factory.coil](../adapters/fixtures/factory.coil), `rolling` starts
with `adder(7)`. Each iteration calls `adder(i)` before invoking the
previous closure. The previous result must remain intact while the
new one is being built. Bind `adder` once for both call sites.

After [building the host](#build-and-try-the-rust-host), run this
example on Linux x86-64.

```sh
host=target/archive-build/debug/armature-inprocess
"$host" --source --root ../coil-stdlib/src adapters/fixtures/factory.coil \
    rolling x86_64 --typed --allow-memory --optimize --debug-lines --unwind-tables \
    --factory adder invoke_roll i64,i64,i64 >target/direct-rolling.o
cc -O2 -DPRINT_ROLLING tests/typed_direct_rolling.c target/direct-rolling.o -o target/run-rolling
target/run-rolling
```

The example prints results for −10 through 20 and checks a run of
100,003 iterations. For four iterations the additions are 7, 0, 1 and 2,
giving 10. The generated caller swaps two eight-byte buffers, so this
example uses 16 bytes for captures regardless of the iteration count.

The initial and replacement factories can differ. Bind both to the
same dispatcher. For [rolling.coil](../adapters/fixtures/rolling.coil),
use roots `mixed,delayed` with `--factory seed invoke_step i64,i64,i64`
and `--factory step invoke_step i64,i64,i64`.

* `mixed` replaces a one-field closure with a two-field closure. Both
  buffers fit the larger result, including the dispatcher tag.
* `delayed` starts with two references to the same seed. For a history
  of depth `d` greater than one, the caller keeps the seed separate and
  rotates through `d + 1` replacement buffers. Here the seed needs
  16 bytes and the three replacements need 24 bytes each.

The direct path recognizes one entry, one conditional header, a single
loop body and one exit. The entry calls the seed factory once. Each
iteration constructs one replacement and shifts the history by one
position. The caller must return a scalar. Independent uses of the
original seed after initialization and branching histories are rejected.

### Return pairs directly

Use `--typed` to compile a function that returns two scalar words or
calls another Coil function returning them. For example, `values` in
[pairs.coil](../adapters/fixtures/pairs.coil) returns an integer and a
double. Its caller `reversed` exchanges the fields. To compile and test
the group on Linux x86-64, run the following after building the
[in-process host](#compile-in-process-on-linux).

```sh
roots=chosen,read_or,distance,difference,combine_pair,reversed
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/pairs.coil "$roots,check_flags,flag_or,mark_word,number_flag" \
    x86_64 --typed --optimize --unwind-tables --debug-lines >target/direct-pairs.o
cc -std=c11 -O2 tests/pairs.c target/direct-pairs.o -o target/direct-pairs
target/direct-pairs
```

Declare the result as a [two-field C struct](#return-two-scalar-words)
in source order. The target handles the return registers or hidden
Windows destination. Use `double` for a floating field and `int64_t` for
an integer or Boolean field. A Boolean field holds zero or one. A
standalone Boolean argument or result still uses `_Bool`.

The direct path uses the existing [typed interface](handoff.md) to
pass fields without allocating a tuple. Each field must be a scalar.
Pairs containing managed references and by-value pair arguments are
outside this producer's subset. The exact MIR layout matters for
options. In this example, `choice` returns the payload followed by a
presence word. If MIR releases a numeric presence word, the producer
accepts one such release in the same block as the call and requires
every callee return block to supply a literal zero or one in that field.
Other option layouts may require a different ABI.

Run `scripts/check-direct-pairs.sh --cross` to compare source and archive
inputs, link the C checks, and report Linux function sizes. The report
sums ELF function symbol sizes, excluding padding between functions
and debug and unwind tables. With Coil edge `bffb8ce` and the flags
above, the 18 functions in `pairs.coil` used 738 bytes on x86-64, 932
on Arm64 and 1,272 on RV64. The direct and format 35 paths emitted
identical function bodies on each of those targets. These measurements
apply to this fixture. They do not measure compilation time.

### Pass managed handles directly

Use `--typed` with the hooks below for reference-counted Coil source or
archives compiled with the default `--memory rc`. Supply only the hooks
needed by the selected functions and their callees. Each symbol must be
distinct. The [opaque handle contract](handoff.md#opaque-handles-18)
uses a 64-bit word (`H`) for every managed argument and result. The host
owns the object representation and provides these C functions.

| Option | Prototype | Required behavior |
| --- | --- | --- |
| `--retain-return keep` | `H keep(H h)` | Acquire one owner and return the same word |
| `--release drop` | `void drop(H h)` | Consume exactly one owner |
| `--array-len size_of` | `int64_t size_of(H h)` | Borrow a vector and return its logical element count |
| [`--array-borrow child`](#read-managed-elements-directly) | `H child(H h, int64_t index)` | Borrow an in-range managed element through the enclosing call |
| [`--array-read get`](#read-scalar-vectors-directly) | `int64_t get(H h, int64_t index)` | Borrow a vector and return one element as raw bits |
| [`--array-write put`](#write-scalar-vectors-directly) | `void put(H h, int64_t index, int64_t bits)` | Update one scalar element in a borrowed vector |
| [`--share-row share`](#replace-managed-vector-elements-directly) | `H share(H row)` | Borrow a row and return one owned copy-on-write share |
| [`--keep-text compact`](#replace-managed-vector-elements-directly) | `H compact(H text)` | Consume a string owner and return one owner, possibly for a compact copy |
| [`--array-replace put_owned`](#replace-managed-vector-elements-directly) | `void put_owned(H vector, int64_t index, H child)` | Borrow the vector, consume one child owner and release the old element |
| [`--array-new make`](#allocate-scalar-vectors-directly) | `H make(const uint64_t *words, int64_t count, int64_t storage)` | Copy the elements and return one owned vector, or zero on failure |

The hooks must return normally. These ordinary C calls have no implicit
runtime context. Use wrappers if your runtime needs one. In particular,
`coil_native_rc` takes three arguments and cannot be passed directly as
`keep` or `drop`. For the context-first runtime ABI, see
[the archive runtime path](#retain-through-coils-native-runtime).

A regular entry borrows its managed inputs for the duration of the call.
A compiler-generated `$own` entry consumes one owner per managed parameter.
When two such arguments alias, provide two independent owners. A managed
result transfers one owner to the caller. Release it once when finished.
For example, `pick_items` retains the selected vector, while
`pick_items$own` releases the unselected vector and transfers the other
reference directly.

After [building the host](#build-and-try-the-rust-host), run this
[example](../adapters/fixtures/direct_handles.coil) on x86-64 Linux.
Quote the function list to preserve the dollar sign.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_handles.coil 'relay_handle,handle_fits,pick_items,pick_items$own,combined_length' \
    x86_64 --typed --retain-return test_retain --release test_release \
    --array-len test_length --optimize --debug-lines --unwind-tables >target/direct-handles.o
cc -std=c11 -O2 tests/direct_handles.c target/direct-handles.o -o target/direct-handles
target/direct-handles
```

The [test host](../tests/direct_handles.c) uses opaque tokens and checks
both aliasing and independent owners. In `combined_length`, two
conditionals choose borrowed vectors. The first choice remains live
across the second. Both length queries run without retains or releases,
even when both inputs refer to the same vector.

A managed phi node can join borrows. Each incoming argument must
be a borrow, including on loop backedges. The direct path also supports
unconditional releases, retains immediately before returning the same
reference, and calls forwarding managed arguments or results.
For branches that retain a selected vector, see
[temporary owners](#use-a-temporary-vector-owner). Guarded reference
counts remain unsupported. For exception cleanup see
[throwing hooks](#release-handles-when-a-hook-throws). A missing hook fails
compilation before any object is written.

Run `scripts/check-direct-handles.sh --cross` to also exercise a mixed
link against the real Coil runtime on x86-64 Linux and run token checks
under AArch64 and RV64 QEMU. The [test bridge](../tests/direct_handles_bridge.S)
depends on the toolkit's private entry convention and assumes a single
active context.

### Allocate scalar vectors directly

Use `--array-new SYMBOL --allow-memory` with `--typed` to return a fresh
vector literal. The [example](../adapters/fixtures/direct_arrays.coil)
includes two branches that allocate different lengths. On x86-64 Linux
after [building the host](#build-and-try-the-rust-host), run

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_arrays.coil \
    int_array,double_array,bool_array,byte_array,choose_array,empty_array,single_array \
    x86_64 report --typed --array-new test_array --allow-memory \
    --optimize --debug-lines --unwind-tables >target/direct-arrays.o
cc -std=c11 -O2 tests/direct_arrays.c target/direct-arrays.o -o target/direct-arrays
target/direct-arrays
```

The [test allocator](../tests/direct_arrays.c) checks word order and
contents. Replace it with a runtime function matching the prototype
above. The pointer is null for an empty vector. Otherwise it points to
`count` consecutive eight-byte words aligned to eight bytes on the
caller's stack. Copy them before returning. The pointer expires when
the constructor returns. All temporary buffers share the target's
[frame budget](memory.md#local-stack-storage) with locals and spills.

| Storage | Element types | Input to the allocator |
| --- | --- | --- |
| 1 | `int`, `float` | 64-bit integer or IEEE double bits |
| 3 | `bool`, `byte` | One word per element. Pack the low byte. Booleans are zero or one |
| 5 | `float32` | Double bits after Coil's explicit single-precision rounding. The runtime can pack them into four-byte elements |

On success the allocator returns a nonzero handle with **one owner**.
The generated function transfers that owner directly to its caller.
The [Coil runtime test wrapper](../tests/direct_handles_runtime.c)
invokes the native allocator and retains the new object once. No separate
`--retain-return` binding is needed for these constructors.

Zero signals failure. With the optional positional `report` above, the
generated function calls `report(0, site)` with the allocation's MIR
destination ID. A native trap follows if the reporter returns or is
omitted. With `--debug-lines`, the allocation call, report and trap
share the literal's source location when available.

The direct producer recognizes a final array allocation, unconditional
retain and return of the same handle. Intermediate arrays, reference
elements and implicit panic cleanup remain unsupported here. Use
`scripts/check-direct-handles.sh --cross` for the real runtime comparison
and failure injection tests.

### Read scalar vectors directly

Pass both `--array-len` and `--array-read` with `--typed` to read scalar
elements from a borrowed vector. The host supplies both hooks. The
generated code never dereferences the handle, so these reads need no
`--allow-memory` grant. On x86-64 Linux, run this example after
[building the host](#build-and-try-the-rust-host).

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/samples.coil read_int,read_float,read_bool,read_byte,read_pair \
    x86_64 report --typed --array-len test_length --array-read test_read \
    --optimize --debug-lines --unwind-tables >target/direct-reads.o
cc -std=c11 -O2 tests/direct_reads.c target/direct-reads.o -o target/direct-reads
target/direct-reads
```

The [test runtime](../tests/direct_reads.c) uses a token and a small
array. In your runtime, return a nonnegative element count from the
length hook. Keep the vector live and its length stable through the
read. The read hook receives an in-range index and returns the element
as a 64-bit word. Return integers unchanged, bytes zero-extended,
Booleans as zero or one and floating values as IEEE double bits.
The generated function converts the word to the declared scalar result.
For managed elements, use [a borrowed child handle](#read-managed-elements-directly).

Every read uses a [bounds check](handoff.md#bounds-checks-113), including
reads marked unchecked in Coil MIR. A failing check skips the read,
reports reason 5 and the MIR destination ID to the optional reporter,
then traps if it returns. For example, `read_pair` checks each index
in order and only checks signed addition after both reads succeed.
With `--debug-lines`, the length call, bounds failure and read point
to the indexing expression. Each check requires that no owner needs
cleanup on its failure path.

### Read managed elements directly

Use `--array-borrow` and `--array-len` for vectors of strings or
vectors. Add `--array-read` for scalar elements and `--retain-return`
when returning a managed element. The generated function checks each
index before calling the corresponding hook.

For example, `cell(rows, i, j)` borrows row `i` and reads its scalar
element `j`. Neither operation changes the reference count. In contrast,
`read_row(rows, i)` retains the row once before returning it. The caller
must eventually release that owner. A failing index traps with reason 5
before the invalid access or retain.

Follow the [projection lifetime rules](handoff.md#borrowed-projections-114).
Keep each borrowed child valid until the generated function returns.
A loop may reuse the same row handle across many calls. Avoid replacing
or freeing a row through an alias during that time. A local owner cannot
serve as a projection source.

Run the [nested vector fixture](../adapters/fixtures/elements.coil) on
x86-64 Linux after [building the host](#build-and-try-the-rust-host).

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/elements.coil \
    read_text,read_row,cell,size_row,deep,name_at,adjacent,last_cell,across,head_or,pick_column,probe_row \
    x86_64 report --typed --array-len test_length --array-borrow test_borrow \
    --array-read test_read --retain-return test_retain --optimize --debug-lines \
    --unwind-tables >target/direct-elements.o
cc -std=c11 -O2 tests/direct_elements.c target/direct-elements.o -o target/direct-elements
target/direct-elements
```

### Use a temporary vector owner

Coil sometimes retains a row on each incoming branch and releases the
selected row after a length query or scalar read. Use `--retain-return`
and `--release` together with the vector hooks. The retain hook must
acquire one owner and return the same handle. It can run before a branch
joins as well as before a function returns.

For example, the [fixture](../adapters/fixtures/direct_owned.coil)
selects between two rows in `choose_row` and between a row and a
fallback argument in `mixed_row`. Only the chosen branch runs.
After [building the host](#build-and-try-the-rust-host), try this
on x86-64 Linux.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_owned.coil choose_row,mixed_row,measure,pick_double,pick_flag \
    x86_64 report --typed --array-len test_length --array-borrow test_borrow \
    --array-read test_read --retain-return test_retain --release test_release \
    --optimize --debug-lines --unwind-tables >target/direct-owned.o
cc -std=c11 -O2 tests/direct_owned.c target/direct-owned.o -o target/direct-owned
target/direct-owned
```

The [test runtime](../tests/direct_owned.c) checks the order of every
hook. For `measure`, an invalid outer index traps before a retain.
After selecting a row, the code retains it, checks the inner index,
reads the scalar and releases the row. An invalid inner index skips the
read and releases the row **before** calling the optional reporter
with reason 5 and the indexing instruction's MIR destination. If the
reporter returns, execution traps.

The compiler checks that the normal release and cleanup handler refer
to the same saved owner. It accepts a single retained row at a terminal
merge or [a share of a returned row](#read-a-row-returned-by-a-function).
Hooks must return normally. Unwind tables support stack inspection but
do not run destructors for exceptions thrown by hooks.

### Borrow a selected row

The in-process host can omit the temporary owner when every branch
selects a borrowed parameter or a row indexed directly from one, and
the function immediately returns its length or a scalar element.
Enable `--typed --optimize --borrow-joins` only if the caller keeps
these handles valid through the call and the runtime can skip a matched
retain and release without observable effects. Leave the option off for
hooks that log ownership events, can fail during retention, or depend
on the temporary reference count.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_owned.coil choose_row,mixed_row,measure,pick_double,pick_flag \
    x86_64 report --typed --optimize --borrow-joins --array-len test_length \
    --array-borrow test_borrow --array-read test_read --debug-lines --unwind-tables \
    >target/direct-borrow-joins.o
cc -std=c11 -O2 tests/direct_borrow_joins.c target/direct-borrow-joins.o -o target/direct-borrow-joins
target/direct-borrow-joins
```

Both indices still have bounds checks. On failure the reporter receives
the same reason and site. There is no temporary owner to release.
The adapter validates the original cleanup and uses ordinary borrowed
block parameters, so this requires no new target support.

Keep the ownership hooks for any other functions in the group.
Owning variants, rows returned by a call, intervening helper calls,
and groups using `--try-row-len` or `--try-row-read` keep their ownership
paths. Run `scripts/check-borrow-joins.sh --cross` to exercise the Linux
targets and verify these fallbacks. On x86-64 Linux,
`scripts/check-borrow-joins-runtime.sh` compares the example against
native and Wasm execution and checks the runtime hook counts.

### Read a row returned by a function

Use `--share-row` and `--release` when a helper returns an owned vector
and its caller needs a length or a scalar element. The helper may also
need `--array-borrow` and `--retain-return` to acquire its result.

In the [example](../adapters/fixtures/direct_returned.coil),
`returned_at(rows, i, j)` calls `fetch_row(rows, i)` and reads element
`j`. The two indices have separate failure sites.

1. The helper checks `i` before borrowing and retaining the row. If
   that check fails, the caller never receives an owner.
2. The caller passes the returned row to `--share-row`. Acquire one
   owner of a copy-on-write share, copying if the row is pinned. The
   caller then releases the original. Even if both handles have the
   same bits, these are independent owners.
3. The caller checks `j` against the share's length. On success it reads
   the scalar and releases the share. On failure it releases the share
   before reporting reason 5 and trapping.

Run this example on x86-64 Linux after [building the host](#build-and-try-the-rust-host).
The direct producer includes `fetch_row` automatically. The
[test runtime](../tests/direct_returned.c) exercises both equal and
distinct handles.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_returned.coil returned_size,returned_at,returned_first \
    x86_64 report --typed --array-len test_length --array-borrow test_borrow \
    --array-read test_read --retain-return test_retain --share-row test_share \
    --release test_release --debug-lines --optimize --unwind-tables >target/direct-returned.o
cc -std=c11 -O2 tests/direct_returned.c target/direct-returned.o -o target/direct-returned
target/direct-returned
```

The final read can use an index literal, a previously computed integer
or the result of a supported scalar helper.

### Handle a failed row share

Use `--try-share-row try_share` in place of `--share-row` if acquiring a
share can fail, for example when a pinned row requires a copy. The
two options are mutually exclusive. The C signature is
`int64_t try_share(int64_t source)`. The hook borrows the source and
must return normally.

* Return a nonzero handle to transfer one new owner. Returning the
  source handle is valid if you acquired a second owner of that row.
* Return zero on failure. Leave the source valid and transfer nothing.
  A runtime that uses zero as a valid handle must remap that handle
  before using this hook.

On failure the generated code skips the length query, read or store.
It releases the original owner for a returned row. A borrowed
replacement releases neither input. A consuming replacement releases
the source and then the destination. The original slot stays unchanged.
After cleanup the optional reporter receives reason 0 and the MIR
destination of the retain instruction for the share. A trap follows if
the reporter returns or is absent.

The next example enables all three fallible hooks. To test failed
shares during replacement, run `scripts/check-direct-try-replace.sh`.

### Handle a failed row length or read

Use either or both of these optional hooks with `--typed` for the final
length or scalar read of an owned row. This includes a retained row
selected at a join. The outer vector still uses `--array-len` and
`--array-borrow`. Each new hook overrides its ordinary counterpart
only for the corresponding owned operation.

```c
#include <stdint.h>
typedef struct { int64_t value, status; } RowRead;
int64_t try_length(int64_t row);
RowRead try_read(int64_t row, int64_t index);
```

* `--try-row-len try_length` returns a nonnegative count or a negative
  value on failure. A failure skips the bounds check and the read.
* `--try-row-read try_read` receives an in-range index. Return a
  [scalar word](#read-scalar-vectors-directly) with status zero.
  Any nonzero 64-bit status signals failure. Initialize both fields
  even on failure, for example by returning `(RowRead){0, -1}`.
  This leaves every bit pattern available for successful values.

Both hooks borrow the row. Do not release it or let an exception escape
from the hook. The generated code releases the owner once on success
or failure. On failure it then calls the optional reporter with reason
0 and the MIR destination of the length or index operation. An invalid
index still reports reason 5. Execution traps if the reporter returns
or is absent.

Build the [sample runtime](../tests/direct_try_row.c) on Linux x86-64
after [building the host](#build-and-try-the-rust-host).

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_returned.coil returned_size,returned_at,returned_first \
    x86_64 report --typed --array-len test_length --array-borrow test_borrow \
    --retain-return test_retain --try-share-row try_share --release test_release \
    --try-row-len try_length --try-row-read try_read \
    --debug-lines --optimize --unwind-tables >target/try-row.o
cc -std=c11 -O2 tests/direct_try_row.c target/try-row.o -o target/try-row
target/try-row
```

Run `scripts/check-direct-try-row.sh` to inject failures. For C++ on
Linux x86-64, the [exception test](../tests/direct_live_unwind.cpp)
catches inside each hook, saves the exception and rethrows it from
the reporter after cleanup. Build with `--unwind-tables` for this use.
In a concurrent or reentrant runtime, store pending exceptions per
invocation. The test uses a single active invocation.

### Keep a row alive across scalar calls

In [direct_live.coil](../adapters/fixtures/direct_live.coil), `live_at`
reads `fetch_row(rows, i)[flip(j)]`. Coil acquires the row before calling
`flip`. The helper toggles the low bit of the index. `live_twice` calls
it twice, passing the first result into the second call. `live_join`
chooses between two borrowed rows and retains the selected row before
computing the index.

Run on x86-64 Linux after [building the host](#build-and-try-the-rust-host).

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_live.coil live_at,live_twice,live_join x86_64 report \
    --typed --array-len test_length --array-borrow test_borrow --array-read test_read \
    --retain-return test_retain --share-row test_share --release test_release \
    --optimize --debug-lines --unwind-tables >target/direct-live.o
cc -std=c11 -O2 -DPRINT_LIVE tests/direct_live.c target/direct-live.o -o target/run-live
target/run-live
```

The [test runtime](../tests/direct_live.c) prints `42`, `-7` and `9`.
It checks that exactly one owner is live when the row is read. The
generated code releases that owner after a successful read or before
calling the bounds failure reporter. The scalar calls require no extra
retains or releases.

The direct path accepts consecutive calls to scalar functions
between saving the owner and the final length query or element read.
Each helper must take scalar arguments and return one scalar. Supported
operations include constants, integer bitwise operations, integer and
Boolean comparisons, and forward branches that return on every path.
Helpers cannot receive the row or its saved address. Loops and memory
accesses inside a helper remain unsupported.

### Use a floating-point index calculation

A helper can call other scalar helpers with I64, Boolean or F64 parameters
and results. The adapter checks the entire call graph for matching
signatures, recursion and operations that could fail. When every helper
returns normally, the generated program computes the index once and
keeps the row live until the read or its bounds check fails.

For example, [guard_floating](../adapters/fixtures/live_num.coil) calls
`floating_index(x, scale)` while a row is live. That helper calls
`floating_product(x, scale)`, which returns an F64. For `x = 2.5` and
`scale = 1.5`, the product is 3.75 and the read uses index 3. A NaN
product compares false against zero and converts to index 0. Positive
infinity saturates to the largest I64, so the caller releases the row
and reports bounds failure at the read.

Supported floating operations include addition, subtraction, multiplication,
division, negation, comparisons, `sqrt`, rounding to F32, `f32_bits` and
`f32_from_bits`. Conversions between F64 and I64 use Coil's ordinary
numeric cast semantics. Floating power and remainder require external
math calls and are excluded.

You can mix floating-point work and checked integer arithmetic in one
helper when the caller can predict every integer check using just integers
and Booleans. This applies to both operands and the branches that lead to
the check, including inside nested calls. Floating-point operations run
only in the original helper, so predicting cleanup never repeats them.

For example, [mixed_index](../adapters/fixtures/live_num.coil) checks the
sum before converting it to a float.

```coil
fn floating_product(float x, float scale) -> float {
    return x * scale;
}

fn mixed_index(int a, int b, float scale) -> int {
    let sum = a + b;
    return floating_product(sum as float, scale) as int;
}

fn main() {
    if mixed_index(5, 2, 0.5) != 3 {
        raise "unexpected index";
    }
}
```

With `a = 5`, `b = 2` and `scale = 0.5`, the index is 3. With
`a = 9223372036854775807` and `b = 1`, addition fails even when
`scale` is zero. The row is released before the helper reports overflow.
A valid sum can still produce an invalid index after scaling. In that
case the caller reports a bounds failure at the read.

A floating-point branch can also precede a checked sum. In
[`joined_index`](../adapters/fixtures/live_num.coil), both branches pick
a scale and then reach the same `a + b`. The caller checks for overflow
using only `a` and `b`. The helper computes the scale once and uses it
after the sum. An enclosing integer condition still controls whether the
sum runs. If a floating-point branch can skip the sum or selects one of
its operands, the adapter rejects the helper.

The same fixture includes a rejected example, `dependent_index`.
Its checked sum `(x as int) + bias` depends on a floating-point conversion.
When the conversion can legally run before acquiring the row, pass the
converted integer to the helper instead. Preserve the evaluation order
of calls, reads and potentially failing operations.

Run `scripts/check-live-num.sh --cross` to check the calls and release
order on Linux, including when sharing a row returns the original handle.

### Check arithmetic while a row is live

A scalar helper can combine checked I64 operations with conditional
branches, early returns and nested joins. Operands may be parameters,
integer literals or results of earlier operations. For example, `guard_add` in
[direct_guards.coil](../adapters/fixtures/direct_guards.coil) calls
`fetch_row(rows, 0)[checked_add(a, b)]`. Use the same ownership hooks
as for a direct row read. No additional runtime entry is required.

| Helper operation | Failure before the read |
| --- | --- |
| Addition, subtraction, multiplication, negation | Signed overflow (reason 1) |
| Division | Signed overflow (1) or zero divisor (2) |
| Remainder | Zero divisor (2). The minimum I64 modulo −1 is zero. |
| Left or right shift | Count outside 0 through 63 (4) |
| Integer power | Negative exponent (3) or signed overflow (1) |

Integer `&`, `|` and `^` can be mixed with these operations. The caller
checks the expression using nontrapping arithmetic and releases the row
before the call if an operation on the selected path will fail. The original helper runs
once and reports the first failing operation at its own source location
and MIR site. Otherwise the row stays live through the call. A valid
arithmetic result outside the row still reports bounds failure (5) at
the caller’s index expression.

For `guard_pow(rows, base, exponent)`, the helper evaluates
`base ** exponent` to choose a row index. The caller predicts failure
using nontrapping operations. It checks a literal exponent with only
the products needed for that exponent. A variable exponent takes a
bounded sequence of six squaring steps and six conditional products.
For a literal base of −1, 0 or 1, no product checks are needed.
At 64 or above, only bases −1, 0 and 1 can fit. The guard keeps the low
six bits and sets bit 6 for these exponents, preserving parity and the
distinction between a zero exponent and a positive one. The helper
still receives the original arguments.

| Base | Exponent | Outcome |
| --- | --- | --- |
| 0 | 0 | Read index 1 |
| 0 | 64 | Read index 0 |
| 1 | −1 | Release before reporting negative exponent at the power |
| 2 | 63 | Release before reporting overflow at the power |
| −2 | 63 | The result fits I64. The caller rejects the negative index at the read. |

In `guard_pow_add`, a base of 3 selects a branch that returns 2 without
evaluating the power. Even a negative exponent on that path leaves the
row live. For other bases the helper adds one to the power. With the
maximum signed I64 and exponent 1, the addition reports overflow at its
own site.

Use `prelude::num` operations `wrapping_add`, `wrapping_sub`, `wrapping_mul`
and `wrapping_neg` for intentional wraparound. The caller can also follow
branches controlled by `mul_fits(a, b)`, which checks whether the signed
product fits in I64. In [numeric_index](../adapters/fixtures/live_num.coil)
both branches compute a wrapping offset and then add a bias. Only the
ordinary addition can overflow and trigger cleanup. Run
`scripts/check-live-num.sh --cross` after building the in-process driver
to exercise both branches with shared and distinct rows on Linux.

For example, `guard_sum_mul` computes the index `(a + b) * b`.
With `a = 9223372036854775807` and `b = 2`, addition fails first.
With `a = 4611686018427387904` and `b = 2`, addition succeeds and
multiplication fails. Both cases release the row exactly once before
the reporter runs.

For a branching example, `checked_early` returns `a + 1` when `b == 0`
and `a / b` otherwise. With `a = 0` and `b = 0`, the caller reads
index 1. The unselected division by zero cannot trigger a release or
a trap. In `checked_nested`, the selected branch supplies a value to
a final multiplication. Overflow in that multiplication is reported
at its own site.

Helpers can call other helpers directly. For example, `checked_pipeline`
calls `checked_div(a, b)`, passes its result to `checked_sum_mul` and
subtracts `a`. A division failure is reported inside `checked_div`,
with `checked_pipeline` still on the stack. In `checked_route(1, 0)`
the zero branch calls only `checked_mul(1, 2)`, so the index is 2.

A helper can also return a Boolean. For example, `checked_predicate(a, b)`
calls `checked_less(a, b)` to test `a + 1 < b`. It returns `a / b` when
true and `a - b` otherwise. With `(1, 0)` only the subtraction runs.
With `(9223372036854775807, 0)` the addition fails in `checked_less`
before either branch runs.

Nested calls can pass and return floating-point values subject to the
[dependency rules above](#use-a-floating-point-index-calculation).
You can combine predicates using Boolean equality, negation,
bitwise AND and OR, or use a predicate to select an integer value.
Keep the call graph acyclic. To bound compiler memory for repeated
calls, the host rejects plans that copy more than 65,536 arithmetic
and control steps across nested calls for one outer helper. A call graph
proven to return normally needs no such plan. The adapter visits each
reachable body once for that proof, even for repeated calls.

Run the [test caller](../tests/direct_guards.c) on Linux x86-64 after
[building the host](#build-and-try-the-rust-host).

```sh
roots=guard_add,guard_sub,guard_div,guard_rem,guard_left,guard_right,guard_mul
roots="$roots,guard_sum_mul,guard_div_rem,guard_rem_add,guard_shifts,guard_early,guard_nested,guard_pipeline,guard_route,guard_predicate"
roots="$roots,guard_pow,guard_pow_add"
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/direct_guards.coil "$roots" x86_64 report --typed \
    --array-len test_length --array-borrow test_borrow --array-read test_read \
    --retain-return test_retain --share-row test_share --release test_release \
    --optimize --debug-lines --unwind-tables >target/direct-guards.o
cc -std=c11 -O2 tests/direct_guards.c tests/write_report.S target/direct-guards.o -o target/run-guards
target/run-guards
```

A successful run exits silently. To test trap reasons and release order,
run `scripts/check-direct-guards.sh`. Several consecutive calls can each
contain multiple checks. Every path must return the declared result type.
The final row index must be I64. The direct path supports acyclic control
flow and joins of I64 and Boolean values. Loops and recursive calls
remain unsupported here. Add `--cross` to exercise the same retained
and copied rows on AArch64 and both RISC-V profiles under QEMU.

For an unwind test on Linux x86-64, run `scripts/check-direct-live.sh`
with a C++17 compiler available. The [test reporter](../tests/direct_live_unwind.cpp)
throws after the generated code releases the last row owner. The caller
catches the exception and reads the same row again. The cube variant
tests overflow in both the first and second calls. Cubing 128 succeeds,
then cubing that result overflows. This requires `--unwind-tables`.
Keep ordinary runtime hooks nonthrowing. Unwind tables
describe the stack frames but do not release an owner if a hook throws
while the owner is still live.

### Write scalar vectors directly

Provide `--array-len` and `--array-write` for stores. Include
`--array-read` if a function also reads elements, as in this swap
example for x86-64 Linux.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/writes.coil write_int,write_float,write_bool,write_byte,swap \
    x86_64 report --typed --array-len test_length --array-read test_read \
    --array-write test_write --optimize --debug-lines --unwind-tables >target/direct-writes.o
cc -std=c11 -O2 tests/direct_writes.c target/direct-writes.o -o target/direct-writes
target/direct-writes
```

The caller must supply a live vector that permits mutation. The write
hook receives an in-range index and one element in the same word format
as [reads](#read-scalar-vectors-directly). Update that element synchronously
and leave the handle and length valid. The runtime controls storage and
any widening. No retain or release is needed for these scalar elements.
The hook returns void. A Coil assignment expression still yields its
original typed value. The example functions return Coil unit (a zero word).

Each store checks bounds before invoking the hook. Failure reports the
same reason and site convention as reads. Earlier effects remain visible.
In `swap`, both reads precede both writes, so an invalid second index
leaves the vector unchanged. Use `--array-write` only for scalar stores
without ownership transfer. For a minimal host implementation, see
[direct_writes.c](../tests/direct_writes.c).

### Replace managed vector elements directly

Use `--array-replace` with `--array-len` and `--release` for a single
assignment of a vector row or string to an indexed slot. The generated
entry takes three arguments, `(H vector, int64_t index, H value)`, and
returns zero for Coil unit. Supply a live vector that permits mutation.
The vector must keep its length through the store. Any
[borrowed projections](handoff.md#borrowed-projections-114) must remain
valid through their enclosing calls, even if an alias updates a slot.

| Entry | Caller supplies | Preparation before checking the index |
| --- | --- | --- |
| `replace` | Borrowed vector and row | `--share-row` acquires one owner of a shareable row, copying a pinned row if needed |
| `replace$own` | One owner of the vector and one of the row | Acquire the share, then release the incoming row owner |
| `write_text` | Borrowed vector and string | `--retain-return` acquires a temporary owner and `--keep-text` consumes it, returning one owner |

The ordinary preparation hooks must return a valid owner. They may
return the same handle or a different one. For rows, use
[`--try-share-row`](#handle-a-failed-row-share) if preparation can fail.
For strings, keep the original buffer or copy a small view according
to the host’s retention policy. Use [`--try-keep-text`](#handle-failed-string-compaction)
if the copy can fail. All preparation hooks must return normally.

On success the replacement hook takes the prepared owner. Install it
and release the previous slot owner exactly once, even for equal handles.
If an existing runtime store acquires its own reference, release the
prepared owner inside the wrapper after the store. See the
[Coil runtime bridge](../tests/direct_handles_runtime.c).

On a bounds failure, the replacement hook never runs. The generated code
releases the prepared owner before reporting reason 5 and the MIR store
destination. The consuming entry also releases the vector owner, after
the store on success or before the prepared owner on failure. The
original slot is unchanged on failure. Execution traps if the reporter
returns.

After [building the host](#build-and-try-the-rust-host), run these
examples on x86-64 Linux. The [test runtime](../tests/replacement.h)
exercises distinct and aliased values, with and without copying.

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/nested.coil 'replace,replace$own' x86_64 report --typed \
    --array-len test_length --array-replace test_replace --share-row test_share \
    --release test_release --debug-lines --optimize --unwind-tables >target/direct-replace.o
cc -std=c11 -O2 tests/direct_replace.c target/direct-replace.o -o target/direct-replace
target/direct-replace

target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/text_rows.coil write_text x86_64 report --typed \
    --array-len test_length --array-replace test_replace --keep-text test_keep \
    --retain-return test_retain --release test_release --debug-lines --optimize \
    --unwind-tables >target/direct-keep.o
cc -std=c11 -O2 tests/direct_keep.c target/direct-keep.o -o target/direct-keep
target/direct-keep
```

The producer accepts the complete single-block Coil preparation, store
and cleanup sequences for these entries. It rejects arbitrary host
calls, uniqueness assertions and mismatched cleanup records.

### Handle failed string compaction

Use `--try-keep-text try_keep` in place of `--keep-text` when preparing
a string for a managed vector slot can fail. Keep `--retain-return` so
the runtime receives a temporary owner independent of the caller’s
borrow. The two keep options are mutually exclusive.

The hook has C signature `int64_t try_keep(int64_t retained)`.
It follows the [conditional transfer contract](handoff.md#fallible-handle-calls-19).

| Hook result | Runtime responsibility | Generated code |
| --- | --- | --- |
| Same nonzero handle | Transfer the retained owner unchanged | Check bounds and transfer the owner to the slot on success |
| Different nonzero handle | Consume the retained input and return one owner of the new string | Check bounds and transfer the new owner on success |
| Zero | Leave the retained input valid | Release the input, skip the length query and store, then report reason 0 at the keep operation |

If preparation succeeds but the index is invalid, the generated code
releases the prepared owner and reports reason 5 at the store. Both
failures leave the slot unchanged, even when it already holds the source
string. A trap follows if the reporter returns or is absent.

Run this example on Linux x86-64 after [building the host](#build-and-try-the-rust-host).

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/text_rows.coil write_text x86_64 report --typed \
    --array-len test_length --array-replace test_replace --try-keep-text try_keep \
    --retain-return test_retain --release test_release --debug-lines --optimize \
    --unwind-tables >target/direct-try-keep.o
cc -std=c11 -O2 tests/direct_try_keep.c target/direct-try-keep.o -o target/direct-try-keep
target/direct-try-keep
```

Run `scripts/check-direct-try-keep.sh` to inject failures. The
[C++ example](../tests/direct_keep_unwind.cpp) catches an exception
inside the hook and returns zero. The reporter rethrows the saved
exception after cleanup. Run `scripts/check-direct-keep-unwind.sh` on
Linux x86-64 to check that the caller can reuse the vector after catching
the exception. In this mode keep exceptions inside the hook until the
reporter runs.

### Release handles when a hook throws

On Linux x86-64, AArch64 and RV64, add `--cleanup-on-unwind` to a typed
build with `--unwind-tables` and `--release SYMBOL`. For example, after
[building the host](#build-and-try-the-rust-host), run

```sh
target/archive-build/debug/armature-inprocess --source --root ../coil-stdlib/src \
    adapters/fixtures/text_rows.coil write_text x86_64 report --typed \
    --array-len test_length --array-replace test_replace --try-keep-text try_keep \
    --retain-return test_retain --release test_release --debug-lines --optimize \
    --unwind-tables --cleanup-on-unwind >target/throwing.o
c++ -std=c++17 -O2 tests/direct_cleanup.cpp target/throwing.o -o target/throwing
target/throwing
```

If `try_keep` throws, it must leave the retained input valid. The generated
caller releases that input. If `test_length` throws after preparation
succeeds, the caller releases the prepared handle instead. Both paths
resume the same exception without invoking the trap reporter. A zero
return from `try_keep` still takes the explicit failure path.

The release hook must never throw. An unconditional owner transfer makes
the callee responsible even if it throws. See the
[typed ownership contract](handoff.md#handle-cleanup-on-unwind-122)
for restrictions. Run `scripts/check-direct-cleanup.sh --cross` with
QEMU user mode and the AArch64 and RV64 Linux cross-C++ toolchains to
exercise all three targets.

### Use captured bodies in a Rust driver

A host that already owns Coil compiler bodies can skip the outer archive.
See [bridge.rs](../adapters/archive/src/bridge.rs). Create one
`Backend::new()?` per attached host thread. Call
`backend.compile(&bodies, &ids, &scopes, target, handler, optimize, tables)`
with a closed group of optimized bodies, the producer's body ID map and
its inline scopes. For the direct scalar path use
`backend.compile_typed(&bodies, debug.as_ref(), target, handler, optimize, tables)`
where `debug` is an `Option<common::ProgramDebug>` and `handler` is the reporter name or `""`. Both methods return `Result<Vec<u8>, String>`. The bridge
releases each result handle after copying
its bytes or diagnostic. Drop the backend on the same thread. Keep that
runtime attached and avoid concurrent calls or nesting other runtimes.

For source breakpoints, call
`backend.compile_debug(&bodies, &ids, &debug, target, handler, optimize, tables)`
instead. Pass the matching full `common::ProgramDebug` from the archive or
`pipeline.program_debug_full()`. This supplies both scopes and locations.

### Call the library from C

Only `scripts/build-adapter-library.sh` is necessary for a C host. This produces
`target/adapter/libarmature.so` and the generated `target/adapter/armature.h`. The library
build enables pointer access to copy host buffers. Compiled input receives
no raw-memory or runtime bindings through this interface. The input
pointer must cover the supplied positive byte count for the duration of
the call. String arguments must be valid NUL-terminated UTF-8 strings.
Use `""` for direct traps. The names must be comma-separated, nonempty
and in the exact order of the encoded bodies.

```c
#include "armature.h"
#include <stdio.h>
#include <stdlib.h>

// Call between coil_runtime_new() and coil_runtime_free(rt).
int emit(void *section, int64_t size, FILE *file) {
    coil_handle h = armature_compile_v1("x86_64", "sum", section, size, "", 3);
    if (!h) return 0;
    int64_t n = armature_size_v1(h);
    int ok = 0;
    if (n > 0) {
        void *bytes = malloc((size_t)n);
        if (bytes && armature_copy_v1(h, bytes, n) == n)
            ok = fwrite(bytes, 1, (size_t)n, file) == (size_t)n;
        free(bytes);
    } else {
        const char *why = armature_error_v1(h);
        if (why) fprintf(stderr, "%s\n", why);
    }
    coil_handle_release(h);
    return ok;
}
```

Link with `cc host.c -Itarget/adapter -Ltarget/adapter -larmature -Wl,-rpath,"$PWD/target/adapter"`.
A host that only sends typed words should use the [typed library](handoff.md#build-a-host) instead.
The last argument to `armature_compile_v1` is a bitmask. Bit 0 enables
the optional graph optimizations. Bit 1 requests unwind tables. Other
bits are rejected. Targets and ABI classification use the same object
writers as the CLI. This interface supports standalone groups and a trap
handler. Use the archive driver for imports, managed runtime bindings,
or startup.

For line tables call `armature_compile_debug_v1` with the same arguments
and one additional NUL-terminated UTF-8 string. Pass the source map
contents directly. The library reads the string only during compilation
and never opens the named files. Each row has five tab-separated fields
and ends with a newline. For example, these C string literals describe
an entry and a call in the first selected body.

```c
"0\t-1\t18\t13\tadapters/fixtures/group.coil\n"
"0\t6\t19\t12\tadapters/fixtures/group.coil\n"
```

The first field is the zero-based body index in the supplied section.
The second is `-1` for entry or the original MIR result ID for a site.
The remaining fields give the one-based line and column and the file
path. Avoid tabs and line breaks in paths. At least one row must match
an emitted location. Both entry points follow the same ownership rules.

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

[tests/library.c](../tests/library.c) shows repeated compilation, buffer
ownership and shutdown. Run `scripts/check-library.sh` after building
both the archive driver and the in-process host to compare emitted objects.

## Binary MIR from a compiler driver

With `adapters`, `interface` and `src` on the module search path, call
`coil::section::import_section(section, name, handler)`. It consumes
a `Vec<byte>` containing a single-body native MIR section, the exact
function name and a handler symbol (`""` for direct traps). It returns
`Result<Graph, string>`. The graph already contains the arithmetic
guards. Apply optional graph transforms, then choose a backend. The
decoder reads the type table in place and translates operands directly
into graph nodes without printing or parsing instructions.

For a group of functions, call
`coil::section::import_group(section, names, handler)`. Supply the
`Vec<string>` of exact function names in section order. The result is
`Result<Vec<Graph>, string>` in the same order. Resolve each graph's
definition under its matching name in one [ELF module](modules.md).
The reader checks that every direct call targets a definition in the
group and that all argument and result widths agree. Forward calls,
backward calls and recursion use the callee's entry label. The separate
body ID cannot bind a call. A handler, if present, must have a distinct
name and is the only external dependency for this API. For other
providers, use [typed imports](#link-a-second-object-or-c-helper).

A driver using Coil's `compiler/src/mir/archive.rs` can encode one or more
optimized `NativeBody` values with their body ID map and inline scopes. Send
the resulting `CNMIR` bytes unchanged. The reader accepts **format 35**
and rejects other versions. Supply a verified body with entry block zero,
scalar arguments and a scalar, [two-word](#return-two-scalar-words) or
[larger flattened result](#return-three-to-sixteen-scalar-words).
The inner name must match the
public key after removing an applicable owning suffix and any
[fixed overload or simple specialization suffix](#compile-selected-functions-from-a-coil-archive).
It supports the integer, floating-point, Boolean, phi and select operations
described above, including the [numeric intrinsics](#numeric-intrinsics).
[Explicit dispatchers](#dispatch-function-parameters)
support indirect calls through incoming function parameters. General
heap operations and cleanup pads need separate runtime support.
For source-level diagnostics, opt into [trap locations](#report-source-locations-for-traps).

To try the file-based driver on an actual compiler fixture, run from
the repository root with the usual toolkit and standard library installed.

```sh
scripts/check-adapter.sh
scripts/check-sections.sh
target/test-section aarch64 series target/series.cnmir > target/series-arm.o
target/test-section riscv64 divide target/divide.cnmir report > target/divide-rv.o
readelf -rW target/divide-rv.o
target/test-section x86_64 weighted_pick,weighted_total,bump_base target/group.cnmir > target/calls.o
readelf -rW target/calls.o
```

The first script builds reference objects. The second packages
`adapters/native.coil`, compiles the fixtures, compares objects across
all three Linux targets and runs recursive, mixed scalar and two-word calls on the host.
It also checks malformed data and the optional handler relocation.
With Clang, LLD and QEMU user mode installed, run
`scripts/check-section-calls.sh` next to verify the linked AArch64 and
RISC-V callers.

The binary reader needs a section containing only supported bodies.
Use the [archive driver](#compile-selected-functions-from-a-coil-archive)
for real archives. The Python helper in the adapter tests assumes known
adjacent bodies and is only suitable for those controlled fixtures.

### Return two scalar words

The binary driver can export two I64, F64 or Boolean fields in any order and
call another function returning them. Use a C struct with the same two
fields in declaration order. For example, `values` in
[pairs.coil](../adapters/fixtures/pairs.coil) returns `(int, float)`.

```c
#include <stdint.h>
struct measurement { int64_t count; double value; };
extern struct measurement values(int64_t count, double value);
```

With the [archive tools](#compile-selected-functions-from-a-coil-archive)
built, run the [C checks](../tests/pairs.c) on x86-64 Linux.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/pairs.coil -o target/pairs.ccoil
roots=chosen,read_or,distance,difference,combine_pair,reversed
scripts/archive-object.sh target/pairs.ccoil --closure \
    "$roots,check_flags,flag_or,mark_word,number_flag" \
    x86_64 target/pairs.o --optimize --unwind-tables --debug-lines
cc tests/pairs.c target/pairs.o -o target/check-pairs
target/check-pairs
```

A Boolean **inside a two-word result** occupies an entire 64-bit word,
zero for false or one for true. Declare that field as `int64_t` in C.
Individual Boolean parameters and single Boolean results still use
`_Bool`. For example, `swap_flags` takes two `_Bool` arguments and
returns a struct with two `int64_t` fields. The importer checks each
field's MIR type before accepting a call. When compiling `check_flags`
separately, use `--import @swap_flags swap_flags bool+bool,bool,bool`.
A numeric import cannot stand in for a Boolean pair even when both use
the same registers.

For separate compilation use `--import LABEL values i64+f64,i64,f64`
when emitting `combine_pair`. Substitute the entry label from `--list`.
The plus joins result words only. Each parameter remains a scalar.
The target selects the C result registers or the hidden Windows buffer.
Call via the declared struct type on every platform.

The format 35 fixture returns options from `choice`, `reading` and
`maybe_flag`. Their first word holds the payload and their second is an
integer tag (1 for Some, 0 for None). This describes these MIR layouts
only. Compile `chosen` with `choice`, `read_or` with `reading` and `flag_or`
with `maybe_flag` in the same group. Coil emits a release on the second
word. The importer can discard that operation when a direct call in the same block supplies
the word and every producer return uses a literal zero or one. A typed
import alone cannot establish that property. With the Coil runtime, you
can also [compile these providers separately](#import-a-numeric-option-with-a-checked-tag).

Functions with borrowed handles can also [return two scalar fields](#return-two-scalars-from-a-borrowed-object).
Managed reference returns use [separate contracts](#use-one-word-options-and-results).

### Return three to sixteen scalar words

Coil sometimes specializes a function that returns a tuple. For example,
the [fixture](../adapters/fixtures/words.coil) has a `triple` function
that allocates a tuple and a `triple$words` entry that returns its fields
directly. The binary adapter accepts the latter in standalone mode and
[with a runtime context](#return-three-to-sixteen-scalars-with-a-runtime-context).
Check `--list` on your archive. The compiler decides which entries to
generate and may keep a [tuple on the heap](#use-heap-backed-tuples).
Use `--closure` on a caller
to follow the actual labels. Quote names containing `$` in shell commands.

With the [archive tools](#compile-selected-functions-from-a-coil-archive)
installed, try this on x86-64 Linux.

```sh
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/words.coil -o target/words.ccoil
scripts/archive-object.sh target/words.ccoil --list | grep '\$words'
scripts/archive-object.sh target/words.ccoil --closure \
    word_mix,shifted,diagonal,amount_if x86_64 target/words.o \
    --optimize --unwind-tables --debug-lines
cc -O2 tests/words.c target/words.o -o target/check-words
target/check-words
```

Declare a naturally aligned C struct in the exact order of the flattened
MIR fields. Use `int64_t` for integers and Boolean words (0 or 1) and
`double` for F64. Ordinary Boolean parameters still use `_Bool`.
The [C checks](../tests/words.c) use the GCC and Clang extension for
`$` in identifiers. For example, the mixed triple has this signature.

```c
#include <stdint.h>
struct triple_fields { int64_t left; double scale; int64_t right; };
extern struct triple_fields triple$words(int64_t, double, int64_t);
```

For separate compilation, build the caller and provider from the same
archive. Link both objects with your program.

```sh
scripts/archive-object.sh target/words.ccoil --closure word_mix x86_64 \
    target/mix.o --import '@triple$words' 'triple$words' i64+f64+i64,i64,f64,i64
scripts/archive-object.sh target/words.ccoil 'triple$words' x86_64 target/triple.o
```

Only visible arguments belong in the import signature. The driver
checks every declared result field against each call before reducing
the signature to the platform ABI. For external providers, ensure the
implementation actually matches the declaration. An incorrect result
size can overrun caller storage.

On Linux AArch64 and Apple ARM64, three or four doubles return in
floating-point registers. The other supported layouts use the target's
[hidden result buffer](calls.md#indirect-struct-results). Armature
loads each result before reusing one stack slot per caller, sized to
its largest flattened call. No tuple allocation or runtime hook is
needed. Format 35 limits these results to 16 words. Heap references
and managed returns are outside this interface.

Library users can call `coil::section::import_word_group` with the same
arguments as `import_typed_group`, followed by a `Vec<WordBinding>` and
a `DoubleResults` value from `coil::words`. Construct each binding as
`new WordBinding(label, symbol, params, fields)` using vectors of scalar
widths. Use `DoubleResults::Homogeneous` when
`TargetSpec.homogeneous_double_results()` is true and
`DoubleResults::Indirect` otherwise. The target-independent readers
use `DoubleResults::Unspecified` and reject the three- and four-double
cases until you select a convention.

### Return a retained parameter

Use `--retain-return SYMBOL` for a group of functions that select one of
their borrowed managed arguments and return an owned reference to it.
This opt-in mode is for the native MIR reader. The adapter treats each
`HeapRef` as an opaque I64 handle. It does not read the object or assume
a particular reference-count layout.

The runtime supplies a function with the C signature
`int64_t retain_text(int64_t handle)` when the symbol is `retain_text`.
It must acquire one strong reference and return the same handle.
The caller keeps all input references valid for the call and releases
the returned reference when finished. Passing the same object in two
argument positions still adds just one reference.

The [fixture](../adapters/fixtures/retained.coil) chooses between two
strings using a Boolean or three strings using an integer's sign.
Run this example on x86-64 Linux after building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/retained.coil -o target/retained.ccoil
scripts/archive-object.sh target/retained.ccoil choose_text,sign_text \
    x86_64 target/retained.o --retain-return retain_text
cc -DRETAINED_MAIN tests/retained.c target/retained.o -o target/retained
target/retained
```

The [C harness](../tests/retained.c) supplies a small test runtime.
It prints ten lines and checks the returned identity, retain count and
balance after release. Replace this shim with a hook for your runtime
when integrating. Never use the test object's layout for Coil objects.

Library users call
`coil::section::import_retained(section, names, retain, handler, locations)`
to get the graphs and trap sites. Pass an empty handler for ordinary
trap exits. The CLI accepts a positional trap handler before
`--retain-return` and optional `--sites` after it.

Every return must immediately follow an unconditional `rc.inc` of the
same entry parameter. Scalar computations and branches may precede that
pair. The reader rejects other calls, decrements, conditional retains,
MIR phi nodes, managed temporaries and paired ownership variants.
Compile scalar and closure functions in separate groups.

### Retain through Coil's native runtime

Use `--coil-rc` in place of `--retain-return SYMBOL` to lower the same
[borrowed parameter returns](#return-a-retained-parameter) to the native
Coil runtime. The library entry point is
`coil::section::import_coil_rc(section, names, handler, locations)`.

The emitted functions take a leading I64 runtime context followed by
the source arguments. For example, `choose_text` takes
`(context, first, a, b)`. Supply the caller's **live Coil context** for
the current thread and the matching runtime and memory strategy. The
context is distinct from a heap pointer. A selected word gains one owner
through `coil_native_rc(context, word, 0)`. The generated function ignores
the runtime's unit result and returns the selected word. The caller must
eventually release that owner. The one-argument hook has a different ABI.

Run the integration test on x86-64 Linux with GNU binutils, Python 3 and
the [archive driver](#compile-selected-functions-from-a-coil-archive) built.

```bash
scripts/check-runtime.sh
```

Add `--cross` to run the product, constructor, selector and self-emission
tests on AArch64 and RV64 as well. This needs Clang, LLD, `qemu-aarch64`
and `qemu-riscv64`. The cross tests link freestanding C runtime doubles.
The mixed link against the real Coil runtime still runs on x86-64 Linux.

The [test program](../testing/rc_program.coil) builds strings at runtime,
borrows them for two calls and transfers ownership on the last call.
It also updates four kinds of scalar vectors, mutates a row after sharing
it and reads retained strings and rows after replacing their original
elements. Link-time wrappers forward 766 allocation calls, 204 structural comparisons,
153 string comparisons, 4547 length reads,
102 word views, 52 packed single-precision views, 2242 indexed reads, 679 two-word reads,
221 row conversion calls, 341 reservations, 5 range appends, 3 bulk fills, 932 two-word appends, 119 two-word stores,
340 indexed writes, 187 field uniqueness checks, 102 element uniqueness
checks, 214 appends, 34 reference stores, 3116 retains and 2084 release calls to the
real runtime. Of these calls, 360 retains and 280 releases pass zero and have no effect. Of the 34 string stores,
17 compact a slice and 17 reuse its original buffer. These counts exclude
calls within Coil's own object,
including caller cleanup. The test compares output with Coil native and Wasm.

For this fixture only, the script resolves private implementation names
from DWARF in a temporary Coil object. A small [assembly bridge](../tests/runtime_bridge.S)
passes the toolkit's pinned x86-64 context register as the first argument.
The bridge depends on the current toolkit's internal calling convention.
The ordinary section tests also exercise the explicit context ABI with a test runtime
on x86-64, AArch64 and RISC-V.

### Return a scalar vector literal

Use `--coil-rc` or `import_coil_rc` for functions that return a fresh
`Vec<int>`, `Vec<float>`, `Vec<bool>` or `Vec<byte>` literal. For example,
compile the [sample functions](../adapters/fixtures/samples.coil) after
building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/samples.coil -o target/samples.ccoil
scripts/archive-object.sh target/samples.ccoil numbers,doubles,flags,octets \
    x86_64 target/samples.o --coil-rc
```

Call `numbers(context, a, b)` with three I64 arguments to get an owned
handle to `[a, b, a]`. Use the matching Coil runtime to consume and
eventually release it. The adapter passes a temporary buffer of eight-byte
words to `coil_native_alloc(context, 0, words, count, storage)`. The runtime
copies integer or floating-point bits for word storage (1) and packs
booleans or bytes for byte storage (3). Only the runtime needs to know the
heap layout. The temporary buffer shares the 96 KiB frame budget with
spills and other stack slots.

The optimized MIR must end the block with array allocation, unconditional
retain and return of that same result. Reference elements, intermediate
managed values, constructor calls and allocations in owning variants
remain unsupported.

### Return an empty vector with reserved capacity

Select the specialized constructor from an archive that uses it. Quote the
name to preserve the dollar sign in the shell.

```bash
coil compile --root src --root interface --root adapters --root ../coil-stdlib/src \
    --fold-calls off --auto-par off --allow-read adapters/native.coil -o target/driver.ccoil
scripts/archive-object.sh target/driver.ccoil 'Vec::with_capacity$ptr' \
    x86_64 target/reserve.o --coil-unwind panic --defer queue_cleanup
```

The `$scalar`, `$ptr`, `$bytes` and `$singles` variants take the runtime context
and an I64 capacity. They allocate an empty vector with storage 1, 2, 3 or 5,
retain it once and call `coil_native_host(context, 113, 0, args, 2)`
with the handle and capacity in that order. The caller owns the returned
handle. Check the context before using it. On failure the result is zero
and the deferred cleanup hook receives one word, zero for allocation
failure or the retained handle for reservation failure.

For scalar words, pointers or bytes without reservation, select the corresponding
`Vec::new` specialization. It takes only the context. With the same flags
it checks allocation before retaining and needs no deferred cleanup slot.
Pointer storage is supported here because there are no elements to retain.

A single-block wrapper can return a direct call's owned handle with
these flags. Use `--closure string::formatting::begin` on the same driver
archive to include its byte-vector constructor. The wrapper borrows a
string, adds 16 to its length and forwards the constructor result without
another retain. On a constructor failure each frame reports its own site.
Only the constructor queues a cleanup word. The call must be the last
instruction and its exact result must be returned.

### Build a scalar vector in a loop

Use the driver archive from the preceding example. Include the constructor
body so the importer can check that it returns a fresh word vector.

```bash
scripts/archive-object.sh target/driver.ccoil --closure \
    armature::flow::filled,armature::passes::remap_args \
    aarch64 target/vectors.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

- `armature::flow::filled(context, size, value)` reserves space for
  `size` elements and repeats the I64 value until the vector is full.
- `armature::passes::remap_args(context, args, mapping)` borrows two
  integer vectors. The result at index `i` is `mapping[args[i]]`. Both
  reads are bounds checked.

Each function returns one owned handle on success. An append can move the
vector. Armature uses the handle returned by `coil_native_array_push` only
after checking the context. On an append or bounds failure the cleanup hook
receives the last successful handle. If construction fails the constructor
reports its cleanup word first and the caller reports zero.

A loop returning a vector carries one fresh vector. Its entry call must
use a verified capacity constructor. The importer checks storage in the
callee and the current handle on each incoming loop edge, append, length
read and return. Word storage accepts scalar values. Packed byte storage
requires a range proof for every append. Pointer storage accepts
[borrowed heap arguments](#build-vectors-of-borrowed-references) and
[fresh objects](#move-a-fresh-object-into-a-vector).

### Append an integer range

Armature's `prepend<int>` specialization takes a runtime context, an
I64 head and a borrowed integer vector. It returns a new owned vector
containing the head followed by every element of the input. With the
driver archive above, compile and exercise it on Linux using

```bash
scripts/archive-object.sh target/driver.ccoil --closure \
    'coil::words::prepend$inst$int' x86_64 target/extend.o \
    --coil-unwind panic --defer queue_cleanup --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/test-extend tests/self_extend.c target/extend.o
```

A runtime providing `coil_native_host` must support operation 174
(`vec_extend_range`) with layout zero and four argument words in order.
Pass the current destination handle, source handle, inclusive start
and exclusive end. The operation appends in place. Its I64 result is
the first source index still to process. Return the end for a complete
copy or the start to decline without changing the vector. The compiler
checks for a pending panic before using the result.

The importer also uses this operation to append contiguous I64 or F64 loads
from a vector loop with a stop index. If the first request leaves work,
that loop can issue another request for the remaining range. A failure
at either request queues the latest destination handle once. The caller
keeps the source. The importer checks packed byte destinations separately
when both the range and its scalar continuation copy the same source.

### Copy an integer or floating-point slice

The [buffer fixture](../adapters/fixtures/buffers.coil) includes
`shifted(source, offset, count)`, which appends `source[i + offset]`
for each loop index `i` starting at zero. Compile and test it with

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o target/buffers.ccoil
scripts/archive-object.sh target/buffers.ccoil --closure shifted,shifted_bytes,shifted_singles,shifted_doubles \
    x86_64 target/shifted.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/test-shifted tests/self_shifted.c target/shifted.o
```

Call the generated symbol as `shifted(context, source, offset, count)`.
It borrows the source and returns a new owned vector. For example,
offset 2 and count 5 request source indices 2 through 6. If the host
copies two elements and returns 4, the scalar loop resumes at loop
index 2 and reads source index 4 next. A partial copy never changes
the destination handle. Scalar appends can change it. If a scalar
read sets the panic flag, the loop skips that append and queues the
last successful destination handle. The source remains borrowed.

For `Vec<byte>`, call `shifted_bytes(context, source, offset, count)`.
The new vector starts with byte storage (code 3). The archive represents
both byte and integer loads as I64. Armature accepts a packed destination
when the stopped loop and the scalar append both copy unmodified loads
from the same borrowed input. Operation 174 and `coil_native_array_push`
must preserve each word, widening the destination if a value falls outside
0 through 255. No mask is inserted. For example, copying two elements
from offset 1 in `[1, 255, 0]` returns `[255, 0]`.

The same calling convention applies to `shifted_doubles` (Coil
`Vec<float>`) and `shifted_singles` (`Vec<float32>`). Double copies use
word storage. The scalar continuation treats each word as the bits of
an F64, including negative zero.

For singles, support empty array allocation with storage code 5 and
provide `coil_native_view(source, 0, out)` with a two-word output buffer.
Only state `-3` (packed singles) allows the range request to skip the
loop's explicit `fround32`. The guard discards the view before the call.
For any other state the loop restarts at the requested index and rounds
each F64 to F32, then widens it back to F64 for the runtime append.
This matters when a vector has widened to word storage. A raw copy
could otherwise preserve excess precision.

The generated code checks both additions to the source bounds and the
subtraction that converts the host result back to a loop index. The
original scalar path handles out-of-bounds requests in loop order.
It can append valid elements before reporting the first invalid index.

The optimizer can synthesize both copy instructions without a source
span. In that case the trap site carries the unknown file ID
`0xffffffff`. The scalar index and append still have their own sites.

### Move a completed vector into a new object

A loop can also return a new class instance whose single reference field
takes ownership of the vector. To compile Armature's scratch table for
common subexpression elimination, use the same driver archive.

```bash
scripts/archive-object.sh target/driver.ccoil --closure armature::cse::scratch \
    x86_64 target/scratch.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

Call `armature::cse::scratch(context)` with a runtime that uses the
archive's type table. It fills a 64-element integer vector with −1 and
returns an owned `Candidates` instance. Release the instance once.
The vector belongs to the instance and requires no separate release.

The importer requires an owned store into slot zero of the freshly
allocated object, followed by clearing the vector's cleanup slot and
returning that object. If object allocation fails, the deferred cleanup
hook receives the completed vector and the function returns zero.
An earlier append failure queues the last successful vector handle.

### Fill two vectors in one loop

The [buffer example](../adapters/fixtures/buffers.coil) builds two
integer vectors in `fill_buffers` and an integer vector alongside packed
bytes in `pack_buffers`. It also encodes a borrowed vector of words into
a fresh byte vector. Compile all three with direct calls preserved.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o target/buffers.ccoil
scripts/archive-object.sh target/buffers.ccoil --closure fill_buffers,pack_buffers,encode_words \
    x86_64 target/columns.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

With the matching runtime and archive type table, call
`fill_buffers(context, 5)`. The instance stores the size and owns the IDs
`[0, 1, 2, 3, 4]` and squares `[0, 1, 4, 9, 16]`. Release the instance once.

Call `pack_buffers(context, 5)` for the same IDs and the byte sequence
`[254, 255, 0, 1, 2]`. The example casts `i + 254` to `byte`. Coil emits
an integer AND with 255 for that cast. Armature preserves the mask and
checks the value before accepting the packed constructor. Outside the
[range copy](#copy-an-integer-or-floating-point-slice)
case, each packed append must supply an integer literal from 0 through 255, a value
masked with such a literal or a zero-extended boolean. The check is per
vector, so the IDs can still use the full integer range.
The importer rejects unproven byte values
even when the caller expects them to fit at runtime.

For a boolean slice use `--closure shifted_flags` from the same archive.
Call `shifted_flags(context, source, offset, count)` to return a fresh
packed vector. The scalar loop checks each index and converts the input
word to a boolean before appending exactly 0 or 1. For example, offset
1 and count 2 on `[true, false, true]` return `[false, true]`.

For a packed vector result, `encode_words(context, words)` writes the
low two bytes of each input word in little-endian order. For example,
`[4660, -1, 65536]` gives `[52, 18, 255, 255, 0, 0]`. Both appends are
checked independently. The input stays with the caller. Release the
returned vector once.

The two-vector path accepts consecutive capacity constructors at entry,
with a cleanup home for the first result while the second call runs.
The final instance must have one scalar field followed by both vectors in
construction order. Coil copies the first reference, moves the second
and releases the first local owner. Other object layouts remain
unsupported for this loop shape.

On failure the caller queues two words in construction order. Each holds
the latest successful handle or zero if construction has yet to complete.
For example, if the second append fails, cleanup receives the new first
handle and the previous second handle. A failed constructor queues its
own cleanup word before the caller queues both words.

### Build vectors of borrowed references

Use `--closure` to include the capacity constructors. The importer
checks their actual allocation tags against the appends to each vector.
For an ordinary reference append, pass a borrowed heap parameter.
A scalar or a local vector handle will fail verification even if the
argument occupies the same machine word.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o target/buffers.ccoil
scripts/archive-object.sh target/buffers.ccoil --closure index_buffers,alternate,repeat_buffer \
    x86_64 target/references.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

With live `Buffers` instances `a` and `b` from the matching runtime,
`alternate(context, 3, a, b)` returns a vector containing
`[a, b, a, b, a, b]`. The arguments may alias. Each successful
`coil_native_array_push` acquires a reference for that occurrence.
Keep the inputs alive through the call and release the returned vector
once. Its elements need no separate releases.

`index_buffers(context, 3, a)` returns an owned `Indexed` instance with
size 3, IDs `[0, 1, 2]` and items `[a, a, a]`. Release that instance once.

For one repeated input, `repeat_buffer(context, 5, a)` returns five
references to `a`. Coil can lower the positive-count path to a single
`vec_fill` call. Provide `coil_native_host` with host 175, layout zero
and three argument words in order (vector, borrowed item, count).
The runtime fills the vector in place and acquires one reference for
each element. Its I64 result is separate from the vector handle. A zero
count skips the fill. The scalar fallback uses the same storage check.

If an append or bulk fill fails, cleanup receives the last successful vector handle,
including all earlier entries. For `index_buffers`, the ID vector comes
first and the pointer vector second. Never queue the borrowed arguments
separately.

### Share elements while building a vector

Armature's [generic prepend helper](../adapters/coil/words.coil) takes a
head element and a tail vector. Both specializations have borrowed and
consuming variants that build a new pointer vector. To try them with a test
runtime on x86-64 Linux, build the archive driver first, then run

```bash
coil compile --root src --root interface --root adapters --root ../coil-stdlib/src \
    --fold-calls off --auto-par off --allow-read adapters/native.coil \
    -o target/driver.ccoil
node='coil::words::prepend$inst$armature::ir::Node'
width='coil::words::prepend$inst$armature::ir::Width'
scripts/archive-object.sh target/driver.ccoil --closure \
    "$node,$width,$node\$own,$width\$own" \
    x86_64 target/prepend.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/test-prepend tests/self_prepend.c target/prepend.o
```

Call either borrowed symbol with `(context, head, tail)`. The caller owns the
returned vector and keeps both arguments. The helper checks
`tail.len() + 1` for overflow before allocation and checks each index
even if MIR marks it safe.

For a `cow.share` append, the source must be a parameter or an element
just read from a parameter. The runtime can return a copy. Armature
retains the returned handle after checking for failure and uses it for
the immediately following owned append. A failed share queues only the
current vector. A failed append queues that vector and the shared handle.
The two cleanup slots are reused every iteration.

The variants ending in `$own` take one owner each for `head` and `tail`.
They release the head as soon as the shared handle has been retained,
before the first append. The tail stays live until the loop finishes.
The cleanup callback receives four words for this frame, in order.

| Failure | Vector | Shared handle | Head | Tail |
| --- | --- | --- | --- | --- |
| Capacity overflow or constructor failure | Zero | Zero | Head | Tail |
| First share | Empty vector | Zero | Head | Tail |
| First append | Empty vector | Shared head | Zero | Tail |
| Indexed read, later share or increment | Current vector | Zero | Zero | Tail |
| Later append | Current vector | Shared element | Zero | Tail |

Release each nonzero word once. A failed capacity constructor can queue
its own record first. The importer accepts these early releases only
in parameter order in the entry block, directly after retaining a share.
Any subsequent read of the released parameter is rejected.

### Transfer input references to a vector builder

The [buffer fixture](../adapters/fixtures/buffers.coil) also contains
consuming variants. Quote the names to keep the shell from expanding `$own`.

```bash
scripts/archive-object.sh target/buffers.ccoil --closure \
    'index_buffers$own,alternate$own,repeat_buffer$own' \
    x86_64 target/owned-vectors.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

The signatures and results match the borrowed versions. The caller
transfers **one owned reference per heap argument** at entry. For
`alternate$own(context, 3, a, a)`, supply two owners of `a`. Retain
another reference first if the caller needs to keep using `a`.
The callee releases its inputs in parameter order after the loop,
including when the loop executes zero times. Each stored occurrence
still owns one reference. Release the returned object or vector once.

On failure the builder queues its current vector handles first, followed
by one word per transferred input in parameter order. Copy the words
before returning from `queue_cleanup` and release every nonzero word
once, including duplicates. A failed capacity constructor can also queue
its own separate cleanup record before the builder's record.

| Function | Cleanup words in order |
| --- | --- |
| `alternate$own` | items, first input, second input |
| `repeat_buffer$own` | items, input |
| `index_buffers$own` | IDs, items, input |

A handle is zero until its constructor succeeds. The input slot is zero
if final object allocation fails in `index_buffers$own`, since the
function already released the input before that allocation. The importer
requires the input homes at entry and a matching sequence of clears and
releases immediately before return or final object construction. Early
releases inside the loop and moving an input into a single append remain
unsupported.

### Move a fresh object into a vector

In the [buffer example](../adapters/fixtures/buffers.coil),
`build_buffers` uses `output.push(buffers(n))` inside a loop. Compile the
example with calls preserved and include the child constructor.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o target/buffers.ccoil
scripts/archive-object.sh target/buffers.ccoil --closure build_buffers \
    x86_64 target/build-buffers.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

Call `build_buffers(context, 3)` with the matching runtime. The result
owns three separate `Buffers` objects. Release the vector once. Each
successful `coil_native_array_push` retains its new element, then the
generated code releases the temporary reference returned by `buffers`.

The builder reuses one extra cleanup word across iterations. For this
example, `queue_cleanup` receives the following words for the builder's
frame, after any cleanup from the failed callee.

| Failure | Vector word | Temporary word |
| --- | --- | --- |
| Initial vector construction | Zero | Zero |
| Child construction | Last successful handle | Zero |
| Append | Last successful handle | Initialized child |
| Checked increment | Updated handle | Zero |

To construct each element directly inside the loop, select `build_rows`
from the same archive.

```bash
scripts/archive-object.sh target/buffers.ccoil --closure 'build_rows,build_rows$own' \
    x86_64 target/rows.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

Pass a live `Buffers` handle as the final argument to
`build_rows(context, 3, owner)`. Each row stores its own reference to
`owner`, its index, the limit and a boolean indicating the first row.
The caller keeps its original reference. The `$own` variant consumes
one reference instead and adds a third cleanup word for that input.
Releasing the resulting vector drops the rows and their field references
when they have no other owners.

Both forms require an immediate `arraypush.owned` of the fresh result
into a pointer vector. A direct call may use scalar values and borrowed
heap parameters. An inline class initializer must retain the new object
and write its fields once in slot order, with up to 16 fields. Scalars
can include loop variables. Reference fields must copy entry parameters.
A failed allocation leaves the temporary word empty. A failed append
queues the initialized object, including its field references, as one owner.

### Construct an object from several owned results

Compile the [nested buffer example](../adapters/fixtures/buffers.coil)
with calls preserved. Select the outer function and include its callees.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/buffers.coil -o target/buffers.ccoil
scripts/archive-object.sh target/buffers.ccoil --closure batch,choose_batch,select_batch,last_batch \
    x86_64 target/buffers.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

With a matching runtime, call `batch(context, 3, 5)`. The result owns
three `Buffers` objects. Each contains a size and two empty vectors with
space reserved for three elements. The parent records count 3 and offset
5. Check the context before using the result and release only the parent.

Each failing frame reports its own site and queues one word per child
call, in call order. Completed calls contribute their handles and the
remaining slots contain zero. If allocating the parent fails, all three
children go to cleanup. If constructing the second child fails, the
parent queues only the first handle and two zero words. The child frame
handles its own partial construction.

For a conditional child, call `choose_batch(context, swap, 3, 5)`. The first
child reserves three elements and the last reserves five. The middle child
reserves five when `swap` is true and three otherwise. Only the selected
call runs. Both paths use the same cleanup slot for its result.

For two independent choices, call
`select_batch(context, left, right, 3, 5)`. The first child reserves three
elements when `left` is true and five otherwise. The second reserves five
when `right` is true and three otherwise. The final child reserves five.
A failure during the first choice queues three zero words in the parent.
During the second choice only the first slot contains a handle.

The importer accepts a sequence of direct calls followed by a fresh
object allocation and ordered field stores. A run of two-way branches
can select consecutive children, starting with the first child or after
a common prefix. Each arm must produce one child and jump to the same
merge block as its sibling. The final choice can transfer its child
directly into the parent, as in `last_batch(context, left, 3, 5)`. If
parent allocation fails, cleanup still receives all three children.

Scalar fields can be interleaved with the child references. The earlier
references are
retained for their fields and released as temporaries. The final reference
moves into its field. All child results must appear exactly once and in
call order. The format-35 tracing mask covers up to 16 fields for this path.

### Share an input while constructing a new object

The [buffer fixture](../adapters/fixtures/buffers.coil) also defines
`workspace(ids)`. It borrows an integer vector and returns a fresh
workspace containing the shared IDs, an empty vector of pending buffers
and the unit variant `Stage::Ready`. Use the archive built above.

```bash
scripts/archive-object.sh target/buffers.ccoil --closure workspace x86_64 \
    target/workspace.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables
```

With a matching Coil runtime, call `workspace(context, ids)`. The caller
keeps ownership of `ids` and receives one owner of the workspace on
success. Mutating the caller’s vector through Coil’s copy-on-write
operations leaves the stored IDs unchanged. A pinned input can require
a copy, so the two handles may differ. Check the context before reading
fields and release the returned workspace once.

The supported format-35 sequence shares one borrowed input, makes one
direct call returning a managed child, constructs a frozen unit variant,
then stores these three references in order in a fresh instance. This
also covers Armature’s `armature::graph::Block::new`. The importer checks
the safepoint alias, tracing mask, field operations and release-only pad.
For the consuming variant, select the quoted name `'workspace$own'`
instead. Transfer one owner of the input vector to this call. The
constructor retains the shared handle before releasing the original
owner, even when both handles are identical. This path requires one
input and a child call that does not read the released argument.

The parent’s cleanup callback receives two words. A failed share queues
two zeros for the borrowed variant or the incoming owner and zero for
the consuming variant. A failed child call queues the shared handle and zero. Failure
creating the variant or parent queues both the shared handle and the
completed child. The frozen variant needs no cleanup slot. A child that
fails reports its own site before the parent reports the call site.

### Return a new class instance

Build the archive driver, then compile the [constructor example](../adapters/fixtures/construct.coil).

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/construct.coil -o target/construct.ccoil
scripts/archive-object.sh target/construct.ccoil sample,pair,record \
    x86_64 target/construct.o --coil-unwind product_bail --optimize
```

Link against the matching Coil runtime and supply the
[panic hook](#propagate-a-panic-to-coil). Use a live context with the
same type table as the archive. Type IDs belong to the compiled program.

| Call | Owned result |
| --- | --- |
| `sample(context, x, y, active)` | A `Sample` containing an I64, an F64 and a Bool |
| `pair(context, first, second)` | A `Pair` that owns one reference to each borrowed sample |
| `record(context, point, n, last)` | A nine-field `Record` with a sample, seven copies of an I64 and a Bool |

Keep reference arguments live until the call returns. Check the context
for a panic before using the result. Each successful call returns a
handle with one owner. Release it through Coil when finished. Passing
the same sample twice to `pair` gives the pair two references to it.
The caller keeps its original owner.

The adapter passes the archive's field count, type ID and tracing metadata
to `coil_native_alloc` with allocation kind 3. It checks the context's
failure flag before retaining the new instance through `coil_native_rc`.
The runtime provides zeroed storage. Up to four fields are inline.
Larger instances use the runtime's slot pointer. The adapter writes
scalar values directly and retains each reference before storing it.

The supported format 35 sequence ends with object allocation, an
unconditional retain, one initializer per slot in declaration order
and a return of that same instance. Scalar inputs must already be
available and reference inputs must be borrowed parameters. The
adapter rejects missing or repeated fields, mismatched tracing
metadata and ownership transfers during construction. It does not
yet lower arbitrary calls or fallible expressions between field writes.

### Build class instances in a region

A host that knows the lifetime of a set of objects can reserve them
together in a caller-owned buffer. Use this only for classes without
destructors. The constructor retains each reference field. If any of
those references can point to counted objects, [drain the region](#release-counted-fields-in-a-region)
before reusing or freeing its storage. For objects holding only scalars
or immortal handles, the host can reset the whole buffer directly.

Build the [constructor archive](#return-a-new-class-instance) and emit
the region helpers for the same target. The following example links
the constructors, a borrowed field reader and the
[standalone host](../tests/region_instances.c).

```bash
scripts/archive-object.sh target/construct.ccoil sample,pair,record,optional_x \
    x86_64 target/instances.o --coil-unwind product_bail --optimize
target/armature-emit x86_64 --region-runtime >target/arena.o
scripts/run-linux-fixture.sh x86_64 target/instances tests/region_instances.c \
    target/instances.o target/arena.o
```

Include [region.h](../adapters/region.h) and initialize an
`arm_region` with [arm_region_init](#build-trees-in-a-region).
In your `coil_native_alloc` hook, route eligible kind 3 allocations to
`arm_region_instance(&region, kind, NULL, count, extra)`. Pass through
the packed type ID and field kinds unchanged. The data argument must be
null. A successful call reserves an immortal instance and clears every
field before the constructor writes it. A null result leaves the cursor
unchanged. Set the context panic word on failure and return null.
Keep ordinary heap allocation for escaping objects, types with drop
handlers and calls whose lifetime you cannot establish.

| Fields | Bytes reserved | Field storage |
| --- | ---: | --- |
| 0–4 | 72 | Inline at byte 24 |
| 5–8 | 136 | Wide slot at byte 56 with capacity zero |
| 9–16 | 72 + 8 × count | Immediately after the header, capacity equal to count |

Never move or resize the buffer while its objects are live. Do not free
the field storage separately. Release the whole region only after all
readers and cleanup hooks have finished. The host chooses this policy
explicitly. Selecting an ordinary constructor does not change its
allocation hook. For in-process emission, add the graph from
`coil::arena::region_instance_allocator()` to your module. Run
`scripts/check-region-instances.sh --cross` to exercise exact fits and
allocation failures on all three Linux targets.

#### Release counted fields in a region

A caller can own a child longer than a temporary parent. In the
[example](../adapters/fixtures/region_held.coil), `hold(x, y, bias)`
stores `x` twice, `y` once and a scalar. Coil emits an ordinary
constructor. The [host](../tests/region_held.c) routes this known
short-lived parent to `arm_region_instance` in its `coil_native_alloc`
hook. It keeps both caller-owned children live. The constructor acquires
three additional owners, even if `x` and `y` are the same handle.

Save `region.next` before the first allocation. After the last use of
the objects and any pending cleanup, call `arm_region_drain` from the
same `--region-runtime` object. Do this on failure paths too. Pass the
current cursor as the upper bound. The buffer may contain unused space
beyond that cursor. For nested scopes, save a mark at each entry and
finish the innermost scope first. Objects before the mark must never
capture handles allocated after it. In-process compilers can emit the
same graph with `coil::arena::region_drain()`.

```c
#include "region.h"
extern uintptr_t coil_native_rc(void *, uintptr_t, uintptr_t);

int finish_scope(struct arm_region *region, uintptr_t mark, void *ctx) {
    uintptr_t n = arm_region_drain(mark, region->next, ctx, coil_native_rc);
    if (n == UINTPTR_MAX) return 0;
    region->next = mark;
    return 1;
}
```

Each nonzero instance field marked as a pointer must represent one
owned reference. The helper clears the slot before calling
`rc(ctx, handle, 1)` and returns the number of calls. Another drain of
the same intact range returns zero. Scalar and byte slots are unchanged.
The enum helper copies borrowed fields without retaining them, so the
drain skips enum payloads. Keep those borrows valid independently.

Use an exclusive, contiguous sequence of objects made by the two region
helpers. The start and end must be nonzero, aligned object boundaries.
Supply trusted field kinds and a non-null callback that can release
references during panic cleanup, treats immortal handles as no-ops,
returns normally and leaves the range alone. Never let a released child
refer back to expired region storage. The helper uses constant scratch
space and no allocation list. It checks lengths, spill addresses and
capacities before visiting fields. An invalid layout returns
`UINTPTR_MAX`. Releases in earlier objects still stand. Do not rewind
the buffer until all outstanding references have been accounted for.

#### Select a region constructor from an archive

For Linux targets, the adapter can import a class constructor when Coil
proves its result stays inside a region. Coil can emit a
separate constructor with a `$region` suffix. Select that name to route
its allocation directly to `coil_native_region_alloc`. In
[the point example](../adapters/fixtures/region_point.coil), six integer
fields exercise the wide slot. The [example host](../tests/region_point.c)
uses an exact 136-byte buffer and resets it after each borrowed read.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/region_point.coil -o target/point.ccoil
scripts/archive-object.sh target/point.ccoil 'point$region,point_value' \
    x86_64 target/point.o --coil-unwind product_bail --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
target/armature-emit x86_64 --region-runtime >target/arena.o
scripts/run-linux-fixture.sh x86_64 target/check-point tests/region_point.c \
    target/point.o target/arena.o
```

The region hook receives the same arguments as the ordinary allocation
hook. For kind 3 pass the request to `arm_region_instance` after checking
the class is eligible. A host handling both trees and classes must
dispatch kind 2 to `arm_region_enum`. The reference-count hook must
recognize the immortal count. Check the panic word before using a result.

For inline allocations the importer accepts a single block returning
the last of one or more fresh instances, each with up to 16 fields.
[Child calls](#call-other-region-constructors) can also branch. It verifies all allocation
results against the archive's placement table. Missing, duplicate or
unrelated IDs reject the import. Use `--defer` to enable region import
even when this particular constructor needs no cleanup slots. For
borrowed reference parameters, use an ordinary constructor with
[host-managed cleanup](#release-counted-fields-in-a-region).

#### Build nested class instances

The [nested example](../adapters/fixtures/region_nested.coil) constructs
two children and a parent. The parent's first and last fields refer to
the same child. Both children are allocated inside the constructor, so
select just the region constructor and its reader.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/region_nested.coil -o target/nested.ccoil
scripts/archive-object.sh target/nested.ccoil 'hold_local$region,held_value' \
    x86_64 target/nested.o --coil-unwind product_bail --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
target/armature-emit x86_64 --region-runtime >target/arena.o
scripts/run-linux-fixture.sh x86_64 target/check-nested tests/region_nested.c \
    target/nested.o target/arena.o
```

All three objects fit in 216 bytes. Reserve stable storage for the
entire graph. The [host](../tests/region_nested.c) supplies
`coil_native_region_alloc`, `coil_native_rc` and `product_bail`.
Every successful allocation must return an immortal region object.
If a class needs a destructor or the buffer fills, signal allocation
failure and return zero. Falling back to a counted object here would
leave its local owner without a cleanup slot on subsequent failure.

Each allocation must be followed by its retain and ordered field
initializers. A reference can name an earlier, fully initialized object.
Copying a reference acquires another owner. Moving consumes the original
owner. A copied local can also be released explicitly. The importer
rejects forward references, reuse after a move or release, and leftover
local owners other than the returned root.

Check the context before reading the result. If allocation fails, the
earlier objects remain complete and the failed allocation does not
advance the cursor. The [three-level example](../tests/region_deep.c)
exercises this by stopping just before the outer allocation. Its middle
instance already holds five references to one child. The host can
[drain the completed objects](#release-counted-fields-in-a-region)
even with the panic word set. When every object is immortal, simply
rewinding the buffer after all uses end is also sufficient.

#### Call other region constructors

The [direct example](../adapters/fixtures/region_calls.coil) calls
`child$region` twice, then stores both results and an integer in a
parent. You can compile all three functions together or
[compile the child separately](#compile-a-region-child-separately).
The importer checks each call against the callee's parameter types
and region lifetime, including when a callee follows its caller in
the archive. A heap constructor with the same machine signature cannot
replace a region constructor. Use `--closure` for automatic selection
or list the names explicitly as below to reproduce the test's site IDs.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/region_calls.coil -o target/calls.ccoil
scripts/archive-object.sh target/calls.ccoil 'assemble$region,child$region,held_value' \
    x86_64 target/calls.o --coil-unwind product_bail --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
target/armature-emit x86_64 --region-runtime >target/arena.o
scripts/run-linux-fixture.sh x86_64 target/check-calls tests/region_calls.c \
    target/calls.o target/arena.o
```

The [host](../tests/region_calls.c) calls `assemble(context, i, j)` using
the symbol `assemble$region`. On success `held_value(context, parent)`
returns `i + i + j` with checked arithmetic. To try the
[conditional variant](../adapters/fixtures/region_branch.coil), change
the source file to `region_branch.coil` and add `-DBRANCH` before
`tests/region_calls.c`. The fourth argument is a Boolean. True selects
`child(j)` for the second field holding a reference. False selects
`child(i)`. Only the selected call runs.

As with [ordinary child calls](#construct-an-object-from-several-owned-results),
the child results must occupy reference fields once each, in call order.
The parent copies earlier children and transfers the last. On failure,
`product_bail` receives the failing child's site first, then the parent's
call site. If only the parent allocation fails, it reports its own site.
`queue_cleanup` must copy two words before returning in this example.
Both are zero if the first child fails. Only the first is nonzero if
the second child fails. Both are nonzero if allocating the parent fails.
Process the queued owners before resetting the region. All region
allocations must follow the same immortal storage rules as
[inline construction](#build-nested-class-instances).

#### Compile a region child separately

To reuse a constructor across objects, compile its definition once.
Pass `--import-region` and the exact archive name when building the
caller. Quote the dollar sign in shell commands. The following example
uses the [direct constructor archive](#call-other-region-constructors)
and the same host as the combined build.

```bash
scripts/archive-object.sh target/calls.ccoil 'child$region' \
    x86_64 target/child.o --coil-unwind child_bail --defer queue_cleanup \
    --debug-lines --unwind-tables --optimize
scripts/archive-object.sh target/calls.ccoil --closure 'assemble$region,held_value' \
    x86_64 target/parent.o --coil-unwind product_bail --defer queue_cleanup \
    --import-region 'child$region' --debug-lines --unwind-tables --optimize
target/armature-emit x86_64 --region-runtime >target/arena.o
scripts/run-linux-fixture.sh x86_64 target/check-separate -DSPLIT tests/region_calls.c \
    target/parent.o target/child.o target/arena.o
```

The selector excludes the imported child from the caller's dependency
closure. It reads the provider's entry label, scalar parameters and
region allocation table from the same trusted archive. Repeat
`--import-region` for other providers. Only boxed `$region` entries
with a single managed result and `int`, `float` or `bool` parameters
are supported. The runtime context is implicit. Use the same target,
archive revision and region hooks on both sides. The linker resolves
names and cannot check ownership or parameter types. Rebuild both
objects after a change to the archive's types or calling convention.

Each object numbers panic sites independently from zero. The
[host](../tests/region_calls.c) distinguishes the two tables by using
`child_bail` for the provider and `product_bail` for the caller.
The child's failure still propagates through the same context and
cleanup queue. Both objects use `--coil-unwind` and `--defer`.

For in-process compilation, pass a vector of
`coil::section::RegionBinding` values as the final argument to
`import_region_entries`. The preceding arguments match
`import_debug_entries`. For example,
`new RegionBinding(label, "child$region", [Width::I64])` describes
the explicit parameters only. Use the MIR entry label from the current
archive. The low-level emitter accepts the equivalent
`--import-region 'LABEL,child$region,i64'`. These interfaces rely on
the host to supply the provider's actual declaration. The importer
checks every declared label against the caller's region lifetime and
parameter types and rejects duplicate or unused imports.

### Use heap-backed tuples

Use the [constructor archive](#return-a-new-class-instance) and the
matching Coil runtime to work with a tuple that escapes into a collection
or a class field. Select the ordinary heap-returning function by name.
A [flattened entry](#return-three-to-sixteen-scalar-words) has a different
signature and cannot replace a managed handle.

```bash
scripts/archive-object.sh target/construct.ccoil \
    bundle,bundle_number,bundle_first,bundle_last,bundle_value,bundle_x,bundle_choose \
    x86_64 target/bundle.o --coil-unwind product_bail --optimize --unwind-tables
```

In this [fixture](../adapters/fixtures/construct.coil),
`bundle(context, point, n, f, flag)` returns one owned handle for
`(point, n, f, flag, point)`. The allocator retains the borrowed sample
once for each occurrence. Keep the sample live during construction.
Check the context after each call and propagate any failure before
using a result. The following calls borrow the tuple.

| Call | Successful result |
| --- | --- |
| `bundle_number(context, item)` | The integer field |
| `bundle_value(context, item)` | The floating-point field when the flag is true, its negation otherwise |
| `bundle_x(context, item)` | Sum of the two samples’ `x` fields with checked addition |
| `bundle_first(context, item)` | One owned reference to the first sample |
| `bundle_last(context, item)` | One owned reference to the last sample |
| `bundle_choose(context, item)` | One owned reference to the first sample if the flag is true, the last otherwise |

Release the tuple and each returned reference independently, even when
they refer to the same sample. The [runtime test](../testing/rc_program.coil)
stores the tuple in a shared object so Coil keeps the heap representation.

Format 35 uses the enum allocator with tag `0xffffffff` for these tuples.
The adapter accepts scalar fields and borrowed references. It recognizes
an entry block starting with consecutive reads of slots zero through
at most fifteen from one borrowed parameter. It checks storage and the
last slot once before reading fields. A straight-line
selector retains the returned field once after the storage check succeeds.
Scalar functions can borrow several fields at once. For example, `bundle_x`
checks each sample before reading its coordinate, without retaining either
sample. A failed read exits before the next read.

A vector field returned by a borrowed accessor can require a copy.
For the single-block sequence `productload`, `cow.share`, safepoint and
`rc.inc`, the adapter checks the field access and calls
`coil_native_cow(context, field, 0)`. It checks the context for failure
before retaining the returned handle once. A pinned vector may produce a
different handle. The original field stays with its parent. Release the
result independently. The [buffer accessor](../testing/self_block.coil)
and [native test](../tests/self_emit.c) exercise sharing, copying and
failure with `--coil-unwind panic`.

For `bundle_choose`, Coil retains both references in the entry block and
drops one on each return path. Armature verifies that both branches
contain only a release and a return of the other field. Since the caller
keeps the tuple alive, the generated code can defer ownership acquisition
until the return. It retains only the selected reference, including when
both fields refer to the same sample.

To read a reference inside a nested object, use the same archive with
these selectors.

```bash
scripts/archive-object.sh target/construct.ccoil pair_child,pair_choose \
    x86_64 target/children.o --coil-unwind product_bail --unwind-tables
```

Both functions borrow a tuple of type `(Pair, bool, Pair)`.
`pair_child(context, item)` returns the second sample in the first pair.
`pair_choose(context, item)` returns that sample when the flag is true,
or the first sample in the last pair otherwise. Only the selected pair
is dereferenced. Each successful call returns one owned sample and
leaves both pairs borrowed. A failed storage check calls the handler
without retaining a sample.

Keep the tuple rooted by the caller and pass the exact declared type.
The storage checks cannot identify the source type of an arbitrary
handle. Cross-block borrows require a read-only body. Consuming tuple
selectors still require additional ownership handling.

### Return an enum variant

Use the same [constructor archive](#return-a-new-class-instance) to emit
three functions returning a managed `Event` handle.

```bash
scripts/archive-object.sh target/construct.ccoil empty,reading,saved \
    x86_64 target/events.o --coil-unwind product_bail --optimize
```

| Call | Result |
| --- | --- |
| `empty(context)` | Frozen `Event::Empty`, which Coil can reuse |
| `reading(context, x, y, active)` | `Event::Reading` with I64, F64 and Bool payload words |
| `saved(context, point, n)` | `Event::Saved` with a borrowed sample and an I64 |

Keep the borrowed sample live through the call. Coil's allocator copies
the payload and retains its references. The generated code checks for
failure before retaining the new variant for the caller. Unit variants
skip the retain. Follow the [runtime calling convention](#retain-through-coils-native-runtime)
and propagate any failure before using the result.

The format 35 adapter accepts a final enum allocation with up to 16
payload words, the capacity of the packed tracing metadata. It checks
the scalar, byte and reference layouts against the inputs. If the
archive omits the layout, the adapter derives it from the MIR types.
This form borrows payload references from parameters. For children created
inside the function, see [recursive construction](#build-a-recursive-enum).
For specialized multi-result constructors see
[return an enum as separate words](#return-an-enum-as-separate-words).
Variants with custom drop handlers remain unsupported.
To confirm which body a caller uses, check `coil dissect --mir` for a
single `call.heapref` result and match the label to the constructor.

### Build a recursive enum

Use the boxed constructor and reader from Coil’s binary trees benchmark.
The [C harness](../tests/binary_trees.c) supplies the runtime hooks and
checks the tree on success and the cleanup queue on failure.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/binary_trees.coil -o target/binary_trees.ccoil
scripts/archive-object.sh target/binary_trees.ccoil bottom_up,item_check \
    x86_64 target/binary_trees.o --coil-unwind report_panic --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-binary-trees \
    tests/binary_trees.c target/binary_trees.o
scripts/check-binary-runtime.sh target/binary_trees.o
```

Pass a nonnegative depth to `bottom_up(context, depth)`. On success the
caller owns the returned tree. A depth of zero produces an interned leaf.
`item_check(context, tree)` borrows the tree and returns its node count.
Release the root once with `coil_native_rc(context, tree, 1)` after its
last use. Both functions use the native stack. Limit depth to fit both
the stack and the exponentially growing tree.

Check the context for panic before using a result. The constructor calls
`coil_native_alloc` with the children in field order. The allocator copies
and retains the fields. Once the parent has been retained, the constructor
releases each temporary child. On failure it reports the source site
and passes two words to `queue_cleanup` for each unwinding constructor frame.

| Failure in this frame | First word | Second word |
| --- | --- | --- |
| Arithmetic, leaf allocation or first child | 0 | 0 |
| Second child | First child | 0 |
| Parent allocation | First child | Second child |

Copy the words before the hook returns. Drain the queue by releasing
each nonzero word once, including repeated handles. The last child
needs a queue slot even though the archive transfers it directly to the
parent. Do not release the placeholder returned by a failed call.

The format 35 importer supports a sequence of 2 to 16 direct self calls
followed by an enum allocation that consumes all children in call order.
Each arm can have a different number of children. Up to 16 fields can
mix children with scalar arguments or locally computed scalars. Scalar
arithmetic between calls runs in source order. The importer checks that
the ownership mask and field layout agree with the children. Recycled
slots and partial transfers are unsupported here. The
[wide fixture](../adapters/fixtures/wide_tree.coil) exercises all 16 fields.

On Linux x86-64, the last command links the boxed functions to Coil’s
allocator. A C driver reproduces the benchmark and compares its checksum
with the native program. Coil’s own entry point uses specialized
multi-result calls, so the test replaces that entry point. Run
`scripts/check-binary-trees.sh --cross` to also test the failure paths
on AArch64 and RV64 under QEMU.

### Read an enum passed as separate words

Coil can pass a tree’s children and tag directly to a specialized reader,
skipping the allocation of the outer node. Select both the specialized
reader and the boxed reader it calls. Quote the selection so the shell
preserves `$words`. The following example also selects the boxed
constructor to exercise the complete benchmark.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/binary_trees.coil -o target/tree_words.ccoil
scripts/archive-object.sh target/tree_words.ccoil 'bottom_up,item_check,item_check$words' \
    x86_64 target/tree_words.o --coil-unwind report_panic --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-tree-words -DREAD_WORDS \
    tests/binary_trees.c target/tree_words.o
scripts/check-expression-runtime.sh --tree-words target/tree_words.o
```

The [C harness](../tests/binary_trees.c) binds the symbol `item_check$words`
as `check_words(context, left, right, tag)`. For a leaf pass three zero
words after the context. For a node pass two live borrowed handles and
tag 1. The handles may refer to the same tree. Keep both alive through
the call and check the context before using the signed 64-bit result.
The reader ignores inactive fields and never acquires or releases a child.

This form accepts one to fifteen `maybe_obj` parameters followed by a
64-bit tag. The entry must compare the tag with zero and branch to two
returning arms. Only the nonzero arm can convert payload words to borrowed
references and pass them to scalar-returning helpers. The caller must
guarantee valid handles for that arm. The importer checks the guard,
casts and call signatures before emitting code.

On Linux x86-64 the last command runs Coil’s original driver with
Armature’s boxed constructor and both readers. Coil still produces the
specialized multi-result constructors. Run `scripts/check-binary-trees.sh --cross`
for both optimization modes, inactive fields and failure propagation on
x86-64, AArch64 and RV64.

### Return an enum as separate words

Select both constructors and both readers to pass an unboxed tree root
between Armature functions. This saves one allocation per non-leaf root.
The boxed constructor still builds the subtrees.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/binary_trees.coil -o target/split_tree.ccoil
scripts/archive-object.sh target/split_tree.ccoil \
    'bottom_up,item_check,item_check$words,bottom_up$words' x86_64 target/split_tree.o \
    --coil-unwind report_panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-split-tree -DREAD_WORDS -DBUILD_WORDS \
    tests/binary_trees.c target/split_tree.o
scripts/check-expression-runtime.sh --build-words target/split_tree.o
```

For C callers, use the target’s standard struct return convention. The
compiler supplies the hidden result pointer. Here is the declaration
for GCC or Clang on the three Linux targets.

```c
#include <stdint.h>
struct tree_words { uintptr_t child[2], tag; };
extern struct tree_words build_words(void *context, int64_t depth)
    __asm__("bottom_up$words");
```

Pass a nonnegative depth and check the context before reading any field.
Tag 0 denotes a leaf with both children zero. Tag 1 transfers one owner
per child to the caller. Pass the two children and the tag to
[`item_check$words`](#read-an-enum-passed-as-separate-words) as borrowed
arguments. After the last use, release each owned child exactly once
with `coil_native_rc(context, child, 1)`, even if the handles are equal.

A failure before the second call queues one zero word. If the second
call fails, the queue holds the first child. Each nested boxed frame
still queues two words. Use the count supplied to the cleanup hook.
Ignore the result on panic. No partial result is published.

The adapter accepts scalar inputs, a branch and two direct returns.
One arm returns zeros. The other constructs 2 to 15 children with
consecutive boxed calls and transfers them in order, followed by tag 1.
The final child needs no cleanup slot because no further call can fail.
The Linux x86-64 test bridge adapts the struct return to Coil’s private
register convention for the original benchmark. To include the temporary
trees that use region storage, select the [region constructors](#build-trees-in-a-region)
as well.

### Build trees in a region

Coil can generate a second constructor for temporary trees whose lifetime
ends together. Select `bottom_up$region` for a boxed root and
`bottom_up$region$words` for separate child handles and a tag. Include
the boxed function whenever you select its split entry. The two forms
use the same C signatures as their ordinary counterparts.

The first example runs a fixed-capacity arena through every allocation
failure up to depth five. Change all occurrences of `x86_64` to
`aarch64` or `riscv64` to run under QEMU.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/binary_trees.coil -o target/region_tree.ccoil
scripts/archive-object.sh target/region_tree.ccoil \
    'bottom_up$region,item_check,item_check$words,bottom_up$region$words' \
    x86_64 target/region_tree.o --coil-unwind report_panic --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
target/armature-emit x86_64 --region-runtime >target/region_allocator.o
scripts/run-linux-fixture.sh x86_64 target/check-region-tree \
    tests/region_trees.c target/region_tree.o target/region_allocator.o
```

The object emitted with `--region-runtime` provides `arm_region_enum`,
[`arm_region_instance`](#build-class-instances-in-a-region) and
[`arm_region_drain`](#release-counted-fields-in-a-region) from
[the host header](../adapters/region.h). It needs no external
symbols. For an in-process compiler, import
`coil::arena::region_enum_allocator` and add the returned graph to your
module under that name.

Implement the `coil_native_region_alloc` hook to select the current
region and translate allocation failure into a runtime panic. This
example uses a private host context with the panic word at offset zero.
When embedding Coil, use a side table or a thread-local binding to find
the region for Coil’s own context. Keep the underlying storage alive.

```c
#include "region.h"  // compile with -Iadapters

struct host {
    uintptr_t panic;
    struct arm_region region;
};

void *coil_native_region_alloc(void *context, uintptr_t kind,
                               const uintptr_t *words, uintptr_t count,
                               uintptr_t extra) {
    struct host *host = context;
    uintptr_t *object = arm_region_enum(&host->region, kind, words, count, extra);
    if (!object) host->panic = 2;
    return object;
}
```

Initialize the host before use, for example with
`uintptr_t storage[512];` and
`struct host h = {0, arm_region_init(storage, sizeof storage)};`.
Use separate buffers and cursors for concurrent builds. Reinitialize
the cursor to reuse the buffer after all handles have expired.

The allocator uses 72 bytes for zero to four fields and
`72 + 8 * count` bytes for five to sixteen fields. The latter payload
immediately follows its header, so the buffer must stay at a fixed
address. The allocator checks alignment, count and remaining capacity
before writing. On rejection it returns null and leaves the cursor
unchanged. The host can retry with a fresh chunk while retaining earlier
chunks. The input field array must be readable, aligned and disjoint
from the destination. Supply trusted tracing metadata and keep referenced
objects alive for the entire region. The allocator does no reference
counting or destructor registration.

* `kind` is 2. The low 32 bits of `extra` hold the tag and the upper
  32 bits hold two tracing bits per field. A unit variant has zero
  words and may use a shared immortal handle.
* Copy the words before returning. For arena storage, return a valid
  immortal enum handle. The reference-count hooks must leave its storage
  intact. On allocation failure set the context panic state and return
  zero. The same [cleanup rules](#build-a-recursive-enum) apply.
* The host controls when the region opens and resets. Finish all reads
  and drain any cleanup queue before resetting. Never let a region
  handle escape into a longer-lived object.

The importer accepts recursive enum constructors with scalar arguments.
It checks the boxed allocation IDs against the archive’s region metadata
and matches the split entry to the same boxed function. Heap and region
constructors cannot be substituted for each other in child calls.

For a Linux x86-64 integration test, link both allocation strategies
into Coil’s original driver. The [test host](../tests/region_runtime.c)
resets its arena at the next temporary build because this driver has
finished reading the previous tree by then. Its long-lived tree stays
on Coil’s heap. The test checks that both constructors and the reader
ran and compares the output with Coil’s native checksum.

```bash
scripts/archive-object.sh target/region_tree.ccoil \
    'bottom_up$region$words,bottom_up$words,item_check$words,item_check,bottom_up,bottom_up$region' \
    x86_64 target/both_trees.o --coil-unwind report_panic --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
scripts/check-expression-runtime.sh --region-words target/both_trees.o
```

### Match a borrowed enum

Compile the match functions from the [same archive](#return-a-new-class-instance).
They take the runtime context and a borrowed `Event` handle. Keep the
handle live for the duration of the call.

```bash
scripts/archive-object.sh target/construct.ccoil is_empty,reading_value,reading_float,saved_x,saved_value \
    x86_64 target/matches.o --coil-unwind product_bail --optimize
```

| Call | Result |
| --- | --- |
| `is_empty(context, item)` | Bool indicating whether the item is `Event::Empty` |
| `reading_value(context, item, fallback)` | The I64 from an active reading, otherwise the I64 fallback |
| `reading_float(context, item)` | The F64 from any reading, otherwise `-1.0` |
| `saved_x(context, item)` | The saved sample’s I64 field `x`, otherwise `-1` |
| `saved_value(context, item, fallback)` | An owned reference to the saved sample or to the fallback sample |

A different tag takes the ordinary miss branch without inspecting storage.
On a hit, the adapter checks the last requested slot before loading the
payload from inline or spilled storage. Null handles, wrong object kinds
and missing slots take the helper failure path with reason zero.
As with other managed calls, pass a valid Coil object of the declared
type. The runtime cannot validate an arbitrary pointer.

The adapter accepts unit variants and up to 16 consecutive I64, F64,
Bool or heap reference bindings immediately before the match branch.
A borrowed enum keeps its payload references alive. A scalar field read
like `saved_x` adds no retain. For `saved_value`, keep both inputs alive
through the call and release the returned reference once when finished.
The selected path must end with an unconditional retain of the exact
value it returns. A failed match check transfers no ownership.

A matched reference may itself hold a result field. For example, Armature’s
[`call_result`](../src/armature/ir.coil) returns the width stored in a
direct call or reads `proto.result` from an indirect call. Only the matching
arm can read the prototype. The parent stays borrowed, and the caller owns
one reference to the selected width. On a non-call node the helper returns
the frozen `Width::I64` variant.

In an exhaustive match, Coil can omit the last tag test and read
the remaining variant’s fields directly. The adapter accepts consecutive
fields starting at slot zero at the beginning of the final arm. Scalar
calculations and read-only recursive traversals can follow those fields.
The adapter checks storage before reading and
relies on the compiler’s exhaustiveness guarantee to identify the variant.

Cross-block payload borrows require that the function leave existing
objects unchanged. A return arm may initialize fresh storage or obtain
a frozen variant, since neither changes the borrowed input. The adapter
checks the runtime failure flag on those paths too. It rejects payload
uses reachable from a miss, even when the archive lists the reader before
the match. Owning match parameters are still unsupported.

### Traverse a recursive enum

Coil’s `examples/tree.coil` defines a leaf and a node with a value and
two child trees. The last match arm computes
`v + sum_tree(left) + sum_tree(right)`. To compile just the traversal,
build the [archive driver](#compile-selected-functions-from-a-coil-archive) and run the following
from the Armature checkout.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/tree.coil -o target/tree.ccoil
scripts/archive-object.sh target/tree.ccoil sum_tree x86_64 target/tree.o \
    --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-tree tests/sum_tree.c target/tree.o
```

`sum_tree(context, tree)` returns a signed 64-bit sum. Keep the root
and its descendants alive and unchanged through the call. Shared subtrees
are visited once per incoming edge. Each child is borrowed from the parent
without a retain or release. The traversal uses native recursion, so the
tree must be acyclic and its depth must fit the thread stack.

The adapter accepts direct calls to the same scalar function on reference
fields bound by a read-only match. Each recursive return
checks the panic flag before using the result. If the first addition
overflows, the right child is never visited. The [test harness](../tests/sum_tree.c)
shows the panic handler and checks the source sites at each caller.
On x86-64 Linux, `scripts/check-tree.sh` also links both versions of the
traversal into Coil’s original program. Coil allocates and releases the tree,
and the test checks that the Armature function ran and the program printed
`6`. Use `--cross` to run the C harness on AArch64 and RV64 under QEMU.

### Evaluate a branching expression tree

`examples/perf/enum_payload_walk.coil` from Coil evaluates four kinds of
expression. The binary arm evaluates both children with the same two
integer parameters. The conditional arm evaluates the condition and only
the selected child. To generate an AArch64 object from a Linux host, run

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/enum_payload_walk.coil -o target/eval.ccoil
scripts/archive-object.sh target/eval.ccoil eval aarch64 target/eval.o \
    --coil-unwind report_panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh aarch64 target/check-eval tests/eval.c target/eval.o
```

The C signature is `int64_t eval(void *context, void *expr, int64_t x,
int64_t y)`. Use the same context and root lifetime as for
[`sum_tree`](#traverse-a-recursive-enum). Every path to a recursive use
must pass through the binding of that child. A failed tag check takes
the miss edge without loading any fields. A child from a different
variant cannot be used there, even when both variants have identical
storage. The order of blocks in the archive does not affect this check.

Consecutive tests on the same handle can reuse a checked tag when the
next block has only one incoming edge. The first test checks the handle
and enum kind. A selected arm still validates the storage format, inline
capacity or spill pointer, and payload length before reading any field.
A join or an intervening operation keeps a separate tag check.

Keep the traversal read-only. The adapter rejects calls to other helpers
or mutations anywhere in a traversal that recursively borrows a payload.
It checks each recursive result for panic before proceeding to the next
child. The [evaluator harness](../tests/eval.c) checks skipped branches,
nested panic sites, arithmetic overflow and signed remainders.
On Linux x86-64, `scripts/check-eval.sh --cross` also compares both builds
against the original Coil program using all 64 trees over 200 rounds.

### Build and evaluate expression trees

To use both functions from the same object, select them together.
The last command runs Coil’s original benchmark driver on Linux x86-64
and compares its checksum with the native build.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/enum_payload_walk.coil -o target/expression_trees.ccoil
scripts/archive-object.sh target/expression_trees.ccoil build,eval \
    x86_64 target/expression_trees.o --coil-unwind report_panic --defer queue_cleanup \
    --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-expression-trees \
    tests/expression_trees.c target/expression_trees.o
scripts/check-expression-runtime.sh target/expression_trees.o
```

Call `build(context, depth, seed)` with a nonnegative depth and a signed
64-bit seed. Bound the depth to fit the native stack and available heap.
Check the context for panic before using the returned handle. On success
you own the root. Pass it to `eval(context, root, x, y)` as often as
needed, checking for panic after each call. Release the root once with
`coil_native_rc(context, root, 1)` when finished, including after an
evaluation failure.

The widest arm sets the cleanup queue width for the constructor.
`Bin(op, left, right)` owns fields 1 and 2 (mask 6), while
`If(condition, yes, no)` owns all three (mask 7). Both use three cleanup
words. A failed binary allocation queues `[left, right, 0]`. Overflow
while evaluating the third conditional child’s arguments queues
`[condition, yes, 0]`. Copy and drain these words as described for
[recursive enums](#build-a-recursive-enum).

Run `scripts/check-expression-trees.sh --cross` to test allocation
failures and checked arithmetic on x86-64, AArch64 and RV64. The
[C harness](../tests/expression_trees.c) verifies the cleanup order,
reference counts and results for a range of depths, seeds and inputs.

### Match an enum in a vector scan

Use the [constructor fixture](#return-a-new-class-instance) and select the
predicate along with its caller.

```bash
scripts/archive-object.sh target/construct.ccoil --closure any_positive \
    x86_64 target/events.o --coil-unwind report_panic --defer queue_cleanup
```

`any_positive(context, events)` borrows a `Vec<Event>`. It returns true
as soon as an `Event::Saved` contains a sample whose `x` field is positive.
Other variants skip the predicate. The caller keeps the vector alive
and checks the context for panic before using the Boolean result.

The scan retains each event. On a hit it retains the sample before
releasing the event, then passes the sample to `positive`. On a miss it
releases just the event. The importer verifies the parent is still live
when acquiring the payload and checks releases on both paths.

Coil can omit a cleanup slot for an enum held only across a match.
Armature appends a slot for each such temporary after the declared MIR
homes, in archive instruction order. This covers failures in the extra
tag and payload checks. Use the count supplied to the
[queue hook](#defer-releases-after-an-owning-read-fails) to copy all
words, including the extra slots. For this fixture the hook receives

| Failure | Cleanup words |
| --- | --- |
| Vector bounds or loop increment | `[0, 0]` |
| Event tag or payload storage | `[0, event]` |
| Predicate call after the handoff | `[sample, 0]` |

### Compare borrowed values

Use the [constructor archive](#return-a-new-class-instance) and the
matching Coil runtime. For example, compile these four functions together.

```bash
scripts/archive-object.sh target/construct.ccoil \
    same_event,has_payload,same_text,different_text \
    x86_64 target/comparisons.o --coil-unwind product_bail --optimize
```

All four take the context first and return a Boolean. Keep each argument
alive through the call. None transfers ownership.

| Call | Successful result |
| --- | --- |
| `same_event(context, a, b)` | Structural equality of two `Event` values, including their payloads |
| `has_payload(context, item)` | Whether the event differs from `Event::Empty` |
| `same_text(context, a, b)` | Equality of string contents, including slices |
| `different_text(context, a, b)` | Inequality of string contents |

The format 35 equality instruction specifies how to compare its operands.
Armature calls `coil_native_eq(context, a, b)` for structural equality and
`coil_native_str_eq(context, a, b)` for strings. Both return a word holding
zero or one. The adapter checks the context before negating a result for
`!=`. On failure the unwind hook receives reason zero and the comparison
site. Propagate the failure before using the placeholder result.

The adapter accepts borrowed heap parameters on both sides. A structural
comparison may also use a unit variant constructed immediately beforehand.
The runtime supplies this frozen value through `coil_native_alloc` and may
reuse an existing object. A failed allocation stops before the comparison.
Scalar joins preserve short-circuit evaluation when the function later
returns a managed reference. Other temporary objects and consuming
operands need separate lifetime handling.

### Scan a vector of managed values

Compile the [constructor fixture](#return-a-new-class-instance) and select
its search function with both panic hooks enabled.

```bash
scripts/archive-object.sh target/construct.ccoil contains_event,overlap x86_64 \
    target/search.o --coil-unwind report_panic --defer queue_cleanup
```

Call `contains_event(context, events, needle)` with a borrowed `Vec<Event>`
and a borrowed `Event`. The Boolean result is false for an empty vector.
The loop compares payloads and stops at the first match. Keep both inputs
alive until the function returns and check the panic state before using
the result.

Call `overlap(context, left, right)` with two borrowed `Vec<string>`
values to search for any common string. Passing the same vector twice is
valid. The inner loop retains a second element while the outer element
remains live. Both are released before an early return.

Each retained element occupies a numbered cleanup slot (a MIR home).
It can cross branches, compare against another live element, a borrowed
argument or a unit variant, and pass to a borrowed helper in the same
group. A slot must be cleared and its value released before reuse.
The verifier checks the contents of every slot at each control-flow join.
Mutations of the scanned vectors are unsupported.

On panic, the [cleanup hook](#defer-releases-after-an-owning-read-fails)
receives one word per slot in slot order. Queue one release per nonzero
word, even when two words hold the same handle. For `overlap` the
possible states are

| Failure | Cleanup words |
| --- | --- |
| Outer index or outer increment | `[0, 0]` |
| Inner index or inner increment | `[outer, 0]` |
| String comparison | `[outer, inner]` |

`scripts/check-self-emit.sh --cross` exercises this path by compiling
Armature’s own `armature::ir::has_float` loop. It checks all 25 width tags,
including early returns, then injects a failed bounds check before a retain
and a malformed enum header after one.

For a nested match, the compiler can retain a payload and immediately
release the parent without assigning the payload a home. Use the same
`--defer` hook. Armature assigns the retained payload a temporary cleanup
slot after the compiler's explicit homes. The parent must still be live
at the retain. If the payload tag check fails after the parent release,
only the payload slot remains live for that pair. Each successful path
must release the payload before reusing its slot.

### Read a retained field or row after a call

Select the scan functions with `--closure` to include their predicates.
Use the same [constructor fixture](#return-a-new-class-instance) and
[cleanup hook](#defer-releases-after-an-owning-read-fails) as above.

```bash
scripts/archive-object.sh target/construct.ccoil --closure active_total,sum_heads \
    x86_64 target/totals.o --coil-unwind report_panic --defer queue_cleanup
```

Both functions take the runtime context and a borrowed vector handle.
They return a signed 64-bit total. Check the context for panic before
using it.

| Call | Vector type | Values included |
| --- | --- | --- |
| `active_total(context, samples)` | `Vec<Sample>` | Positive `x` values of active samples |
| `sum_heads(context, rows)` | `Vec<Vec<int>>` | First integer of each nonempty row |

After the predicate returns, the loop can read fields, check a length or
index the retained element while its cleanup slot is live. A failed
predicate reports both the inner and outer sites. The scan queues its
element once. A failed field or index check queues that same element.
The example loops release the element before adding its value to the
total, so addition overflow queues a zero word.

A helper may mutate its arguments. In a scan with cleanup slots, use a
function parameter or an explicitly retained element for each read.
The adapter rejects reads through an unrooted intermediate reference
or a released element.

### Use one-word options and results

For certain types Coil can store the variant and its payload in one
word. Check `coil dissect --mir` for `niche_opt` or `niche_res` in the
function signature. These are separate from boxed enum handles and
multiword results. Compile the [constructor archive](#return-a-new-class-instance)
and select the following functions.

```bash
scripts/archive-object.sh target/construct.ccoil \
    optional_x,optional_value,optional_empty,maybe_sample,result_x,result_error,outcome,status \
    x86_64 target/niche.o --coil-unwind product_bail --optimize
```

Each call takes a runtime context first. Keep borrowed inputs live
until the call returns. No variant allocation is needed.

| Call | Result |
| --- | --- |
| `maybe_sample(context, point, take)` | An owned `Some(point)` if `take` is true, otherwise `None` |
| `optional_empty(context, option)` | True for `None` |
| `optional_x(context, option)` | The sample’s `x` field or `-1` for `None` |
| `optional_value(context, option, fallback)` | An owned sample selected from the option or fallback |
| `result_x(context, result)` | The successful sample’s `x` field or `-1` for an error |
| `result_error(context, result, fallback)` | An owned error sample or the retained fallback on success |
| `outcome(context, good, bad, success)` | An owned `Ok(good)` or `Err(bad)` |
| `status(context, bad, success)` | Zero for `Ok(())` or the retained sample for `Err(bad)` |

In these examples `Option<Sample>` is zero for `None` or a sample pointer
for `Some`. Release each owned nonzero result once. For
`Result<Sample, Sample>`, the low bit of the aligned pointer is clear
for `Ok` and set for `Err`. The adapter removes the error bit before
accessing the sample. For an owned result, pass the entire tagged word
to Coil's reference counter, which recognizes both variants. A tagged
word is not a pointer you can dereference. The `status` example uses
`niche_opt` for `Result<(), Sample>` because success has no payload.
Check the MIR layout for each signature and pass valid Coil values.

The reader accepts borrowed inputs. Every path from entry to a payload
cast must prove the expected variant of the same parameter. For example,
after testing that `item` is `Some`, both arms of an unrelated branch
can rejoin and read `item`’s payload. Separate tests on the two arms also
work when both successful edges establish `Some`. A path from `None`
that bypasses the test makes the cast invalid. A test on a loop backedge
alone cannot guard the first iteration.

The [branch fixture](../testing/sections.py) exercises these forms with
Coil format 35 archives. The [runtime test](../tests/niche.c) checks the
selected references and retain counts. The guard adds no runtime calls.
A newly wrapped borrowed parameter must end with an
unconditional retain of the encoded word. A zero literal needs no retain
in `niche_opt` returns.
Multiword results are still unsupported.

#### Return an option or result unchanged

The [forwarding example](../adapters/fixtures/forward.coil) selects one of
two one-word inputs. Build both calling conventions in the same object.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/forward.coil -o target/forward.ccoil
scripts/archive-object.sh target/forward.ccoil \
    'pick_option,pick_result,pick_option$own,pick_result$own' \
    x86_64 target/forward.o --coil-rc --optimize
```

Call each function with `(context, a, b, first)`. Pass the encoded words
unchanged and use C `_Bool` for `first`. True selects `a` and false selects
`b`. The return preserves the entire selected word, including zero for
`None` and the error bit for `Err`.

* `pick_option` and `pick_result` borrow both inputs and retain the selected
  word. The caller keeps its original references.
* The `$own` entries take both inputs, release the other word and transfer
  the selected owner. If both words refer to the same object, supply two
  owners.

Release each nonzero result once. Coil's reference counter accepts a
zero word for either operation. The adapter checks that the returned
parameter has the declared MIR encoding. A plain heap reference or a
different tag layout cannot substitute for it.

#### Pass an option or result through a call

In the same example, `relay_option` and `relay_result` call the borrowed
selectors and return the selected word. Use `--closure` to include their
definitions and `--coil-unwind` to propagate a panic from the call. Run
the [C test](../tests/forward.c) with its test runtime on x86-64 Linux.

```bash
names='relay_option,relay_result,relay_empty,choose_option,choose_result'
names+=',picked_empty,picked_error,picked_value,picked_failure,picked_success'
names+=',pick_option$own,pick_result$own'
scripts/archive-object.sh target/forward.ccoil --closure "$names" \
    x86_64 target/relay.o --coil-unwind relay_bail --optimize --debug-lines --unwind-tables
cc -std=c11 -O2 -Wall -Wextra -Werror tests/forward.c target/relay.o -o target/check-relay
target/check-relay
```

For a trapping build, `--coil-rc` also accepts these calls. Neither
mode needs a deferred-release hook for the relay itself.

The debug rows identify the calls in the Coil source. The unwind tables
let a native stack walker traverse the relays.

The relay takes the same arguments as its selector. The callee retains
the selected word once. The relay checks the context before handing that
owner to its caller, with no second retain. If the context indicates a
panic, the relay reports reason zero at its call site and returns a zero
placeholder. Check the context to distinguish a panic from `None`.

A borrowed function returning a one-word option or result can choose a
different source on each branch. The helper and caller must agree on
the MIR encoding. A call that produces an owner must be the last
instruction of its block and the block must return that exact result.
A call returning a single scalar can run earlier, including as the
condition of a branch.

For example, call `choose_option(context, a, b, first)` with the same
encoded words as `pick_option`.

* If `token_empty(a)` is true, the function retains and returns `b`
  regardless of `first`.
* Otherwise it returns the owner from `relay_option(a, b, first)`.
  The relay and the caller both check the context before returning.

Similarly, `choose_result` returns the retained first input when `first`
is true and calls `relay_result` otherwise. Both preserve the error bit.
If a helper panics, every calling frame reports its own call site, from
the innermost caller out. The [runtime test](../tests/forward.c) checks
that a pending panic after the predicate skips both arms.

#### Test a returned tag and release the temporary

The same object exports two Boolean predicates. Both take
`(context, a, b, first)` and borrow the two encoded arguments.

| Predicate | Returns true when |
| --- | --- |
| `picked_empty` | The option selected by `pick_option` is `None` |
| `picked_error` | The result selected by `pick_result` is `Err` |

The selected word belongs to the predicate. On success it tests the
tag, releases the entire word once and branches using the Boolean.
This also passes zero to the reference counter for `None`. For an
error the release receives the tagged word, even if both arguments
refer to the same object. The caller keeps its original references
and receives only a C `_Bool`.

The adapter accepts this sequence in scalar-returning borrowed functions
with either `--coil-rc` or `--coil-unwind`. While the temporary is live,
only a tag test, integer literals and comparisons are allowed. The
release must name the tested owner in the same block. A panic during
the call bypasses both the test and the release. Check the context
before interpreting a false return in unwind mode.

#### Return a payload from a temporary

The [forwarding example](../adapters/fixtures/forward.coil) also shows
how to return an owned reference from a helper's one-word result.
Use the same object and call each function with
`(context, a, b, first, fallback)`. Pass two borrowed encoded words,
a C `_Bool` and a borrowed `Token` pointer. The helper selects `a` when
`first` is true and `b` otherwise.

| Function | Transfers the selected payload | Returns the fallback |
| --- | --- | --- |
| `picked_value` | `Some` | `None` |
| `picked_failure` | `Err` | `Ok` |
| `picked_success` | `Ok` | `Err` |

On a match, the caller receives the helper's owner without another
retain. The error path clears the low bit before returning the pointer.
On a miss, the function releases the original encoded word, then
retains the fallback. The fallback can refer to the same object as
either input. Keep all arguments live until the call returns and
release the returned pointer once on success.

This form requires a call at entry, a tag check on the returned word
and two immediate return blocks. The adapter verifies the branch that
guards each payload conversion. No cleanup hook is needed because
neither arm makes another fallible call. If the helper panics, the
caller propagates the panic before touching the payload or fallback.

#### Transfer the payload or fallback on last use

When the caller can give up all three references, select the consuming
entries from the [forwarding example](../adapters/fixtures/forward.coil).
The archive driver includes their consuming helpers with `--closure`.
The [C test](../tests/owned_forward.c) checks the order of releases,
aliases and the cleanup queue.

```bash
scripts/archive-object.sh target/forward.ccoil --closure \
    'picked_value$own,picked_failure$own,picked_success$own' \
    x86_64 target/owned-forward.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables --optimize
cc -std=c11 -O2 -Wall -Wextra -Werror tests/owned_forward.c target/owned-forward.o -o target/check-owned-forward
target/check-owned-forward
```

Pass `(context, a, b, first, fallback)` with the same encodings as
[above](#return-a-payload-from-a-temporary). Transfer one owner per
nonempty input and one for the fallback, even when the pointers alias.
The selector releases the unchosen word. On a match the wrapper
releases the fallback and returns the payload, clearing the low bit
of an `Err`. On a miss it releases the original encoded word and
returns the fallback. Neither path retains a reference.

On success release the returned pointer once. If the selector panics,
both encoded arguments have already moved into it. Only the fallback
goes to `queue_cleanup`. Check the context before using the return value.

#### Read a field from a temporary payload

Use the same archive with `--coil-unwind` and `--defer`. The field guard
can fail while the function still owns the selected value. Link the
[test runtime](../tests/tag_fields.c) to exercise both failure paths.

```bash
scripts/archive-object.sh target/forward.ccoil --closure picked_x,failure_x,success_x \
    x86_64 target/tag_fields.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables --optimize
cc -std=c11 -O2 -Wall -Wextra -Werror tests/tag_fields.c target/tag_fields.o -o target/check-fields
target/check-fields
```

All three readers take `(context, a, b, first)` and borrow their inputs.
The helper selects the first word when `first` is true. The reader
returns the selected token's integer field `x` on a match and `-1` on
a miss. Use `picked_x` for `Some`, `failure_x` for `Err` and `success_x`
for `Ok`. The reader releases the original encoded word on either
normal path. A miss skips the field load.

The call and the field read have separate panic sites. The cleanup
hook receives one word in both cases.

| Failure | Word to copy into the cleanup queue |
| --- | --- |
| The helper panics before returning an owner | Zero |
| The field guard rejects the object layout or slot | The original selected word, including its tag |

After reporting the panic, release each queued nonzero word once with
Coil's reference counter. Follow the [cleanup rules](#propagate-a-panic-to-coil)
and check the context before using the scalar result. The untagged
address used for the load never replaces the cleanup word.

#### Return a child or read nested fields from a temporary parent

The [child example](../adapters/fixtures/child.coil) selects a parent
with a borrowed helper and accesses its leaf. Compile the eight entries
together. The [C test](../tests/child.c) supplies the runtime hooks and
checks the order of ownership operations on x86-64 Linux.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/child.coil -o target/child.ccoil
scripts/archive-object.sh target/child.ccoil \
    pick,child,value,optional,maybe_child,outcome,success_child,error_child \
    x86_64 target/child.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables --optimize
cc -std=c11 -O2 -Wall -Wextra -Werror tests/child.c target/child.o -o target/check-child
target/check-child
```

Pass a live context, two borrowed parents and a C `_Bool`. True selects
the first parent. For `maybe_child`, pass option words for the parents
and an additional borrowed leaf pointer as the last argument.
For `success_child` and `error_child`, use result words instead of options.
An aligned parent pointer represents `Ok`. Set its low bit for `Err`.
Both variants require a live parent.

| Entry | Result | Caller cleanup |
| --- | --- | --- |
| `child` | Selected parent's leaf | Release the leaf once |
| `value` | Integer field `leaf.x` | None |
| `maybe_child` | Selected parent's leaf, or the fallback for `None` | Release the returned leaf once |
| `success_child` | Selected parent's leaf for `Ok`, fallback for `Err` | Release the returned leaf once |
| `error_child` | Selected parent's leaf for `Err`, fallback for `Ok` | Release the returned leaf once |

The callee supplies one parent owner. A chain of consecutive field loads
borrows each intermediate reference under that owner. Returning a leaf
requires retaining it before releasing the parent. Returning a scalar
requires only the parent release. The fallback can alias the selected
leaf. Keep the inputs live until the call returns.

A panic in the producer queues zero. A failed field check queues the
original parent, even if a nested load has already read a child. Check
the context before using the result and drain the queue as described
[above](#read-a-field-from-a-temporary-payload). The adapter requires
a single block for an ordinary parent or a checked tag branch with
two immediate return blocks for a one-word option or result.

For a last-use call, compile the consuming entries from the same
archive. The [owning test](../tests/owned_child.c) checks aliased inputs,
both branches and the cleanup queue at each failure site.

```bash
scripts/archive-object.sh target/child.ccoil \
    'optional$own,maybe_child$own,outcome$own,success_child$own,error_child$own' \
    x86_64 target/owned-child.o --coil-unwind panic --defer queue_cleanup \
    --debug-lines --unwind-tables --optimize
cc -std=c11 -O2 -Wall -Wextra -Werror tests/owned_child.c target/owned-child.o -o target/check-owned-child
target/check-owned-child
```

The `$own` entries take the same arguments as their borrowed counterparts.
Transfer one reference for each nonempty parent and one for the fallback.
Aliased arguments still need separate references. Release only the
returned leaf on success.

The selector consumes both words and releases the unselected one.
On a mismatch, the function drops the selected word and transfers
the fallback without a retain. On a match, it releases the fallback
before reading the parent, retains the leaf and releases the parent.

If the selector reports a panic, cleanup receives only the fallback.
If the field check fails, cleanup receives only the selected parent.
For `error_child$own`, only the field address loses the low bit.
Both normal release and cleanup receive the original tagged word.
The adapter checks the consuming signature, the order in which the
three cleanup slots are cleared and the tag guarding the field read.

#### Consume an option or result

When Coil emits a `$own` variant for the last use of a value, select that
exact entry. Quote the names to prevent shell expansion.

```bash
scripts/archive-object.sh target/construct.ccoil 'optional_value$own,result_error$own' \
    x86_64 target/consume.o --coil-rc
```

These two selectors consume both input positions. They return one
owned `Sample` without an extra retain. Pass the context first and
supply an independent owner for every nonempty input, even if the
sample and the fallback are the same object.

| Selector | On a payload hit | Otherwise |
| --- | --- | --- |
| `optional_value$own` | Transfer the sample and release the fallback | Release the zero word and transfer the fallback |
| `result_error$own` | Clear the error bit, transfer the sample and release the fallback | Release the successful sample and transfer the fallback |

The adapter verifies the guard and tracks the original owner through
the pointer conversion. A release consumes that owner, so a later
return of the converted pointer is rejected. Follow the
[ownership rules](#transfer-owned-parameters) for caller cleanup.
These selectors accept one-word inputs and return plain references.

#### Move a reference into an option or result

Use the consuming constructors when the caller can transfer ownership
of each input sample. The arguments and return encodings match the
[borrowed constructors](#use-one-word-options-and-results).

```bash
scripts/archive-object.sh target/construct.ccoil 'maybe_sample$own,outcome$own,status$own' \
    x86_64 target/move.o --coil-rc
```

| Call | When the flag is true | When the flag is false |
| --- | --- | --- |
| `maybe_sample$own(context, point, take)` | Transfer `point` as `Some` | Release `point` and return zero |
| `outcome$own(context, good, bad, success)` | Release `bad` and transfer `good` | Release `good` and transfer `bad` with its error bit set |
| `status$own(context, bad, success)` | Release `bad` and return zero | Transfer `bad` as an untagged error |

These calls add no retain. Release a nonzero returned word once when
finished with it. The verifier checks the source owner separately from
the encoded result and rejects an empty return with a live owner.

### Read fields from borrowed objects

With the archive driver built, compile the [product example](../adapters/fixtures/products.coil).
The example uses shared classes so Coil keeps the object parameter. For
small value classes the compiler can also generate a separate `$words`
function whose parameters are already flattened. Check the actual body
name and signature before linking.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/products.coil -o target/products.ccoil
scripts/archive-object.sh target/products.ccoil coordinate,ordinate,enabled,element,width,origin \
    x86_64 target/products.o --coil-unwind product_bail --optimize --unwind-tables
```

Supply a live native Coil context as the first argument and keep the
object alive for the call. Use Coil's native 64-bit object handles for
`point` and `series`. A pointer to a C struct has a different layout.

| Call | Result |
| --- | --- |
| `coordinate(context, point)` | I64 field from a small object |
| `ordinate(context, series)` | F64 field through the nested point |
| `enabled(context, series)` | Bool, true when the field's low byte equals one |
| `element(context, series, index)` | I64 from a checked vector access |
| `width(context, series)` | I64 length of the vector field |
| `origin(context, series)` | Retained point handle, owned by the caller |

The adapter lowers format 35 `productload` for inline and out-of-line
slots. A nested read borrows the field. A returned reference requires
the compiler's final retain and calls `coil_native_rc`. Vector accesses
also need `coil_native_len` and `coil_native_index`. These examples
cover reads on borrowed parameters. See [scalar writes](#write-scalar-fields)
for mutation. Owning product parameters are still unsupported.

A null handle, unexpected object kind, unknown storage tag or missing
slot takes the helper failure path with reason zero and the failing
read's site. See [panic propagation](#propagate-a-panic-to-coil) for
the `product_bail` contract. The runtime must provide valid, live
storage for every nonzero handle. The archive selector checks field
offsets and tags at build time against the selected Coil checkout.

### Return two scalars from a borrowed object

Use the [product example](#read-fields-from-borrowed-objects) to emit a
group that passes pairs between functions. Include the direct callees.

```bash
scripts/archive-object.sh target/products.ccoil --closure point_sum,active_or \
    x86_64 target/point-pairs.o --coil-unwind product_bail --optimize --unwind-tables
```

All six functions take the runtime context first. Keep the point or series
alive through the call. For a C caller, declare the actual two-field
structure as the return type. The following declarations use `uint64_t`
for a native handle and for a Boolean field, including the high word
of `active_words`.

```c
#include <stdint.h>
typedef struct { int64_t x; double y; } Coordinates;
typedef struct { double y; int64_t x; } Reversed;
typedef struct { double y, x; } Doubles;
typedef struct { int64_t value; uint64_t active; } Flagged;

Coordinates point_words(void *context, uint64_t point);
Reversed flipped_words(void *context, uint64_t point);
Doubles both_scaled(void *context, uint64_t point);
double point_sum(void *context, uint64_t point);
Flagged active_words(void *context, uint64_t series);
int64_t active_or(void *context, uint64_t series, int64_t fallback);
```

`point_words` reads the coordinates. `flipped_words` reverses their order,
`both_scaled` converts the integer coordinate to a double, and `point_sum`
adds the doubles. `active_words` returns the series’ `a` field and its
active flag. `active_or` returns that field when active and the supplied
fallback otherwise.

Both `--coil-rc` and `--coil-unwind` accept two scalar results in
borrowed functions. The caller and callee must agree on both source
types. A Boolean and an integer have distinct contracts even though
both occupy an entire word. There is no tuple allocation or reference
transfer. Pairs containing references and consuming entries are still unsupported.
For larger tuples, see [wide runtime results](#return-three-to-sixteen-scalars-with-a-runtime-context).

With `--coil-unwind`, a failed pair call returns two zeros in the
declared register classes. Each Armature caller checks the panic flag
before using either field. Check the context before using the result
from C too. See the [failure tests](../tests/products.c) for an example
that propagates through three frames.

### Return three to sixteen scalars with a runtime context

On Linux use `--coil-unwind` or `--coil-rc` to compile a borrowed function
that returns three to sixteen integer, Boolean or double fields directly.
Select the flattened `$words` entry that Coil emits. Use `--closure` on a
caller to include its dependencies. Both runtime modes also let you
[compile providers separately](#compile-borrowed-callees-separately).

For example, [runtime_words.coil](../adapters/fixtures/runtime_words.coil)
reads a shared object and returns its key, value and a positivity flag.
The scalar caller `read_if` selects the key or 37. A second caller
`total` passes through two functions returning groups of doubles.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/runtime_words.coil -o target/runtime_words.ccoil
scripts/archive-object.sh target/runtime_words.ccoil --closure read_if,total \
    x86_64 target/runtime_words.o --coil-unwind product_bail \
    --optimize --debug-lines --unwind-tables
```

Use ordinary C struct returns. Pass the native Coil context first,
then the live borrowed object handle. Keep the object alive throughout
the call. The public symbol names below use the GCC and Clang extension
for `$` in identifiers.

```c
#include <stdint.h>
typedef struct { int64_t key; double value; int64_t positive; } Reading;
typedef struct { double a, b, c; } Scores;
Reading reading$words(void *context, uint64_t sample);
Scores scores$words(void *context, uint64_t sample);
int64_t read_if(void *context, uint64_t sample);
double total(void *context, uint64_t sample);
```

The target ABI determines where the struct is returned. For example,
AArch64 returns three or four doubles in floating-point registers.
The C compiler supplies any hidden result pointer. Each generated caller
reuses one stack buffer sized for its widest call and reads the successful
result before another call can overwrite it. Each Boolean field occupies
a full 64-bit word with value zero or one. The adapter checks field count,
order and source types at each call.

With `--coil-unwind`, provide the [panic hook](#propagate-a-panic-to-coil).
Check the context before reading **any** result field. On failure, the
indirect buffer can contain old data. Generated callers skip those reads
and propagate the panic. Homogeneous floating-point returns clear their
result registers on the failure path. Reference fields and consuming
entries are outside this contract. Run `scripts/check-runtime-words.sh --cross`
to exercise both success and panic paths on x86-64, AArch64 and RV64 Linux.

For library use, `coil::section::retained_group_for` and
`coil::section::import_option_group_for` accept the arguments of
`retained_group` and `import_option_group`, respectively, followed by a
`coil::words::DoubleResults` value. Pass `DoubleResults::Homogeneous`
when `TargetSpec.homogeneous_double_results()` is true, otherwise
`DoubleResults::Indirect`. The target-independent entry points reject
ambiguous three- and four-double layouts.

### Write scalar fields

Use the [product example](#read-fields-from-borrowed-objects) to build
writers for both inline and out-of-line instance storage.

```bash
scripts/archive-object.sh target/products.ccoil set_x,set_y,set_active,set_origin_x \
    x86_64 target/fields.o --coil-unwind product_bail --optimize
```

Pass a live native Coil context followed by the borrowed instance handle
and new value. The caller keeps the object alive for the entire call.

| Call | Effect | Return |
| --- | --- | --- |
| `set_x(context, point, x)` | Store an I64 | Previous I64 |
| `set_y(context, point, y)` | Store an F64, preserving its bits | Previous F64 |
| `set_active(context, series, active)` | Replace the whole slot with zero or one | Previous Bool |
| `set_origin_x(context, series, x)` | Store an I64 through the shared origin point | Unit word zero |

The first three functions explicitly read the old value before writing.
The format 35 instruction `heapsetfield.num` itself yields the new value.
The compiler's scalar flag guarantees that neither the replaced value
nor the new one owns a reference. The adapter checks that the receiver
is a class instance and that the slot exists before storing. Enum
payloads are read-only. Invalid receivers or slots report reason zero
at the failed operation without writing to that slot.

The receiver can be a parameter or a checked borrow in the same block.
The caller must supply objects matching the original Coil types.
For shared objects, see [borrowed reference stores](#store-a-borrowed-reference).

### Store a borrowed reference

Use the [product example](#read-fields-from-borrowed-objects) to replace
a shared field and append a shared point to a vector inside a page.

```bash
scripts/archive-object.sh target/products.ccoil set_origin,append_point \
    x86_64 target/references.o --coil-unwind product_bail --optimize
```

Pass a live native Coil context, keep all handle arguments alive through
the call and check the context for a panic before continuing. Both
functions return Coil's unit word zero.

- `set_origin(context, series, point)` replaces the series' origin.
  The adapter calls `coil_native_set_field(context, series, 0, point)`.
  The runtime acquires the new field owner and retires the previous
  one when the objects differ. Assigning the same object twice leaves
  the owner count unchanged.
- `append_point(context, pages, index, point)` updates
  `pages[index].points`. The runtime makes the page unique with
  `coil_native_cow_index`. The adapter uses the returned page handle
  for `coil_native_cow_field`, reloads its points vector and calls
  `coil_native_array_push`. The vector acquires its own reference to
  the point. Earlier copies of the page keep their original vectors.

The value being stored must be a borrowed heap parameter. The receiver
can also come from a checked borrow in the same block. A mutation ends
earlier borrows. The page returned from a successful index uniqueness
check remains rooted in the array while its field is made unique.
A failing runtime helper stops the sequence and reports reason zero
at that instruction. Preserve the underlying runtime cause, including
an out-of-bounds index. These operations do not consume the caller's
reference. Ownership-transferring field stores and pushes still require
separate lowering.

### Call another managed function

Use `--closure` to include the direct callees from the same archive.
With the [product example](#read-fields-from-borrowed-objects) built,
compile a selector that calls three other functions.

```bash
scripts/archive-object.sh target/products.ccoil --closure pick \
    x86_64 target/pick.o --coil-unwind product_bail --optimize
```

Call `pick(context, series, index)` with a live Coil context, a borrowed
`Series` handle and an I64 index. It calls `enabled(series)` first.
If true, it returns the F64 from `ordinate(series)`. Otherwise it calls
`element(series, index)` and converts the integer result to F64.

The adapter forwards the context as the first argument of each call.
Both `--coil-rc` and `--coil-unwind` accept same-group calls between
borrowed functions returning up to sixteen scalars. Supply scalar arguments,
borrowed heap parameters or intact [one-word option and result
parameters](#pass-an-option-or-result-through-a-call). The adapter checks the original MIR
parameter and result types, including the distinction between heap
handles and I64. It rejects missing callees, owning twins, and handles
borrowed from fields or elements as call arguments. Calls may mutate
objects, so a body making calls cannot keep a row borrow across blocks.

For `--coil-unwind`, the [panic hook](#propagate-a-panic-to-coil) must
mark the context as unwinding. The callee reports the original reason
and site. Each caller then sees the context flag, reports reason zero
at its own call site and returns a zero placeholder. Preserve the
original panic when recording those frames, as `coil_native_unwind`
does. Check the context before using the outermost return value.

#### Compile borrowed callees separately

Use `--import-borrowed` once for each function supplied by another
object. For example, compile the three accessors from the
[product archive](#read-fields-from-borrowed-objects) once and link
them to a separately compiled `pick`.

```bash
scripts/archive-object.sh target/products.ccoil enabled,ordinate,element \
    x86_64 target/accessors.o --coil-unwind provider_bail --unwind-tables --debug-lines
scripts/archive-object.sh target/products.ccoil --closure pick \
    x86_64 target/pick.o --coil-unwind product_bail --import-borrowed enabled \
    --import-borrowed ordinate --import-borrowed element --unwind-tables --debug-lines
scripts/run-linux-fixture.sh x86_64 target/check-borrowed tests/borrowed.c \
    target/pick.o target/accessors.o
```

The selector reads each declaration from the same trusted archive and
omits that definition from the caller's dependency closure. Keep both
objects on the same target, archive revision and runtime mode. Forward
the same live context. With `--coil-unwind`, each object has its
own panic site table. In the [test host](../tests/borrowed.c),
`provider_bail` records an out-of-bounds read in `element`, then
`product_bail` records the call in `pick` without replacing the reason.
Keep the borrowed objects alive through the entire call.

For a trapping build, use `--coil-rc` on both sides. The optional
[trap handler](#integer-traps) comes before `--coil-rc`. It receives
`(reason, site)` for the object that detected the error. Keep each
`--sites` table with its object. If the handler returns or you omit
it, the generated code executes a hardware trap. Use `--coil-unwind`
when your host needs to recover and collect caller frames.

```bash
scripts/archive-object.sh target/products.ccoil enabled,ordinate,element,active_words \
    x86_64 target/provider.o provider_trap --coil-rc --sites 2>target/provider.sites
scripts/archive-object.sh target/products.ccoil --closure pick,active_or \
    x86_64 target/caller.o caller_trap --coil-rc --sites \
    --import-borrowed enabled --import-borrowed ordinate --import-borrowed element \
    --import-borrowed active_words 2>target/caller.sites
scripts/run-linux-fixture.sh x86_64 target/check-trapping -DTRAPPING=1 \
    tests/borrowed.c target/caller.o target/provider.o
```

The test checks successful scalar and pair calls before triggering an
out-of-bounds read in the provider. Set `-DTRAPPING=2` to exercise the
caller's check for a pending panic before it reads either result field.
Region and mixed imports still require `--coil-unwind`.

Use the ordinary entry for one or two scalar results. For three to
sixteen results, name the [flattened entry](#return-three-to-sixteen-scalars-with-a-runtime-context)
and quote the dollar sign in the shell. For example, split the
`runtime_words.ccoil` archive built above into three objects.

```bash
scripts/archive-object.sh target/runtime_words.ccoil 'reading$words,scores$words' \
    x86_64 target/fields.o --coil-unwind provider_bail --unwind-tables
scripts/archive-object.sh target/runtime_words.ccoil --closure 'expanded$words' \
    x86_64 target/expanded.o --coil-unwind middle_bail --unwind-tables \
    --import-borrowed 'scores$words'
scripts/archive-object.sh target/runtime_words.ccoil --closure read_if,total \
    x86_64 target/callers.o --coil-unwind product_bail --unwind-tables \
    --import-borrowed 'reading$words' --import-borrowed 'expanded$words'
```

Link all three objects and supply a panic hook for each. If `scores$words`
fails, the hooks run in order from `provider_bail` through `middle_bail`
to `product_bail`. Run `scripts/check-runtime-words.sh --cross` for a
complete host example including the three hooks.

Result fields must be `int`, `float` or `bool`. Arguments may mix these
scalars and borrowed heap references. Other generated suffixes, owning
parameters and niche types are excluded. The importer distinguishes a
heap reference from an integer, but a reference carries no class identity.
The host must link the actual provider for the declared function.

For in-process use, `coil::section::import_runtime_entries` takes the
same arguments as [`import_region_entries`](#compile-a-region-child-separately)
followed by a vector of `BorrowedBinding` values. For `element`, use
`new BorrowedBinding(label, "element", Width::I64, [BorrowedParam::Reference, BorrowedParam::Scalar(Width::I64)])`.
The corresponding low-level emitter argument is
`--import-borrowed LABEL,element,i64,ref,i64`. Replace `LABEL` with
the entry label from this archive. Omit the implicit runtime context.
The importer checks each declaration against the calls and rejects
duplicate and unused imports.

#### Return two scalars across objects

The same `--import-borrowed` flag works for pairs. List each provider
once per importing object. The two objects below call each other.
Use the [product archive](#read-fields-from-borrowed-objects) from
the previous example.

```bash
scripts/archive-object.sh target/products.ccoil --closure point_words,both_scaled,active_words \
    x86_64 target/fields.o --coil-unwind provider_bail --import-borrowed flipped_words \
    --debug-lines --unwind-tables
scripts/archive-object.sh target/products.ccoil --closure flipped_words,point_sum,active_or \
    x86_64 target/readers.o --coil-unwind product_bail --import-borrowed point_words \
    --import-borrowed both_scaled --import-borrowed active_words --debug-lines --unwind-tables
```

Link both objects into the same program. A call to `point_sum`
crosses the object boundary three times. On success, `point_words`
returns `(int, float)`, `flipped_words` reverses the fields and
`both_scaled` converts the integer to return two floats. On failure,
each caller checks the context before using either field. Run
`scripts/check-borrowed.sh --cross` to exercise this chain, verify
all four panic frames and test Boolean fields on the three Linux targets.

For in-process compilation, `import_runtime_group` takes the same
arguments as `import_runtime_entries` with a final vector of
`BorrowedEntry` declarations in place of the scalar bindings.
Supply every width in MIR result order. For example,
`new BorrowedEntry(label, "active_words", [Width::I64, Width::Bool], [BorrowedParam::Reference])`
corresponds to `--import-borrowed LABEL,active_words,i64+bool,ref`
in the low-level emitter. Keep the Boolean width even though it
occupies a full word in the pair.

For `reading$words`, the low-level descriptor is
`'LABEL,reading$words,i64+f64+bool,ref'`. Omit the implicit result pointer
and context. For three or four doubles use `import_option_group_for`
with `None` for option evidence unless importing options too, and pass
the [target double-result convention](#return-three-to-sixteen-scalars-with-a-runtime-context).
The importer checks all fields even when the target passes only a pointer.

For the trapping API, call `coil::section::import_trapping_group` with
the selected MIR bytes, names, handler name (or `""`), trace, static
slots, pair plan, borrowed declarations and target double-result
convention, in that order. Start with `typed::sites::Trace::new(true)`
to collect sites, an empty vector of slots and a fresh
`coil::transfers::PairEntries::new("")`. The result contains the graphs
and this object's trap sites.

#### Import a numeric option with a checked tag

When a caller releases the second result word of a numeric option,
use `--import-option` with `--coil-rc` or `--coil-unwind`. The selector supplies
both the declaration and the original provider body. The caller and
provider must come from the same trusted archive and use the same
target and runtime. For example, build the three scalar option readers
and run the [host test](../tests/option_imports.c).

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/pairs.coil -o target/options.ccoil
scripts/archive-object.sh target/options.ccoil choice,reading,maybe_flag \
    x86_64 target/providers.o --coil-unwind provider_bail --unwind-tables
scripts/archive-object.sh target/options.ccoil --closure chosen,read_or,flag_or \
    x86_64 target/options.o --coil-unwind product_bail --import-option choice \
    --import-option reading --import-option maybe_flag --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-options tests/option_imports.c \
    target/providers.o target/options.o
```

For a trapping build, use the same archive and change the runtime mode
on **both** objects. The optional trap reporter precedes `--coil-rc`,
as in the [borrowed call example](#compile-borrowed-callees-separately).

```bash
scripts/archive-object.sh target/options.ccoil choice,reading,maybe_flag \
    x86_64 target/providers-rc.o --coil-rc --unwind-tables
scripts/archive-object.sh target/options.ccoil --closure chosen,read_or,flag_or \
    x86_64 target/options-rc.o --coil-rc --import-option choice \
    --import-option reading --import-option maybe_flag --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-options-rc tests/option_imports.c \
    target/providers-rc.o target/options-rc.o
```

The caller passes the runtime context first and calls `coil_native_rc`
to release the tag once on success, including for None. A failed
call traps or unwinds before the release. The provider can return an integer,
float or Boolean payload with an I64 tag. Every return must supply
a literal zero or one as the tag or retain the second word of a
[two-word vector read](#read-a-two-word-vector-element). A pair of
arbitrary integers does not establish this property.

The importer checks provider bodies as a separate group without
external bindings. It compares each name, entry label and full MIR
signature, including the distinction between integers and references.
It checks the provider graphs again when building the caller, without
emitting their code or adding their sites to the caller's panic table.
For builders and comparisons, the importer also checks whether
[both words can be transferred](#transfer-both-option-words-across-objects).
Those consumers require `--coil-unwind` and `--defer`. Use `--coil-rc`
for calls that only release the tag. Run `scripts/check-option-imports.sh --cross`
to test both modes, including retained lane reads and failed lookups.

For in-process unwinding, call `coil::section::import_option_group` with
the arguments of `import_runtime_group` and a final
`Some(new OptionBodies(section, entries))`. For trapping calls, use
`coil::section::import_trapping_options` with the arguments of
`import_trapping_group`, inserting that same evidence immediately
before the target double-result convention. The section is a separate
CNMIR group containing exactly the option providers in the order of
their `BorrowedEntry` declarations. Exclude these entries from the
ordinary borrowed imports. The low-level emitter accepts
`--import-option LABEL,choice,i64+i64,i64,bool --option-bodies FILE`.
Repeat `--import-option` per declaration and supply one body file for
all of them. The archive wrapper handles this automatically.

### Append scalar values to vectors

The [product example](../adapters/fixtures/products.coil) also appends
to a vector field and two standalone vectors. Use the archive from
[the field example](#read-fields-from-borrowed-objects).

```bash
scripts/archive-object.sh target/products.ccoil extend,add_float,add_flag \
    x86_64 target/append.o --coil-unwind product_bail --optimize
```

- `extend(context, series, n)` appends the I64 values `n` and `n + 1`.
  Coil first makes the field unique so an earlier copy of
  `series.values` retains its original contents. If addition overflows,
  the first append has already happened.
- `add_float(context, xs, v)` appends an F64.
- `add_flag(context, xs, v)` appends a Bool.

These functions return Coil's unit word (I64 zero). The caller keeps
the arguments live. Link the matching native Coil runtime. For
`cow.unique_field` the adapter calls `coil_native_cow_field(context,
object, slot)` before reloading the field. For `arraypush` it calls
`coil_native_array_push(context, array, value_word)`. The runtime
handles resizing and packed storage. After each helper, a nonzero
context bail flag stops execution at that instruction with reason
zero. Earlier writes remain visible. See [borrowed reference stores](#store-a-borrowed-reference)
for vectors of shared objects.

### Recompile the backend's emitters

With the archive driver built on x86-64 Linux, run
`scripts/check-self-emit.sh` to compile the driver itself and extract
its byte and word emitters, offset query, constant emitters, register
encoder and branch patchers. It extracts
`armature::ssa::Builder::push` and verifies that a failed insertion leaves
the next SSA ID unchanged. [Dedicated test entries](../testing/self_block.coil)
exercise block-local numbering through `armature::graph::Block::push` and
return the emitter's live buffer through `armature::Code::finish` even
when Coil inlines every call in the driver. The [call result test](../tests/self_call.c)
checks scalar, variadic and packed calls in `armature::ir::call_result`,
including indirect calls with source locations and the fallback for
other nodes. It checks nested reads, retain counts and failed allocations. The
[result width test](../tests/self_result.c) checks all 25 `Width` variants
in `armature::ir::result_value`, including allocation failure on the
replacement width and retention of an unchanged result. Stable test
entries call eight width queries even when Coil inlines their uses in
the driver. The test checks the results against
an independent table of byte sizes, register classes, aggregate shapes
and return conventions. The [operand test](../tests/self_operands.c)
checks the two operand IDs returned by `ir::operands` and
`ir::vector_operands` for all node and vector step variants. Both the call
and operand fixtures use the current `--sites` table to check panic
locations. The script compares the tables from ordinary and optimized
emission. The test links
a small runtime double, checks x86-64 and AArch64 instruction bytes
against Clang encodings, patches branches and injects failures inside
nested word calls. The [division prepass test](../tests/self_division.c)
runs `wide_div::needs_loop` on all 27 binary operators and checks cleanup
of the node, its operator payload and its operand width on failure.
The [literal test](../tests/self_literal.c) runs `simplify::literal` on
parameter facts and local constants, including signed I32 normalization.
It reads two vector fields from one block before indexing either, and
checks the lifetime of the borrowed fields across the intervening length
query. The [comparison test](../tests/self_value.c) runs `simplify::value`
for all ten integer comparisons. It checks signed and unsigned boundaries,
equal operand IDs, missing facts, and nested panic cleanup during either
lookup. The [flow test](../tests/self_flow.c) runs `simplify::Flow::send`
with [mixed option returns](#mix-raw-and-retained-option-results).
It builds the first row, checks unchanged inputs, clears invalidated
facts and checks that a queued destination is never queued twice.
It also checks the cleanup buffer after each possible failed append.
Add `--cross` with Clang, LLD and QEMU user mode installed to
run the same checks on AArch64 and RV64. This is a partial bootstrap.
Building the complete driver still requires Coil's existing backend.

The [kernel check](../scripts/check-self-kernels.sh) recompiles parts
of all three instruction emitters from the driver archive. The runtime
double supplies the buffer operations. Each recompiled emitter generates
two standalone Linux functions that need no runtime calls.

- [`select_word`](../tests/self_select_word.c) returns a wide constant
  for every nonzero input and reloads the second argument from a probed
  stack frame for zero. The [x86-64 generator](../tests/self_x86emit.c)
  checks three probes, all 128 short forward displacements, failed
  uniqueness and bounds checks, and near branches. The
  [AArch64 generator](../tests/self_a64emit.c) keeps the selector in X16
  across a distant X17 spill in a 32,784-byte frame. The
  [RV64 generator](../tests/self_rvemit.c) uses an 8,208-byte frame
  and a slot beyond the signed 12-bit addressing range. Separate RV64
  tests decode constants, check every aligned short branch distance and
  interrupt recursive emission at each byte to verify the surviving prefix.
- [`mixed_scale`](../tests/self_fpemit.c) subtracts in F64, narrows
  to F32 for separate multiply and add operations, then widens to F64
  for division. A [C reference](../tests/self_fprun.c) checks rounding
  boundaries, cancellation, infinities and NaN.

By default the script runs ordinary and optimized emitters on x86-64,
compares the bytes for each target and executes both x86-64 functions.
With `--cross`, it also runs the emitters on AArch64 and RV64 under
QEMU. All six ways of generating each function for a given target must
agree byte for byte. Each target executes its own optimized output.

### Update a vector field in a loop

Use the [product example](#read-fields-from-borrowed-objects) to compile
a loop that updates the first two elements of `series.values`.

```bash
scripts/archive-object.sh target/products.ccoil fill \
    x86_64 target/fill.o --coil-unwind product_bail --optimize
```

Call `fill(context, series, n)` with a live context, a borrowed `Series`
handle and an I64. It writes `n` followed by `n + 1` and returns the
unit word. An earlier copy of `series.values` keeps its old contents.
Each write checks its own bounds. For example, with a one-element vector
and `n = 7`, the first element becomes 7 and the second write reports
reason 5. Link `coil_native_cow_field`, `coil_native_len` and
`coil_native_store_index` from the matching runtime.

This form requires the entry block to make the field unique and load
the same slot from the same parameter. The adapter verifies the handle
on a paired format 35 safepoint marker and uses the helper's returned
handle for that marker. Scalar stores can reuse the loaded vector
across loop iterations. A second uniqueness operation, an append or
a managed call in the same function rules out this cross-block borrow.
The check covers all blocks, including paths that return to the loop.

A conditional block may also make a borrowed parameter's vector field
unique for one local store. After optional scalar preparation, reload
the same slot from the same parameter and immediately store through that
reload. The permission ends at the store and cannot cross a call or
block edge. The short branch path in `x64::patch` uses this form.
General GC stack maps and stores of managed elements remain separate work.

### Read a vector length

Use the same `--coil-rc` mode and [sample archive](#return-a-scalar-vector-literal)
to compile functions returning a scalar from a borrowed vector.

```bash
scripts/archive-object.sh target/samples.ccoil size,fits \
    x86_64 target/length.o --coil-rc
```

- `size(context, xs)` returns the I64 length of a `Vec<int>`.
- `fits(context, xs, n)` returns a Bool indicating whether the signed
  I64 argument `n` is at most the length of a `Vec<byte>`.

Pass the vector handle as an I64 and keep it live throughout the call.
Both functions leave ownership with the caller. The adapter lowers MIR
`arraylen` on a managed parameter to `coil_native_len(handle)`. The helper
needs only the handle, so the same function works for word and packed
byte storage.

### Read a vector element

Compile scalar reads from the [sample archive](#return-a-scalar-vector-literal)
with `--coil-rc` or `import_coil_rc`. To identify the failing expression,
supply a [trap handler](#integer-traps) and keep the site table alongside
the object.

```bash
scripts/archive-object.sh target/samples.ccoil read_int,read_float,read_bool,read_byte,read_pair \
    x86_64 target/index.o report --coil-rc --sites 2>target/index.sites
```

Each reader takes the live context, a borrowed vector handle and a signed
I64 index. `read_pair` takes a second index and adds the two integer
elements with overflow checking. The results are I64 for integers and
bytes, F64 for floats and Bool for booleans. Pass the exact vector type
declared in Coil. MIR represents these handles with the same opaque type.

Armature checks each index against `coil_native_len(handle)` before calling
`coil_native_index(context, handle, index)`. Even reads marked unchecked
in MIR receive this guard. A failed check invokes `report(5, site)` when
configured and traps if the handler returns. In `read_pair`, a failing
first index prevents both reads. A failing second index prevents the
addition. Each operation has its own site.

For a caller that can propagate Coil panics, use the [unwind mode](#propagate-a-panic-to-coil) below. Owning reads require [deferred releases](#defer-releases-after-an-owning-read-fails).
See also [retained elements](#return-a-string-or-row-from-a-vector) and
[temporary vectors](#read-a-temporary-vector-without-a-heap-allocation).

### Read a two-word vector element

Use the [lane fixture](../adapters/fixtures/lanes.coil) with the matching
Coil runtime. In format 35, `laneindex` reads one logical element with
multiple result words. This adapter accepts two scalar words with zero
tag, payload and unit masks. Check `coil dissect --mir` to see which
representation the compiler selected.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/lanes.coil -o target/lanes.ccoil
scripts/archive-object.sh target/lanes.ccoil choice_or,choice,sum_pair,weighted,fraction,make_pairs,make_options,append_pair,replace_pair \
    x86_64 target/lanes.o --coil-unwind report_panic
```

Pass a live context, a borrowed vector of the indicated type and an I64
index. Keep the vector alive until the call returns. Check the context
for panic before using any result.

| Function | Input | Result |
| --- | --- | --- |
| `choice` | `Vec<Option<int>>` | Two I64 words holding the value and presence tag (one for Some) |
| `choice_or` | `Vec<Option<int>>` | The contained I64 or `-17` for None |
| `sum_pair` | `Vec<(int, int)>` | Checked I64 sum |
| `weighted` | `Vec<(bool, float)>` | F64 weight when enabled, otherwise `-1.0` |
| `fraction` | `Vec<(float, int)>` | F64 sum after converting the integer |

A negative or out-of-range index reports reason five before reading.
Armature calls `coil_native_lane_index(context, handle, index)` for
both packed and boxed storage. The helper returns the first word and
writes the second into the context. Armature checks the panic flag
before reading that slot and saves both values before any subsequent
runtime call. For `choice`, Coil emits a conservative retain for each
word just before return. The importer preserves both calls and checks
that the returned pair matches their order.

Compile `choice_or` with `choice` in the same group using
`--closure choice_or`, or [import the provider separately](#import-a-numeric-option-with-a-checked-tag)
with `--import-option choice`. After a successful call, `choice_or` checks the
presence tag and releases that word through `coil_native_rc`. This also
happens for a zero tag. A failed call propagates the panic before any
release or use of the placeholder result.

For runtime calls, the importer verifies that the release consumes the
second word of a direct call in the same block, at most once. Every return
of the callee must supply a literal zero or one in that position, or
explicitly retain the second word of a two-word vector read before
returning it. A matching ABI alone cannot establish this ownership.

### Read wide scalar tuples from a vector

For flat tuples of three through sixteen scalar words, select functions
as usual and provide a panic hook. This example uses a freestanding test
host with a small implementation of the two runtime helpers.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_lanes.coil -o target/wide_lanes.ccoil
scripts/archive-object.sh target/wide_lanes.ccoil weight3,mix4,flag16 \
    x86_64 target/wide-lanes.o --coil-unwind panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-wide tests/wide_lanes.c target/wide-lanes.o
```

Pass a live context, a borrowed vector and the index or indices. Keep
the vector alive throughout the call. In the [fixture](../adapters/fixtures/wide_lanes.coil),
`weight3` reads an integer, a boolean and a float, `mix4` combines two
four-word elements and `flag16` reads the last boolean in a sixteen-word
element. Scalar tuples require three zero shape words. For a tuple
containing heap references, see [managed fields](#use-managed-fields-in-wide-tuples).

Armature checks the index against `coil_native_len(handle)` and reports
reason five for a negative or out-of-range index. It then calls
`coil_native_lane_index_wide(context, handle, index, width, out)`.
The runtime writes one 64-bit word per field and returns one on success.
On failure it must set the context panic flag. Armature checks this
flag before loading any field. Floating-point values keep their bit
patterns. A boolean is true when its low byte equals one.

The output buffer belongs to the calling function. It uses eight bytes
per word of the widest read, write or wide call result, up to 128 bytes.
Successive reads reuse that space, including inside loops. Runtime
helpers must finish writing before returning and must never retain
the buffer address.

### Construct and update two-word vectors

The [two-word read command](#read-a-two-word-vector-element) includes these four functions. Supply the live runtime
context first and check its panic flag after every call.

| Function | Arguments after context | Effect |
| --- | --- | --- |
| `make_pairs` | I64 x, I64 y | Returns an owned vector containing (x, y) and (y, x) |
| `make_options` | I64 x | Returns an owned vector containing Some(x) and None |
| `append_pair` | Borrowed pair vector, I64 x, I64 y | Appends (x, y) |
| `replace_pair` | Borrowed pair vector, I64 index, I64 x | Writes (x, x) at index |

Release each constructor result once using the matching Coil runtime.
The importer accepts a terminal `alloc.lanes` followed by its retain.
It stages up to 12,288 scalar words in the stack frame, with consistent
types per column. `coil_native_alloc` receives kind 8 and the word count.
On allocation failure, the adapter skips the retain.

The caller supplies a writable vector and keeps it alive for the mutation.
Use the runtime's normal uniqueness rules before sharing or modifying it.
Armature calls `coil_native_lane_push` or `coil_native_lane_store` and
checks the panic flag. A negative or out-of-range index reports reason
five before calling the store helper. Both fixture mutators return unit
(an I64 zero). Indexed writes accept a borrowed vector parameter or a
[detached row](#store-and-read-rows-of-pairs-or-numeric-options).
Reads can also use a freshly borrowed row.
The two-word tuple mutators require zero shape masks. For three or
more fields see [managed fields](#use-managed-fields-in-wide-tuples).

### Use managed fields in wide tuples

Use a borrowed vector parameter for flat tuples of three to sixteen
words. The [worked example](../adapters/fixtures/wide_managed.coil)
reads a string, replaces its tuple and prints the saved string after
replacement. It also appends the same string twice in a single tuple.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_managed.coil -o target/wide_managed.ccoil
scripts/archive-object.sh target/wide_managed.ccoil \
    text_at,number_at,append_text,replace_text,append_alias,first_of_two,last_of_two,value_of_two,push16,tail16 \
    x86_64 target/wide-managed.o --coil-unwind panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-managed tests/wide_managed.c target/wide-managed.o
```

Pass the live context first. Keep all borrowed handles alive through
the call and check the context panic flag before using its result.

| Call | Ownership on success |
| --- | --- |
| `text_at(ctx, rows, i)` | The caller receives one retained string. Release it once. |
| `number_at(ctx, rows, i)` | The integer is a plain value. No reference escapes. |
| `append_text(ctx, rows, text)` | The vector acquires a reference to `text`. The caller keeps its own. |
| `replace_text(ctx, rows, i, text)` | The runtime acquires the new reference and drops the previous one. |
| `append_alias(ctx, pairs, text, value)` | Each of the two string fields owns one reference, even when both point to the same object. |

For writes, use borrowed heap parameters distinct from the destination.
For reads, the importer accepts a terminal projection followed by
reference-count operations and a return. An unused field can stay
borrowed. Every retain must be balanced by a release except for the
one transferred by a heap return. The adapter rejects duplicate retains,
unmatched releases and a return of the wrong field. A failed read
transfers nothing, even if the helper filled its output buffer.

When implementing the runtime helpers, set bit `0x100` of the width
argument for a managed tuple. The three shape words are the reference
mask followed by two zeros. Bit zero describes the first field, so
`(int, string, bool)` uses mask 2 and `(string, int, string)` uses mask 5.
On a read, consume the shape at the start of the output buffer before
writing the result. On an append or store, read it immediately after
the tuple. The adapter reuses a single stack buffer of up to 152 bytes
for these operations. Keep the element tuple flat. Nested tuple shapes
require additional shape information.

### Build vectors with managed tuple fields

Use [wide_owned.coil](../adapters/fixtures/wide_owned.coil) to return an
empty vector, a literal or a vector built in a loop. Supply borrowed
heap parameters for managed fields and keep them live until the call
returns. All rows must use the same column types and reference mask.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_owned.coil -o target/wide_owned.ccoil
scripts/archive-object.sh target/wide_owned.ccoil build_text,build_alias,build16,empty_text,make_objects \
    x86_64 target/wide-owned.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-owned tests/wide_owned.c target/wide-owned.o
```

For example, each iteration of `build_alias(ctx, n, a, b)` appends
`(a, i, b)` and `(b, i, b)`. The vector owns one reference to `a` and
three to `b` per iteration, including when both handles are identical.
Check the panic flag before using the returned vector. Release the
vector once on success. The loop needs a cleanup callback for the
latest vector handle if an append fails. A failed initial allocation
leaves a zero handle. A standalone literal needs no loop cleanup.

For three to sixteen columns, pass `width | (mask << 8)` as the final
argument to `coil_native_alloc(ctx, 9, words, count, extra)`. Count
all words and acquire one reference per marked occurrence. An empty
literal passes a null buffer and zero count with the same layout.
For example, `build16` marks columns zero and fifteen with mask
`0x8001`. Subsequent pushes use the [write shape](#use-managed-fields-in-wide-tuples).

### Update nested rows with managed tuple fields

The [nested example](../adapters/fixtures/wide_nested.coil) stores
`(int, Item, bool)` in each row. Pass a live context first, followed
by an outer vector or a table containing the vector, then the indices
and any replacement object. Keep the parent and payload alive throughout.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_nested.coil -o target/wide_nested.ccoil
scripts/archive-object.sh target/wide_nested.ccoil push_row,set_row,get_row,push_field,set_field \
    x86_64 target/wide-nested.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-nested tests/wide_nested.c target/wide-nested.o
```

* `get_row(ctx, rows, i, j)` checks both indices. On success the caller
  owns one reference to the selected item. It survives replacement of
  the element. Release it once when finished.
* `push_row` and `push_field` detach a shared row before appending.
  The parent keeps the row live for the push.
* `set_row` and `set_field` temporarily retain the detached row.
  A failed bounds check or store queues that handle for cleanup.
  Success releases the temporary owner and leaves the new item in the row.

Check the context panic flag after every call. Write payloads must
come from borrowed parameters distinct from the parent.

### Replace a string in a nested tuple vector

Use the [string example](../adapters/fixtures/wide_strings.coil) when
the replacement can be a short view into a larger buffer. It calls
`set_row(ctx, rows, i, j, text)` on a vector and
`set_field(ctx, table, i, j, text)` through a class field. Both store
`(i, text, false)`. Keep the parent and original string live through the
call and check the panic flag on return.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_strings.coil -o target/wide_strings.ccoil
scripts/archive-object.sh target/wide_strings.ccoil set_row,set_field \
    x86_64 target/wide-strings.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-strings tests/wide_strings.c target/wide-strings.o
```

Link `coil_native_host` for `string_keep` (host 245, layout zero,
one argument). It consumes a temporary reference to the input and
can return a compact copy. The store acquires its own reference to
the returned string. Success releases the temporary row first and
then the temporary string. On failure, the cleanup callback receives
two words in that same order.

| Failure | Word 0 | Word 1 |
| --- | --- | --- |
| Field access, row detachment or reload | Zero | String returned by `string_keep` |
| Column bounds check or store | Retained row | String returned by `string_keep` |

Release each nonzero cleanup word once. The caller still owns its
original string.

### Replace several strings in one tuple

The [multiple string example](../adapters/fixtures/wide_multi.coil)
stores two strings in a flat tuple. Call `set_pair(ctx, rows, i, j, a, b)`
to store `(a, i, b)` or `set_twice(ctx, table, i, j, s)` to store
`(s, i, s)` through a class field. The inputs may alias each other or
an existing field. Keep the borrowed arguments alive through the call.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_multi.coil -o target/wide_multi.ccoil
scripts/archive-object.sh target/wide_multi.ccoil set_pair,set_twice \
    x86_64 target/wide-multi.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-multi tests/wide_multi.c target/wide-multi.o
```

Coil emits a separate `string_keep` for each of these two fields.
Each call can return a different handle, including when both start
from the same string. On success the row owns both stored references.
The function releases its temporary row and then both temporary strings.

If the panic flag is set, the cleanup callback receives the row handle
(or zero before the retain), followed by the two returned strings in
acquisition order. Release each nonzero word once, even when the same
handle occurs twice. Count temporary owners by the number of keeps.
A single keep result used in several columns needs just one cleanup
word for the string.

The [full-width fixture](../adapters/fixtures/wide_full.coil) exercises
sixteen string fields. Its reference mask is `0xffff` and its cleanup
callback receives seventeen words including the row. The adapter accepts
flat tuples of three to sixteen fields with scalar values and kept
strings. Every keep must come from a borrowed parameter distinct from
the parent, feed the store and have a matching release.

### Return a vector of wide scalar tuples

A function can return a vector literal with three to sixteen scalar
fields per element. The [allocation fixture](../adapters/fixtures/wide_alloc.coil)
returns two triples, two sixteen-field tuples or an empty vector of triples.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_alloc.coil -o target/wide_alloc.ccoil
scripts/archive-object.sh target/wide_alloc.ccoil make3,make16,empty3 \
    x86_64 target/wide-alloc.o --coil-unwind panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-alloc tests/wide_alloc.c target/wide-alloc.o
```

Pass a live context before the Coil arguments. For example,
`make3(ctx, 12, true, 1.5)` returns a handle to
`[(12, true, 1.5), (12, false, -0.5)]`. Check the panic flag first.
On success the caller owns one reference and must release it once.
On allocation failure the adapter skips the retain.

Armature accepts an `alloc.lanes` literal with zero reference mask,
a final retain and a return. Each column must have one scalar type
across all rows. The stack holds the full literal, up to 12,288 words.
`coil_native_alloc(ctx, 9, words, count, width)` copies the rows in order.
The count is the total number of words, so two triples use count six
and width three. An empty literal passes a null pointer and count zero
while preserving the width.

### Append and replace wide scalar tuples

Use a writable vector parameter with three to sixteen scalar words per
element. The [write fixture](../adapters/fixtures/wide_writes.coil)
exercises the smallest and largest widths and a read followed by a
reordered store in the same vector. The `expand(ctx, src, dst)` example
reads a triple from `src` and appends sixteen fields to `dst`, reusing
the same 128-byte buffer for both operations.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_writes.coil -o target/wide_writes.ccoil
scripts/archive-object.sh target/wide_writes.ccoil append3,replace3,append16,replace16,copy4,expand \
    x86_64 target/wide-writes.o --coil-unwind panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-writes tests/wide_writes.c target/wide-writes.o
```

Pass the live context first and the Coil arguments in declaration order.
The caller must ensure the destination is unique and keep all vectors alive. For example, `replace3(ctx, values, i, n, used, weight)`
sets `values[i]` to `(n, used, weight)`. These functions return unit as
an I64 zero. Check the context panic flag before continuing.

The adapter packs each field into a full word, preserving floating-point
bits and writing booleans as zero or one. Repeated inputs are valid.
Runtime helpers consume the scratch buffer during the call.

| Operation | Helper | Success result |
| --- | --- | --- |
| Append | `coil_native_lane_push_wide(ctx, handle, words, width)` | Vector handle |
| Replace | `coil_native_lane_store_wide(ctx, handle, index, words, width)` | One |

An invalid index reports reason five before invoking the store helper.
A helper failure must set the context panic flag. Scalar tuples require
three zero shape words. For heap references, use the
[managed field convention](#use-managed-fields-in-wide-tuples). For a shared row
use a [nested update](#update-a-wide-tuple-in-a-nested-vector).
For a fresh vector, use a
[wide tuple builder](#build-a-wide-tuple-vector-in-a-loop).

### Build a wide tuple vector in a loop

Use a cleanup hook when the function owns the destination while it
appends elements. The [builder fixture](../adapters/fixtures/wide_builder.coil)
includes two appends in a single iteration and a sixteen-field row.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_builder.coil -o target/wide_builder.ccoil
scripts/archive-object.sh target/wide_builder.ccoil build3,build16,build_twice,collect3 \
    x86_64 target/wide-builder.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-builder tests/wide_builder.c target/wide-builder.o
```

For example, `build3(ctx, 2, true, 0.125)` returns a handle to
`[(0, true, 0.125), (1, true, 0.125)]`. A nonpositive count gives an
empty vector. Check the context before using the result, then release
the returned reference once. Each append must match the allocated width
and repeat the first row's scalar types. All iterations reuse one
stack buffer for the appended row.

Call `collect3(ctx, xs, enabled)` with a borrowed integer vector and
an I64 flag. Zero returns an empty vector. Otherwise it reserves space
for `xs.len()` rows and appends each integer, its negativity flag and
its floating-point conversion. Keep `xs` alive through the call.
The reservation uses `coil_native_host` with host ID 113.

A successful append can move the vector. Use the returned handle for
the next append, loop edge or return. On panic, `queue_cleanup(ctx, words, count)`
receives one word for the vector. It is zero on allocation failure and
the last live handle if reservation, indexing or an append fails. Copy the word
before the hook returns and release any nonzero handle during cleanup.

### Build a pair vector in a loop

Use the [pair archive](#read-a-two-word-vector-element) with a cleanup hook
for a function that keeps a fresh vector alive while appending elements.

```bash
scripts/archive-object.sh target/lanes.ccoil build_pairs,collect_pairs,maybe_pairs x86_64 target/builder.o \
    --coil-unwind report_panic --defer queue_cleanup
```

Call `build_pairs(context, n)` with an I64 count. The returned vector owns
one reference and contains (i, n) for each i from zero through n minus
one. A nonpositive count gives an empty vector. Check the context before
using the result and release it once when finished.

Call `collect_pairs(context, xs)` with a borrowed `Vec<int>` to build
one pair (x, x) per input element. Keep the input alive throughout the
call. The constructor uses `Vec::with_capacity(xs.len())`. Armature
passes the input length in elements to `coil_native_host` (host 113,
`vec_reserve`) and checks the panic flag before reading the input.
Each indexed read checks bounds even for MIR marked unchecked.

Call `maybe_pairs(context, xs, flag)` with a borrowed `Vec<int>` and an
I64 flag. Zero returns a fresh empty vector without reading the input or
reserving space. Any other value builds the same pairs as `collect_pairs`.
Both paths transfer one reference. An allocation failure on either path
queues zero and leaves the input with its caller.

The importer accepts a pair allocation and retain at the start of a
branch or the function entry, optionally preceded by the borrowed input
length. A reservation must use the length and handle from that same
block. Separate branches can allocate different vectors as long as each
execution path builds only one. The importer supports scalar
computations, borrowed scalar vector reads, branches, joins and scalar
tuple appends. Each append must
use the latest handle. Each incoming edge to a vector phi must carry
that edge's live handle. The return transfers the single owner without
an extra retain. On failure, the cleanup hook receives one word, zero
if allocation failed or the last successful handle if reservation,
indexing or an append failed. The hook must copy that word before
returning. Coil can assign separate cleanup slots to the initial
vector and its loop parameter. The importer validates slot assignments,
clears and the release-only cleanup pad, then tracks one owner across
those slots. Multiple simultaneous pair builders and arbitrary capacity
expressions remain unsupported.

### Append numeric options from a call

Compile the builder with the function that returns each option or
[import the producer separately](#transfer-both-option-words-across-objects).

```bash
scripts/archive-object.sh target/lanes.ccoil --closure select_choices x86_64 target/selected.o \
    --coil-unwind report_panic --defer queue_cleanup
```

Pass a live context, borrowed `Vec<int>` indices and borrowed
`Vec<Option<int>>` values to `select_choices`. For example, indices
[1, 0, 1] and values [Some(7), None] produce [None, Some(7), None].
Check the panic flag before using the owned result. Release it once.

Use `--closure gather_choices` with the same arguments to try a chain
of calls with different return paths. In this example, index −2 gives
Some(0), other negative indices give Some(1), and an index past the
end gives None. An in-range index returns the selected element.

Use `--closure collect_options` for scalar payloads. Call it with a
context and one borrowed `Vec<int>`. For input [9, −2, 0] it returns
[Some(9), None, None]. The helper forwards the positive input unchanged.
The full I64 payload reaches the vector even if its bits happen to match
a live object address.

Use `--closure collect_adjusted` to append computed payloads. Pass a
context, a borrowed `Vec<int>` and a borrowed `Adjustment` enum. With
`Delta(d, cutoff)`, each input x yields Some(x + d). For x below the
cutoff, the helper sign-extends the low 32 bits of d before adding.
For example, `Delta(4294967295, 0)` maps [−3, 5] to [Some(−4),
Some(4294967300)]. `Keep` produces None for every input. An arithmetic
overflow stops the loop and queues the current builder for cleanup.

Every return path must satisfy one of these conditions.

- Return both explicitly retained I64 words of a lane read.
- Return a proven scalar I64 with a literal presence tag of one.
  The importer follows binary integer operations and every incoming
  value at joins back to parameters, integer literals or I64 fields of
  a matched enum. A call result or vector read hidden inside arithmetic
  does not qualify.
- Return a literal pair for None, Some(0) or Some(1). Neither zero nor
  one identifies a runtime object. An arbitrary integer can alias one.
- Return both words of the final direct call unchanged, in order.
  Its definition must meet these conditions. Keep the forwarding
  function local when importing the original producer.

The builder MIR must immediately push those same words with masks
`0/2/0` (only tag one has a scalar payload), then release them in order.
The importer checks the whole forwarding chain after resolving the
group, independent of archive order. An imported signature alone cannot
establish the transfer. By default a chain combining a raw scalar and
a retained read is rejected because the two-word ABI carries no ownership
flag. Use [mixed returns](#mix-raw-and-retained-option-results) for such a group.

Copy all three `queue_cleanup` words before returning from the hook.
The first is the current vector handle, or zero before acquisition.

| Result source | Successful append | Remaining two cleanup words on failure |
| --- | --- | --- |
| Retained read or inert literals only | Release both words in order | Payload and tag on append failure, zeros on lookup failure |
| Raw scalar, optionally with inert literals | Omit both releases | Always zero |

#### Transfer both option words across objects

Use `--import-option` for an `Option<int>` producer whose payload and
tag are consumed together. With the [lane archive](#read-a-two-word-vector-element),
compile the providers once and reuse them for appends and comparisons.

```bash
scripts/archive-object.sh target/lanes.ccoil choice,choice_or_none,positive_value,adjusted \
    x86_64 target/option-providers.o --coil-unwind report_panic --defer queue_cleanup
scripts/archive-object.sh target/lanes.ccoil --closure select_choices,gather_choices,collect_options,collect_adjusted,matches_choice \
    x86_64 target/option-users.o --coil-unwind report_panic --defer queue_cleanup \
    --import-option choice --import-option choice_or_none \
    --import-option positive_value --import-option adjusted
```

Link both objects to the same runtime. Use the same archive revision
and target for both builds. The caller's closure includes the forwarders
`forward_choice` and `forward_positive`. Import the functions that
produce the original words and keep forwarding calls with the consumer.
The importer checks each provider body using the
[option declaration and body section](#import-a-numeric-option-with-a-checked-tag).
The same Coil API works for tag releases and two-word transfers.

- `choice` and `choice_or_none` can return explicitly retained words
  from a vector. The consumer releases those words or queues them for
  cleanup when an append fails.
- `positive_value` and `adjusted` return raw integers. The consumer
  keeps these bits out of reference counting and panic cleanup even
  when a payload equals a live object address.

A provider must meet the return rules above and have a single ownership
convention across all paths. Literal None, Some(0) and Some(1) work
with either convention. A tag that is safe to release alone does not
prove that the payload can be transferred. For producers that mix raw
and retained words, use the [private entry](#compile-a-mixed-option-provider-separately)
to pass the ownership flag across objects.

Run `scripts/check-option-transfers.sh --cross` to exercise the split
objects with the [lane host](../tests/lanes.c), including failed reads,
checked arithmetic overflow, append failures and equality comparisons.

### Mix raw and retained option results

Use `--mixed-pairs PREFIX` with `--coil-unwind` and `--defer` when a
function returns a scalar on one path and a retained pair on another.
Compile the entire producer chain together or
[compile the leaf separately](#compile-a-mixed-option-provider-separately).
The importer verifies each return, each forwarder and each consuming operation.
Choose a prefix that is unique across your linked objects.

```bash
scripts/archive-object.sh target/lanes.ccoil --closure gather_mixed,matches_mixed \
    x86_64 target/mixed.o --coil-unwind report_panic --defer queue_cleanup \
    --mixed-pairs private_
nm -S --radix=d target/mixed.o
```

- `gather_mixed(context, xs, values)` borrows a vector of integers and a
  vector of numeric options. An input of 0 reads `values[0]`, −1 yields
  None and any other x yields Some(x). For [0, 7, −1] and [Some(7)] it
  returns an owned [Some(7), Some(7), None]. Check the context before
  use and release the result once.
- `matches_mixed(context, values, i, x)` compares `values[i]` with the
  same choice for x. Both indices must be valid when accessed. Check the
  context before reading the Boolean result.

The public signatures stay unchanged. Each mixed producer has a wrapper
and a prefixed implementation symbol. Reserve those symbols for the
generated group. The implementation takes a final pointer to an eight-byte
word. On success it writes all ones for a retained pair or zero for a raw
pair. Forwarders propagate the mask. Only verified consumers use it to
release words or put them in the cleanup buffer. The public wrapper
discards the mask, so external callers still need the source function's
ownership contract. The two returned words alone cannot distinguish
ownership. A failing call never consumes the mask.

One stack word per calling frame is reused across iterations. The
importer permits reuse because an append or comparison must finish
consuming its pair before another producer can run. This protocol adds
no heap allocations. Producers with a uniform ownership contract keep
their existing entry points.

For the Coil API, create a fresh `coil::transfers::PairEntries::new("private_")`
and pass it as the final argument to
`coil::section::import_cleanup_entries(section, names, panic, queue, slots, plan)`.
Emit the returned graphs in order using the input names followed by
`plan.extra`. Trap site body IDs continue to refer to the input names.
The existing `import_coil_cleanup_slots` keeps the strict single-entry API.
Each `plan.sources[i]` gives the original body index for `plan.extra[i]`.
With `--debug-lines`, both entries map to the earliest known location
in that body. A breakpoint by file and line can therefore stop twice
when a public caller enters the wrapper. Set a breakpoint on the
prefixed symbol to stop only in the implementation. Calls inside the
implementation have their own source rows when the archive records a
position. Use `--unwind-tables` for native frame information on both
entries.

To inspect the forwarding path on x86-64 Linux, run these commands
from the repository root after compiling the lane fixture.

```bash
scripts/archive-object.sh target/lanes.ccoil --closure gather_mixed,matches_mixed \
    x86_64 target/mixed-debug.o --coil-unwind panic --defer queue_cleanup \
    --mixed-pairs private_ --debug-lines --unwind-tables
cc -g tests/mixed_pairs.c target/mixed-debug.o -o target/mixed-debug
gdb -q -ex 'break private_forward_mixed' -ex run -ex bt target/mixed-debug
```

The first stop comes from `gather_mixed`. Its verified internal call goes
straight to `private_forward_mixed`, bypassing the public wrapper.

The table reports static function bytes for `target/mixed.o` with the
format 35 fixture. Sum the sizes of all six defined functions from
`nm -S --radix=d`, excluding alignment gaps and runtime helpers. Repeat
with `--optimize` and substitute the target name for `x86_64`.
The last column counts both wrappers together in either build.

| Linux target | Default | Optimized | Wrapper bytes included |
| --- | ---: | ---: | ---: |
| x86_64 | 5704 | 4127 | 78 |
| aarch64 | 5140 | 3868 | 88 |
| riscv64 | 5476 | 4188 | 104 |

#### Compile a mixed option provider separately

Use `--export-mixed NAME` to emit a provider's public wrapper and
its private implementation even when the consuming functions are in
another object. In the caller, use `--import-mixed NAME` with the same
`--mixed-pairs` prefix. This example uses the
[lane archive](#read-a-two-word-vector-element) on Linux.

```bash
scripts/archive-object.sh target/lanes.ccoil mixed_choice x86_64 target/provider.o \
    --coil-unwind panic --defer queue_cleanup --mixed-pairs private_ \
    --export-mixed mixed_choice --debug-lines --unwind-tables
scripts/archive-object.sh target/lanes.ccoil --closure gather_mixed,matches_mixed \
    x86_64 target/caller.o --coil-unwind panic --defer queue_cleanup \
    --mixed-pairs private_ --import-mixed mixed_choice --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-mixed tests/mixed_pairs.c \
    target/provider.o target/caller.o
```

Both objects must use the same trusted archive revision, target and
runtime. Reserve the prefixed names across all objects. The caller
keeps `forward_mixed` local. Its private implementation calls
`private_mixed_choice` with the extra mask address. If the provider
omits the export or uses a different prefix, the linker cannot resolve
that symbol. Calling the public wrapper would discard the mask.

Use these flags for a leaf that returns a retained lane on one path
and a raw integer on another. Repeat each flag for additional leaves.
The importer checks the original provider MIR and requires a consumer
that uses the mask, such as a vector append or equality comparison.
For a provider with a uniform ownership convention, use
[`--import-option`](#transfer-both-option-words-across-objects).

For in-process use, create a fresh `PairEntries::new("private_")` for
each object. Push `"mixed_choice"` into the provider plan's `exports`
and the caller plan's `imports`. Use `import_option_group` with
`None` for the provider and the matching
[`OptionBodies`](#import-a-numeric-option-with-a-checked-tag) for the
caller. Emit the extra definitions listed in each plan as described
above. The low-level caller takes
`--import-mixed LABEL,mixed_choice,i64+i64,ref,i64 --option-bodies FILE`.
The archive driver supplies the label, types and body file automatically.

Run `scripts/check-mixed-imports.sh --cross` to check the split calls,
public wrappers, failure cleanup, debug locations and unwind ranges.

### Compare a numeric option returned by a call

Use the [lane fixture](../adapters/fixtures/lanes.coil) with the matching
runtime. Include the producer definitions in the same object or
[import them separately](#transfer-both-option-words-across-objects).

```bash
scripts/archive-object.sh target/lanes.ccoil --closure matches_choice,update_matches \
    x86_64 target/compare.o --coil-unwind report_panic --defer queue_cleanup
```

- `matches_choice(context, values, i, j)` compares two elements of a
  borrowed `Vec<Option<int>>`. Pass signed I64 indices. Two absent values
  compare equal. Two present values compare equal when their integers
  match. Check the context before using the Boolean result.
- `update_matches(context, table, index, line)` takes the same arguments
  as [save_table](#build-a-row-from-an-object-field). When `line.id` is
  zero, it rebuilds the row and returns true on success. Otherwise it
  compares the row's first option to Some(x) for a positive first input x
  or None for a nonpositive x. Both reads require nonempty vectors.

The importer checks the same producer contracts as for numeric option
appends. For a retained result, it releases the tag after comparing tags,
then releases the payload once on each path. The path can test equality
and load constants before releasing the payload. Calls, trapping
operations and control-flow joins must wait until after that release.
For a raw integer result, both reference-count operations are omitted,
even when the integer matches the address of a live object.

### Build a row and replace an existing element

Use the [lane fixture](../adapters/fixtures/lanes.coil) to construct a
fresh row without passing an intermediate vector back to the caller.

```bash
scripts/archive-object.sh target/lanes.ccoil --closure save_pairs,save_options \
    x86_64 target/save.o --coil-unwind report_panic --defer queue_cleanup
```

Both functions take a live Coil context, a writable outer vector, a
signed I64 destination index and a borrowed `Vec<int>` input. Keep both
vectors alive through the call. Supply an existing destination element.
Both return unit and signal failure through the context.

- `save_pairs` replaces a row of `Vec<Vec<(int, int)>>` with (x, x) for
  every input x.
- `save_options` replaces a row of `Vec<Vec<Option<int>>>` with Some(x)
  for positive inputs and None otherwise.

Armature builds the row before checking the destination index. It calls
`coil_native_lanes_to_words` once on the current builder handle and passes
the converted handle to `coil_native_store_index`. The outer vector takes
its own reference. Armature then releases the builder reference once.
A failed conversion or store reports reason zero. An invalid destination
reports reason five. All three failures queue the builder for cleanup.
The pair fixture uses one cleanup word. The option fixture uses three,
with the two temporary call result slots empty by the time it stores the
row. The importer checks that the conversion mask agrees with the appends.

### Build a row from an object field

The [lane fixture](../adapters/fixtures/lanes.coil) also accepts a
borrowed `Line` object whose second field is `xs: Vec<int>`. The fixture
uses a shared class so Coil preserves the object handle at the call
boundary and the test exercises the field reads.

```bash
scripts/archive-object.sh target/lanes.ccoil --closure build_line,save_line,save_table,refresh_table,clear_cell,reset_table,schedule \
    x86_64 target/line.o --coil-unwind report_panic --defer queue_cleanup
```

- `build_line(context, line)` returns one owned vector of (x, x) pairs.
  Check the context before using the result and release it once when done.
- `save_line(context, rows, index, line)` replaces an existing row of
  `Vec<Vec<Option<int>>>` with Some(x) for each positive x and None
  otherwise. Pass a writable outer vector and a signed I64 index.
- `save_table(context, table, index, line)` performs the same replacement
  in `table.rows`. Pass a live, writable `Table` object. Keep it alive for
  the call and read the updated vector from the field afterward. If the
  vector was shared, another reference still sees the previous rows.
- `refresh_table(context, table, index, line)` rebuilds the row only if
  `line.id` is zero. Otherwise it leaves the table unchanged and returns
  −21 immediately if the input is empty. Both paths that reach the final
  read return the first integer in the selected row or −33 for None.
  An empty selected row triggers a bounds failure. Check the context
  before using the return value.
- `clear_cell(context, table, i, j)` writes None to `table.rows[i][j]`.
  Pass signed I64 indices. Keep the table alive and read the field again
  after the call because either vector may have changed.
- `reset_table(context, table, index, line)` rebuilds the row for a zero
  line ID. Otherwise it clears column zero if the input is nonempty.
  Both mutation routines return unit. Check the context for failure.
- `schedule(context, work, index, line)` takes a writable `Worklist`
  with `rows`, `marked` and `pending` vectors. A zero line ID rebuilds the
  row first. If `marked[index]` differs from 1, the function appends the
  index to `pending` and sets `marked[index]` to 1. This returns unit.

Keep the line alive through the call. The capacity comes from the first
field read. After reserving space, Armature checks the object again,
reloads the field and retains that vector for the loop. It releases the
input before returning the new vector or converting it for storage.

The cleanup hook receives the current builder handle followed by the
retained input handle. Each word is zero outside its ownership interval.
For `save_line`, two more words follow for temporary option results.
The scalar producer in this fixture leaves both zero. Copy the full buffer
before returning from the hook.

For `save_table`, the runtime makes the destination field unique after
the loop. Armature converts the new row, reloads the same field and
retains its current vector before checking the destination index. The
destination reuses the second cleanup word because the input has already
been released. A failure during copy-on-write, conversion or field
validation leaves that word zero. A bounds or store failure queues
both the builder and the destination. On success Armature releases the
destination first and then the builder.

After the paths rejoin, `refresh_table` reloads the table field and
checks both indices. A failure during this read queues four zero words
because neither path still owns a temporary. An indexed row can be
borrowed for a two-word read within the same block across scalar
calculations. Another call or a block boundary ends that borrow.

For a cell update, Armature makes the field unique, reads it, asks the
runtime to detach the indexed row, then reloads the field before checking
the outer index. It retains the current row through the column check and
store. Either bounds check reports reason 5. A runtime bailout reports
reason 0. On failure, `clear_cell` queues one word and `reset_table`
queues four. On the cell path only the first word of `clear_cell` or the
second word of `reset_table` can be nonzero. It holds the retained row
if the column check or store failed.

The scalar append and indexed store in `schedule` each require a fresh
load of the same field after making it unique. Both run after the builder
has released its temporaries or on a path that skipped allocation.
Failures here queue four zero words. The writes occur in source order.
If marking fails after the append, the queue already contains the index.
Check the context before retrying.

### Store and read rows of pairs or numeric options

Compile these [lane fixture](../adapters/fixtures/lanes.coil) functions
with the matching Coil runtime. The closure includes `get_item`, which
returns both words of the selected option.

```bash
scripts/archive-object.sh target/lanes.ccoil --closure add_row,set_row,add_pairs,row_value,clear_entry,fill_entry,change_pair,clear_option \
    x86_64 target/rows.o --coil-unwind report_panic --defer queue_cleanup
```

Supply a live context first and keep all borrowed inputs alive through
the call. Use a writable outer vector for mutations. Check the context
after each call.

| Function | Arguments after context | Result |
| --- | --- | --- |
| `add_row` | `Vec<Vec<Option<int>>>` rows, `Vec<Option<int>>` row | Append the row and return unit |
| `set_row` | Same rows, I64 index, same row type | Replace the row and return unit |
| `add_pairs` | `Vec<Vec<(int, int)>>` rows, `Vec<(int, int)>` row | Append the row and return unit |
| `row_value` | Option rows, I64 row index, I64 column index | Selected integer or −33 for None |
| `clear_option` | Writable option row, I64 column index | Store None and return unit |
| `clear_entry` | Option rows, I64 row and column indices | Store None and return unit |
| `fill_entry` | Option rows, I64 row and column indices, I64 value | Store Some(value) and return unit |
| `change_pair` | Pair rows, I64 row and column indices | Store the two indices as a pair and return unit |

Coil can convert packed rows into boxed elements in place. Do not retain
a raw pointer into the old storage across these calls. The importer
checks both `lanestowords` operations for identical masks, either
`0/0/0` for scalar tuples or `0/2/0` for numeric options. Sharing may
copy a pinned row. The second conversion uses the handle returned by
`coil_native_cow`. The outer vector acquires its own reference before
the temporary reference is released.

When adding or replacing a row, the cleanup hook receives one word on failure. It is zero
before the temporary retain and the shared handle afterwards. The
indexed store checks bounds after sharing. The nested read checks the
outer index before borrowing the row, then checks the inner index before
reading either word. Each of these bounds failures reports reason five.

For a nested cell update, `coil_native_cow_index` checks the outer index
and detaches a shared row. A runtime failure here reports reason zero
and queues a zero word. Armature retains the returned row before checking
the column. An invalid column reports reason five. A failing store helper
reports reason zero. Both queue the retained row for cleanup. Success
releases it once. A direct `clear_option` uses the caller's row and has
no temporary owner. Numeric option stores require two I64 words with a
literal one discriminator for Some or two literal zeros for None.

### Update a wide tuple in a nested vector

Use the [nested vector fixture](../adapters/fixtures/wide_rows.coil)
to read and update rows of three to sixteen scalar fields. Use a
writable outer vector for direct updates. Keep the arguments alive
through the call and check the context panic flag before using results.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_rows.coil -o target/wide_rows.ccoil
scripts/archive-object.sh target/wide_rows.ccoil weight_at,change_at,flag_at,mark_at,change_field \
    x86_64 target/wide-rows.o --coil-unwind panic --defer queue_cleanup --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-wide-rows tests/wide_rows.c target/wide-rows.o
```

For example, `change_at(ctx, rows, 1, 0, -0.5)` writes
`(1, true, -0.5)` to the first element of the second row. If both rows
shared the same vector, `weight_at(ctx, rows, 0, 0)` still reads its
original weight. The sixteen-field examples use `mark_at` and `flag_at`
to write a row element and inspect its last boolean.

A nested read checks the outer index and the runtime panic flag before
using the borrowed row. A nested write calls `coil_native_cow_index` to
detach a shared row. When updating a class field, `change_field` first
calls `coil_native_cow_field` on the table, then reloads the field and
indexes it again after detaching the row. The importer requires the
same field and index throughout that sequence.

The update retains the row across the column check and store, then
releases it on success. A failing update queues one cleanup word, zero
before the retain and the retained row afterwards. Copy this word
before the hook returns and release a nonzero handle during cleanup.
An explicit bounds check reports reason five. A runtime helper failure
reports reason zero and leaves the runtime's trap details in the context.

### Append a tuple to a nested vector

Use a writable outer vector or a shared class with a vector field. The
[append fixture](../adapters/fixtures/wide_append_rows.coil) starts with
two references to one row so you can check that changing the second
leaves the first intact.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/wide_append_rows.coil -o target/wide_append_rows.ccoil
scripts/archive-object.sh target/wide_append_rows.ccoil append_at,append_field,append_pair_at \
    x86_64 target/wide-append.o --coil-unwind panic --optimize --debug-lines --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-wide-append tests/wide_append_rows.c target/wide-append.o
```

| Call | Effect |
| --- | --- |
| `append_at(ctx, rows, 1, -0.5)` | Append `(1, true, -0.5)` to the second row |
| `append_field(ctx, table, 1, 7.25)` | Append `(1, true, 7.25)` to the second row of `table.rows` |
| `append_pair_at(ctx, pairs, 1, -7)` | Append `(1, -7)` to the second row of pairs |

Keep the parent alive and check the context panic flag after each call.
The row stays rooted in the parent throughout one append. These functions
need no temporary retain or deferred cleanup. The class path makes the
field unique, detaches the row and reloads the same field and index.
A failed detach or reload stops execution before the append.

Use flat scalar tuples of two to sixteen words. For managed fields, see
[managed row updates](#update-nested-rows-with-managed-tuple-fields).
The row can feed one
append in the same block, with scalar preparation between the detach
or reload and the append. Pass only the original parent across calls or
branches and obtain the row again before another mutation.

### Return a string or row from a vector

Use the [element readers](../adapters/fixtures/elements.coil) when the
caller needs a reference that survives replacement of the original element.
Compile both with the [archive driver](#compile-selected-functions-from-a-coil-archive).

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/elements.coil -o target/elements.ccoil
scripts/archive-object.sh target/elements.ccoil read_text,read_row x86_64 \
    target/elements.o --coil-unwind report_panic 2>target/elements.sites
```

Both functions take three 64-bit words in order, the live Coil context,
a borrowed vector handle and a signed index. Pass a `Vec<string>` to
`read_text` or a `Vec<Vec<int>>` to `read_row`. Keep the vector alive for
the duration of the call. On success the function retains the word from
`coil_native_index` using `coil_native_rc(context, word, 0)` and returns it.
The caller receives one owner. Release it with `coil_native_rc(context, word, 1)`
when finished, or transfer it to another owner.

Check for a pending panic before using the result. A bounds failure
reports reason 5 at the index expression and returns a zero placeholder
in unwind mode. It never loads or retains an element. Use `--coil-rc`
instead of `--coil-unwind report_panic` for a standalone trap.

Returning a heap element requires an unconditional retain and return
of that same element immediately after the read. Intermediate vectors
can also be borrowed for further reads.

### Read nested vectors

The [same fixture](../adapters/fixtures/elements.coil) demonstrates
indexing through several vectors and querying an inner length. After
compiling `target/elements.ccoil` as above, select the nested readers.

```bash
scripts/archive-object.sh target/elements.ccoil cell,size_row,deep,name_at,adjacent,last_cell,across x86_64 \
    target/nested_reads.o --coil-unwind report_panic 2>target/nested_reads.sites
```

Pass the live context first, then the borrowed outer vector, then each
signed index in source order. All arguments and results are 64-bit words.

| Function | Outer vector | Expression | Result |
| --- | --- | --- | --- |
| `cell` | `Vec<Vec<int>>` | `xs[i][j]` | Integer |
| `size_row` | `Vec<Vec<int>>` | `xs[i].len()` | Row length |
| `deep` | `Vec<Vec<Vec<int>>>` | `xs[i][j][k]` | Integer |
| `name_at` | `Vec<Vec<string>>` | `xs[i][j]` | One owned string |
| `adjacent` | `Vec<Vec<int>>` | `row[j] + row[j + 1]` for `row = xs[i]` | Integer |
| `last_cell` | `Vec<Vec<int>>` | `xs[i][xs[i].len() - 1]` | Integer |
| `across` | `Vec<Vec<int>>` | `xs[i][0] + xs[j][0] + xs[i][1]` | Integer |

Keep the outer vector and its contents stable during the call. Only the
returned string in this example gains an owner. Release that owner as
described above.

Within a MIR block, the first index or length operation after borrowing
a row must use that row. Scalar computations may intervene. Subsequent
reads can reuse the row, even after reading another row. Stores invalidate
borrowed rows. See [branches and loops](#borrow-a-row-across-branches-and-loops)
for the conditions on reads in other blocks.

For example, `adjacent(context, xs, i, j)` loads the row once and reads
two elements without retaining or releasing the row. If only the first
element exists, the second read reports a bounds failure at `row[j + 1]`.
If both exist but their sum overflows, the addition reports reason 1.
Calling `last_cell` on an empty row reports a bounds failure at index −1.

Each index has its own bounds check and source span. For `cell`, an
invalid `i` reports `xs[i]` before any element load. An invalid `j`
reports `xs[i][j]` after loading the selected row and checking its
actual length. Both failures skip all remaining reads and retains.
Check the panic state before consuming the result.

### Borrow a row across branches and loops

Compile three more functions from the [nested vector example](../adapters/fixtures/elements.coil)
using the same archive.

```bash
scripts/archive-object.sh target/elements.ccoil head_or,pick_column,probe_row x86_64 \
    target/row_flow.o --coil-unwind report_panic 2>target/row_flow.sites
```

All three take a live runtime context, a borrowed `Vec<Vec<int>>` handle,
a signed I64 row index and one further argument. Each returns I64.
Keep the vector and its rows stable until the call finishes. Check the
panic state before using the result.

| Function | Final argument | Behavior |
| --- | --- | --- |
| `head_or` | I64 fallback | Returns the fallback for an empty row, otherwise the first element. |
| `pick_column` | Bool flag | Reads only column 0 when true or column 1 when false. |
| `probe_row` | I64 limit | Searches positions starting at zero and below the limit. Returns the first position containing zero or −1 if none matches. |

Each function checks the outer index once, even if `probe_row` receives a
nonpositive limit. The loop borrows the selected row without retaining it.
A limit larger than the row length is safe if the search finds zero first.
Otherwise the first missing position reports reason 5 at `row[j]`.

The adapter supports cross-block reads and length queries in read-only,
scalar-returning functions with borrowed parameters. The row definition
must dominate the use, meaning every path to the read must execute the
definition first. Vector stores, appends, field uniqueness checks and
[managed calls](#call-another-managed-function) anywhere in the function
rule out this form of borrowing, including on loop backedges. A
[unique vector field](#update-a-vector-field-in-a-loop) supports a
separate checked write path. Merging
row handles through phi nodes and vectorized reductions with explicit
row owners require separate lowering.

### Reduce an integer vector

The [reduction example](../adapters/fixtures/reduce.coil) uses ordinary
Coil loops. The compiler emits a `vecloop` followed by a scalar loop that
can resume at the first unprocessed element. Compile the seven integer functions
with the [archive driver](#compile-selected-functions-from-a-coil-archive).

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/reduce.coil -o target/reduce.ccoil
scripts/archive-object.sh target/reduce.ccoil total,parity,product,common_bits,any_bits,parity_range,total_range \
    x86_64 target/reduced.o --coil-unwind report_panic 2>target/reduced.sites
```

Pass a live Coil context and a borrowed `Vec<int>` handle as the first
two words. Keep the vector stable for the duration of the call. All
results and additional arguments are signed I64. Check the panic state
before using a result.

| Call | Operation | Empty input |
| --- | --- | --- |
| `total(ctx, xs)` | Checked sum | 0 |
| `total_range(ctx, xs, start, end, seed)` | Checked addition into `seed` from `start` up to but excluding `end` | `seed` if `end <= start` |
| `product(ctx, xs)` | Checked product | 1 |
| `common_bits(ctx, xs)` | Bitwise AND | −1 |
| `any_bits(ctx, xs)` | Bitwise OR | 0 |
| `parity(ctx, xs, n, seed)` | XOR the first `n` elements into `seed` | `seed` for nonpositive `n` |
| `parity_range(ctx, xs, start, end, seed)` | XOR elements from `start` up to but excluding `end` into `seed` | `seed` if `end <= start` |

A positive `n` larger than the vector length reports a bounds failure at
the first missing element. The adapter checks the reduction range once.
Checked sums and products process elements in order. If an operation
would overflow, the adapter passes the previous accumulator and the
failing position to Coil's scalar continuation. For example, summing
`[2, -2, 9223372036854775807, 1, -1]` reports overflow on the fourth
element, even though the mathematical sum fits in I64. A nonzero
`start` preserves the absolute index of the failing element.

**Link `coil_native_view` for all reductions**, including sums and products.
For a valid range of at least four elements, Armature requests a read-only
view with `coil_native_view(xs, 0, out)`. Set `out[0]` to the data pointer
and `out[1]` to the number of elements in the full vector. The return
value describes how to read each element.

| State | Storage for integer reductions | How Armature reads it |
| --- | --- | --- |
| 1 | Eight-byte words | Load one signed I64 |
| -2 | Packed bytes | Load one byte and zero-extend to I64 |
| 0 or any other value | Unavailable or incompatible | Call `coil_native_index` |

For example, the bytes `[0, 127, 128, 255]` have a sum of 510. No padding
is required after the last byte. Offsets and lengths always count elements.
If the view covers the requested range, the generated loop reads directly
from storage without runtime calls. Short ranges and insufficient view
lengths use `coil_native_index`. Keep the borrowed vector stable until return.

The bitwise folds `common_bits`, `any_bits`, `parity` and `parity_range`
read packed bytes individually. On word storage they combine four words
at a time using a [vector kernel](vectors.md), then
process up to three remaining words individually. They reuse the 16-byte
view buffer for partial results. The archive driver uses SSE2 on x86-64,
NEON on AArch64 and scalar instructions on baseline RISC-V.

Select `riscv64+v` explicitly to pack the loop on a RISC-V V 1.0 target
with VLEN of at least 128 bits. The archive and binary MIR drivers both
accept this profile, including with unwind tables. The build host does
not need vector hardware.

```bash
scripts/archive-object.sh target/reduce.ccoil parity_range riscv64+v target/parity-v.o \
    --coil-unwind report_panic --optimize --unwind-tables --debug-lines 2>target/parity-v.sites
readelf -A target/parity-v.o
```

The adapter accepts format 35 reductions with a stop position, one I64 load from a borrowed
vector parameter and no stores. It preserves the compiler's optional
final `coil_native_rc` call on the result word. Link the matching runtime
for this call, length and index helpers, and supply the panic hook.
The integer return value requires no caller release.

### Reduce a floating-point vector

Compile the floating-point functions from the [same archive](#reduce-an-integer-vector).

```bash
scripts/archive-object.sh target/reduce.ccoil sum_float,product_float x86_64 \
    target/reduced_float.o --coil-unwind report_panic 2>target/reduced_float.sites
```

Pass a live Coil context and a borrowed `Vec<float>` handle. Keep the
vector stable until return. Coil's `float` uses F64, equivalent to C
`double`. Both functions return F64 and use the target's normal C ABI.

| Call | Third argument | Behavior |
| --- | --- | --- |
| `sum_float(ctx, xs, seed)` | F64 initial sum | Adds every element to the seed. An empty vector returns the seed unchanged, including the sign of zero. |
| `product_float(ctx, xs, n)` | Signed I64 count | Multiplies the first `n` elements starting at 1.0. A nonpositive count returns 1.0. |

The same [read-only view rules](#reduce-an-integer-vector) apply.
Floating-point loops also accept state −3, which supplies a pointer to
packed F32 elements and a count in elements. Armature selects the stride
once per range, widens packed singles to F64 and interprets word storage
as F64 bits. Each operation rounds before the next element is folded,
in source order. For example, a zero seed followed by `[2^54, −2^54, 1]`
sums to 1.0. The [floating-point environment](floating.md) controls
rounding and subnormal handling. Overflow under the default environment
can produce infinity. NaN payloads can vary by target.

If `n` exceeds the length, the checked scalar loop reports reason 5 at
the first missing element. Check the panic state before using the result.
Link the length, view and index helpers and the panic hook. Floating-point
results require no reference-count calls.

For a borrowed `Vec<float32>`, select the single-precision versions.

```sh
scripts/archive-object.sh target/reduce.ccoil sum_single,product_single,single_range x86_64 \
    target/reduced_single.o --coil-unwind report_panic 2>target/reduced_single.sites
```

Use the same argument and result conventions as the table above.
`sum_single` rounds the seed even for an empty vector. Both functions
round each load and each accumulator update to single precision. With
default rounding, a seed of 2²⁴ and elements [1, −2²⁴] produce zero.
Rounding only the final result would give one.

For a slice, use `single_range(ctx, xs, start, end, seed)` with signed
I64 indices and an F64 seed. The end index is exclusive. The function
returns the single-precision sum widened to F64. An empty range returns
the seed rounded to single precision.

Both precisions use scalar instructions. The importer accepts one direct
load, optionally rounded to F32, and follows the MIR accumulator rounding
independently. For F64 expressions that include arithmetic before the
fold, see [expression reductions](#reduce-an-expression-over-a-vector).
Explicit row owners and stores remain unsupported.

### Reduce an expression over a vector

A sum, product, minimum, maximum or integer bitwise fold may compute a term from the current element, the
logical index and values that stay constant during the loop. The
[mapped reduction example](../adapters/fixtures/mapped.coil) includes
`acc += xs[i] * (i + scale)`. The adapter reads the expression from
Coil's format 35 `vecloop` and emits a single traversal. It needs no
intermediate vector.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/mapped.coil -o target/mapped.ccoil
scripts/archive-object.sh target/mapped.ccoil weighted_sum,weighted_float,divided,shifted_product,triangular,scaled_halves \
    x86_64 target/mapped.o --coil-unwind report_panic --optimize --unwind-tables
cc -std=c11 -O2 -Wall -Wextra -Werror tests/mapped.c target/mapped.o -o target/check-mapped
target/check-mapped
```

Pass a live context and a stable borrowed vector. The [C test](../tests/mapped.c)
provides the runtime hooks. The two integer parameters of `weighted_sum`
after the handle are the starting index and the scale. The index used in
the expression remains absolute even when the start is nonzero.

| Call | Initial accumulator | Update |
| --- | --- | --- |
| `weighted_sum(ctx, xs, start, scale)` | 7 | Add `xs[i] * (i + scale)` for each index from `start` |
| `weighted_float(ctx, xs, scale)` | 0.5 | Add `(xs[i] - float(i)) * scale` |
| `divided(ctx, xs, numerator)` | 0 | Add signed `numerator / xs[i]` |
| `shifted_product(ctx, xs, shift)` | 1 | Multiply by `xs[i] - shift` |
| `triangular(ctx, xs, bias)` | 0 | Add `xs[i] * float(k * (k + 1) / 2)` with `k = i + bias` |
| `scaled_halves(ctx, xs)` | 0 | Add `(xs[i] / 2) * 3` with signed division |

A term can use one or two distinct vector loads, addition, subtraction,
multiplication, division, signed I64 to F64 conversion, comparisons, conditional selection and
integer bitwise operations. The two inputs can have different element
types when the expression converts them explicitly. Each vector must
have a consistent type across reads, including at different offsets.
The accumulator can have a different type, for example when counting
matches between two floating-point vectors. Operations run in source
order. A nonempty valid range can use a read-only word view, packed bytes
for I64 elements (state -2) or packed F32 for F64 elements (state -3).
The input type determines which layouts are valid, even when the result
has a different type. An unavailable or short view leaves the entire
range to Coil's scalar continuation. If an integer operation would trap,
only earlier elements contribute to the accumulator. The scalar continuation
resumes at the failing index and reports the original operation's source
location. Repeated reads of the same handle at the same offset share a
view. Each term supports up to two distinct handle and offset pairs. For loops that also write
elements, see [store loops](#write-elements-during-a-vector-loop).

In floating reductions like `triangular`, the adapter can prove that
integer arithmetic on indices and loop constants is safe across the
whole loop. For these expressions it checks once, before requesting a
view, that every logical index and variable integer input falls in
`0..=536870911`. Inputs outside that range still work through the scalar
continuation, including its usual overflow checks. Expressions without a
proof keep their per-element checks. Literal divisors stay visible to
`--optimize`, so division by two can use shifts with signed truncation
toward zero. Floating-point operations retain their original order.

#### Negate, convert and scale elements

The [lane operations example](../adapters/fixtures/lane_ops.coil)
sums a transformed value for each index from `start` to the end of
the vector. Each function starts with a zero accumulator.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/lane_ops.coil -o target/lane_ops.ccoil
scripts/archive-object.sh target/lane_ops.ccoil lane_affine,lane_ineg,lane_fneg,lane_f2i,lane_i2f \
    x86_64 target/lane_ops.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-lanes tests/lane_ops.c target/lane_ops.o
```

| Call | Value added for each element `x` |
| --- | --- |
| `lane_affine(ctx, xs, start, scale, shift)` | `x * scale + shift` with separate double-precision rounding for each operation |
| `lane_ineg(ctx, xs, start)` | Signed integer negation, with a trap for the minimum I64 |
| `lane_fneg(ctx, xs, start)` | Floating-point negation |
| `lane_i2f(ctx, xs, start)` | Signed integer converted to double |
| `lane_f2i(ctx, xs, start)` | Double truncated toward zero and clamped to the signed I64 range, with NaN converted to zero |

The cast applies before accumulation. An integer sum can still overflow
after the cast. The [C test](../tests/lane_ops.c) checks both failure
locations for integer negation and addition.

#### Write elements during a vector loop

The [store loop fixture](../adapters/fixtures/store_loops.coil) covers
format 35 loops with a stop index. It includes a map and two loops that
write a result and update a running sum.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/store_loops.coil -o target/store_loops.ccoil
scripts/archive-object.sh target/store_loops.ccoil scale,map_total,dot_keep \
    x86_64 target/store_loops.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-stores tests/store_loops.c target/store_loops.o
```

| Call | Effect starting at `from` |
| --- | --- |
| `scale(ctx, out, a, k, from)` | Write `a[i] * k + 1.0` and return the final index. A short destination returns -1 before any write. |
| `map_total(ctx, out, xs, from)` | Write `2 * xs[i] + 1` and sum the original integers. |
| `dot_keep(ctx, out, a, b, from)` | Write each double product `a[i] * b[i]` and sum those products in order. |

Provide exclusive access to the output and keep every handle live.
Link `coil_native_view` alongside the usual index, store and length
hooks, even when your runtime always declines views. For a single
numeric store, Armature checks every logical range, requests read views
in store-expression order, then any additional reduction input, and
requests the writable destination last. The reduction can use a separate
expression. Each expression can read up to two elements, for a total
of up to four distinct pairs of vector and offset across both expressions.
Each vector has its own element type.
The output and accumulator can also differ in type. Repeated reads at
the same offset share one load. The arithmetic can use different
constants, different argument values or either order of the inputs.

When all vectors use the same literal zero offset, Armature omits the
offsets from its internal loop arguments. For a nonempty range it checks
the start once for negativity, then compares the exclusive limit with
each vector length and each returned view length. If a logical length
is too short, the scalar loop runs from the original start before
any views are requested. A short view also resumes at the original
start. The runtime hooks and exported function signature stay the same.

**Writable view contract.** For `coil_native_view(handle, 1, out)`,
set `out[0]` to the data pointer and `out[1]` to the element count.
Perform any required write preparation before returning. Keep all
previously granted read views valid, including when the destination
aliases an input. Return 0 if direct writes require per-element
reference accounting or a write barrier.

| State | Destination | Direct write condition |
| --- | --- | --- |
| 1 | Eight-byte words | Any value of the matching numeric type |
| -2 | Unsigned bytes | The integer is in the inclusive range 0–255 |
| -3 | Packed singles | Converting the F64 value to F32 and back preserves all 64 bits |

For each input, the runtime can independently grant a word view or a
matching packed view. The all-word loop uses a fixed eight-byte stride.
Other layouts share a loop that reads each input at its actual width.
Declined, incompatible and short views resume scalar access at the
starting index.

When a value would lose precision, Armature leaves that element untouched
and resumes the scalar loop at its index. The runtime can widen the
destination in `coil_native_store_index`. No borrowed pointer is used
after resuming. For example, mapping `[5, 127, 128]` into a byte vector
with `map_total` writes 11 and 255 directly. The runtime then stores 257
at index 2 and the function returns 260.

The direct loop reads the inputs for each index before writing its
output. If an integer check fails, it leaves that iteration untouched
and resumes the scalar loop with the preceding accumulator. This
preserves the original ordering of writes and failures.

For `map_total`, each input must be in the inclusive range
`[-2^62, 2^62 - 1]` for doubling to succeed. A doubled integer is even,
so adding one still fits in a signed 64-bit word. Armature can skip
that check and test for overflow in the doubling and running sum
together. The sum must fit at every step, even if later terms cancel.

If the running sum in `map_total` overflows after writing
element 2, the output includes element 2. If the multiplication for
element 2 overflows, its store never happens. The
[C example](../tests/store_loops.c) checks both outcomes and shows how to
call the functions when an input and the output are the same vector.

#### Choose what to store

The [conditional store example](../adapters/fixtures/select_stores.coil)
walks from `start` to `a.len()` and returns the final index, or `start`
for an empty range. Pass the output handle first, after the runtime context.

| Function | When the test passes | Otherwise |
| --- | --- | --- |
| `select_int(ctx, out, a, start, threshold, fallback)` | Copy `a[i]` if it exceeds the threshold | Write the fallback |
| `select_float(ctx, out, a, start, threshold, fallback)` | Copy `a[i]` if it equals or exceeds the threshold | Write the fallback, including for unordered comparisons |
| `select_keep(ctx, out, a, start, threshold)` | Copy `a[i]` if it exceeds the threshold | Keep the old output |

Pass doubles for the floating threshold and fallback. Selecting a
floating input preserves the sign of zero. A format 35 selection treats
any nonzero integer mask as true. If evaluating either arm fails a check,
the scalar loop retries the conditional before the lane is written.

For `select_keep`, the runtime must keep the read views of `a` and
`out` valid while the writable view of `out` is active. A direct loop
can write the old value back on a false test. If the output is short,
the scalar loop checks bounds only when the condition calls for a write.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/select_stores.coil -o target/select_stores.ccoil
scripts/archive-object.sh target/select_stores.ccoil \
    select_int,select_float,select_keep x86_64 target/select_stores.o \
    --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-select-stores \
    tests/select_stores.c target/select_stores.o
```

#### Write mixed numeric results

In the [mixed store fixture](../adapters/fixtures/mixed_stores.coil),
`a` holds integers and `b` holds floating-point values. Each loop
starts at `start` and stops before `a.len()`. Pass vector handles as
words. The return type follows the accumulator.

| Function | Value written to `out[i]` | Return value |
| --- | --- | --- |
| `mixed_product(ctx, out, a, b, start)` | `(a[i] as float) * b[i]` | Double sum starting at 0.5 |
| `mixed_sum(ctx, out, a, b, start)` | `a[i] + (b[i] as int)` | Checked integer sum starting at 7 |
| `mixed_keep(ctx, out, a, start)` | `a[i] as float` | Checked sum of the original integers starting at 0 |

For example, a runtime can supply bytes for `a`, packed singles for
`b` and 64-bit floats for the output of `mixed_product`. If the output
also uses packed singles, Armature resumes scalar execution at the first
product that cannot be stored exactly, with the preceding sum.
The [C example](../tests/mixed_stores.c) checks the output prefix and
panic site when either an integer expression or its running sum overflows.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/mixed_stores.coil -o target/mixed_stores.ccoil
scripts/archive-object.sh target/mixed_stores.ccoil mixed_product,mixed_sum,mixed_keep \
    x86_64 target/mixed_stores.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-mixed-stores tests/mixed_stores.c target/mixed_stores.o
```

#### Write shifted and paired inputs

The [range fixture](../adapters/fixtures/store_ranges.coil) uses the same
hooks. Its [C test](../tests/store_ranges.c) exercises offset bounds,
declined views and in-place subtraction.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/store_ranges.coil -o target/store_ranges.ccoil
names=shifted_map,delta_map,delta_total,biased_total,reverse_delta,kept_bits,triple_total,shifted_copy
scripts/archive-object.sh target/store_ranges.ccoil "$names" \
    x86_64 target/store_ranges.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-store-ranges tests/store_ranges.c target/store_ranges.o
```

- `shifted_map(ctx, out, xs, from, bias)` writes `xs[i + 2] + bias` through
  the end of `out`. A full read view must cover two additional elements.
- `shifted_copy(ctx, out, xs, from, limit)` copies `xs[i + 2]` to
  `out[i + 2]` for `from <= i < limit` and returns the final logical index.
  With `from = -2` and `limit = 2` it copies elements 0 through 3.
  Even when both vectors use the same offset, each physical index
  must fit a signed 64-bit word.
- `delta_map(ctx, out, a, b, from)` writes `a[i] - b[i]` through the end
  of `a`. Both maps return the final index.
- `delta_total(ctx, out, a, b, from)` writes the difference and sums
  `a[i] + b[i]`. Each iteration reads both values before writing. If
  `out` aliases `a`, the sum still uses the original value of `a[i]`.

The [independent-expression harness](../tests/independent_stores.c)
checks additional examples from the same archive.

```bash
scripts/run-linux-fixture.sh x86_64 target/check-independent \
    tests/independent_stores.c target/store_ranges.o
```

| Function | Stored value | Reduction |
| --- | --- | --- |
| `biased_total` | `a[i] + bias` | Sum of `b[i] * factor` |
| `reverse_delta` | `a[i] - b[i]` | Sum of `b[i] - a[i]` in double precision |
| `kept_bits` | `a[i] - b[i]` | XOR of `b[i]` starting from 7 |
| `triple_total` | `a[i] - b[i]` | Sum of `b[i] + c[i]` |

All four functions use the direct loop when views are available.
For `triple_total`, Armature requests read views for `a`, `b` and `c`
in order, then a write view for `out`. The two uses of `b[i]` share a
load. If the runtime declines the view for `c`, the loop resumes at
`from` without requesting a writable view. Loops with multiple store
destinations still use the scalar loop.
If the reduction fails after a successful store in source order, the
scalar retry performs that store once before reporting the failure.

#### Write from one pair and sum another

The [four-input example](../adapters/fixtures/four_inputs.coil) exports
`four_total(ctx, out, a, b, c, d, start)`. Pass handles for integer
vectors `a` and `d` and floating-point vectors `out`, `b` and `c`.
For each index from `start` up to but excluding `a.len()`, it writes
`(a[i] as float) - b[i]` to `out[i]` and adds `(c[i] as int) + d[i]`
to a checked integer sum starting at 7.

The runtime can choose packed or word storage separately for all five
views. Keep all five valid through the loop, even when `out` aliases
`b` or `c`. Armature reserves 16 bytes of descriptor storage per view
on the stack. All layouts with at least one packed vector share a single
loop body.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/four_inputs.coil -o target/four_inputs.ccoil
scripts/archive-object.sh target/four_inputs.ccoil four_total \
    x86_64 target/four_inputs.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-four-inputs tests/four_inputs.c target/four_inputs.o
```

To measure the cost of requesting five views, link the same object
with the [benchmark](../benchmarks/four_inputs.c) on a matching Linux host.

```bash
cc -std=c11 -O2 benchmarks/four_inputs.c target/four_inputs.o -o target/bench-four-inputs
target/bench-four-inputs
```

The benchmark alternates between declining views, granting five word
views and granting five packed views. It reports median CPU time per
call over seven samples, checking the sum and each stored element.
Small inputs expose the setup cost. The scalar callbacks access plain
arrays, so use the results to compare these paths on your machine.

The direct loops add code alongside the scalar continuation. For this
example, the x86-64 object built with the flags above grew from 2,224
bytes of `.text` on `fb314be` to 7,970 bytes with the two direct loops
on `e82abd4`. [Matching spill slots](design.md#matching-spill-slots-across-blocks)
reduced that to 7,045 bytes on `c2f67ac`. Omitting the five proven
zero offsets reduced it further to 5,785 bytes. Use
`size -A target/four_inputs.o` to check the cost on your build.

#### Count matches and combine masks

The [counting examples](../adapters/fixtures/counts.coil) use an ordinary
`if` inside a loop. When Coil emits a comparison in the reduction term,
Armature converts its result to a signed 64-bit zero or one and adds it to
the running count. No intermediate mask vector is allocated.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/counts.coil -o target/counts.ccoil
ints=count_int_eq,count_int_ne,count_int_lt,count_int_le,count_int_gt,count_int_ge
floats=count_float_eq,count_float_ne,count_float_lt,count_float_le,count_float_gt,count_float_ge
scripts/archive-object.sh target/counts.ccoil "$ints,$floats" \
    x86_64 target/counts.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-counts tests/counts.c target/counts.o
```

Call `count_int_eq(ctx, xs, key, start, seed)` to count elements equal to
`key`. For example, with `xs = [3, 5, 3, 3]`, key 3, start 1 and seed 10,
the result is 12. Call `count_float_lt(ctx, a, b, start, seed)` to count
indices where `a[i] < b[i]` through the end of `a`. Both examples use a
signed 64-bit seed and return a signed 64-bit count. Replace the suffix
with `eq`, `ne`, `lt`, `le`, `gt` or `ge` for the six comparisons.
Integer comparisons are signed. Positive and negative zero compare equal.
A pair containing a NaN matches only `ne`. If an increment overflows,
the scalar loop retries the matching element and reports the increment
site, even when earlier elements did not match.

The [bitwise examples](../adapters/fixtures/masks.coil) use the same
borrowed vector hooks. Pass `(ctx, xs, start, mask)` for the bitwise
folds and masked count. In place of the mask, `sum_above` takes a
signed threshold and `scale_ints` takes a C `double` factor. The latter
returns a `double` and checks integer overflow before conversion.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/masks.coil -o target/masks.ccoil
scripts/archive-object.sh target/masks.ccoil fold_and,fold_or,fold_xor,sum_above,masked_count,scale_ints \
    x86_64 target/masks.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-masks tests/masks.c target/masks.o
```

| Function | Initial value | Update for each element `x` from `start` |
| --- | --- | --- |
| `fold_and` | -1 | AND with the bitwise OR of `x` and `mask` |
| `fold_or` | 0 | OR with `x ^ mask` |
| `fold_xor` | 7 | XOR with `x & mask` |
| `masked_count` | 0 | Add one if `(x & mask) == 0` |
| `sum_above` | 0 | Add `x` if `x > threshold` |
| `scale_ints` | 0.0 | Add `float(x + 1) * factor` |

#### Compute a dot product

The [dot product fixture](../adapters/fixtures/dot.coil) reads two borrowed
vectors in one pass. Build it and run the [C example](../tests/dot.c)
with the archive driver.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/dot.coil -o target/dot.ccoil
scripts/archive-object.sh target/dot.ccoil dot,dot_int,shifted_dot,weighted_delta \
    x86_64 target/dot.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-dot tests/dot.c target/dot.o
```

Call `dot(ctx, a, b, start)` for doubles or `dot_int(ctx, a, b, start)`
for signed 64-bit integers. Each sums `a[i] * b[i]` from `start` up to
but excluding `a.len()`. Passing the same vector twice computes a sum of
squares. The loop preserves the original order of floating-point
multiplications and additions. A shorter second vector can still cause
a bounds error at the original read. The loop never silently truncates
to the shorter length.

For a second input with a different starting position, the example
`shifted_dot(ctx, a, b, start, offset, scale)` starts at 7 and adds
`(a[i] + scale) * b[i + offset]`. For example, with `start = 1` and
`offset = 2` the first pair is `a[1]` and `b[3]`.

For floating-point differences, `weighted_delta(ctx, a, b, start, weight)`
sums `(a[i] - b[i]) * weight`. Operand order is independent of which
input uses packed storage.

Keep both borrowed vectors and their view data stable throughout the call,
including while obtaining the second view. Each `coil_native_view` call
receives its own two-word output buffer. Each integer input can use words
(state 1) or unsigned bytes (state -2). Each floating-point input can
use words or packed singles (state -3). The loop chooses the two strides
independently, so a packed input can be multiplied by a full-precision
input without copying or narrowing the latter. The compiler emits four
versions of the inner loop for a pair of inputs. This increases code
size and keeps storage checks outside the loop.

Declined, unsupported or short views use scalar reads from the original
start. An integer overflow in the fast loop resumes at that element with
the preceding sum intact.

#### Mix integer and floating-point inputs

The first two [mixed dot products](../adapters/fixtures/mixed_dot.coil)
convert each integer to a double before multiplying. Both start with
an accumulator of 0.5. They read `a[i]` and `b[i + offset]` from
`start` up to but excluding `a.len()`.

| Function | First input | Second input |
| --- | --- | --- |
| `int_float_dot(ctx, a, b, start, offset)` | `Vec<int>` | `Vec<float>` |
| `float_int_dot(ctx, a, b, start, offset)` | `Vec<float>` | `Vec<int>` |

For example, with `start = 3` and `offset = 2`, the first pair is
`a[3]` and `b[5]`. Coil's range guard uses the checked scalar loop
for negative offsets. Each input uses its own element stride. A byte view
of the integer vector can be paired with a packed single-precision view
of the floating-point vector. The generated code reads both directly,
widens each operand and accumulates in source order.

For an integer result, `truncated_dot(ctx, a, b, start)` starts at 7.
It multiplies each integer in `a` by the signed integer conversion of
the corresponding float in `b`. The multiply and add each check for
overflow. On failure, the scalar continuation retries that pair with
the preceding sum, preserving the panic location.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/mixed_dot.coil -o target/mixed_dot.ccoil
scripts/archive-object.sh target/mixed_dot.ccoil int_float_dot,float_int_dot,truncated_dot \
    x86_64 target/mixed_dot.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-mixed-dot tests/mixed_dot.c target/mixed_dot.o
```

The [C fixture](../tests/mixed_dot.c) checks both input orders, short
or incompatible views and the panic site for a missing right element.
For loops that also write a vector, see
[Write mixed numeric results](#write-mixed-numeric-results).

#### Preserve single-precision arithmetic

Use `float32` in the Coil source when the calculation itself needs
single-precision rounding. The [rounded reductions](../adapters/fixtures/rounded.coil)
exercise dot products, scaled sums and products of shifted elements.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/rounded.coil -o target/rounded.ccoil
scripts/archive-object.sh target/rounded.ccoil singles_dot,singles_scaled,singles_product \
    x86_64 target/rounded.o --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-rounded tests/rounded.c target/rounded.o
```

The format 35 interface passes and returns these scalar values as C
`double`. The [C harness](../tests/rounded.c) shows the runtime hooks.
The adapter preserves each explicit `fround32` in a term and rounds the
accumulator after each addition or multiplication when the fold requests
it. This applies even to inputs held in full-width words.

| Call | Initial value | Operation per element from `start` |
| --- | --- | --- |
| `singles_dot(ctx, a, b, start)` | 0 | Add the rounded product of the two rounded elements |
| `singles_scaled(ctx, xs, start, scale)` | 0 | Add the rounded product of the element and scale |
| `singles_product(ctx, xs, start, shift)` | 1 | Multiply by the rounded sum of the element and shift |

#### Check Coil's vector kernels

With a matching Coil checkout and the archive driver built, the following
runs the nine numerical functions from Coil's `vec_reduce.coil` example.
The [host harness](../testing/vec_reduce.c) checks return values and
stored elements for five starting indices with views declined, with word
views, and with packed bytes for the integer input.
It supplies its own data and bypasses the example's timing and I/O code.

Run on Linux x86-64. The cross-target runs also require Clang, LLD and
QEMU user-mode emulation. To run locally with a C compiler alone after
building the driver, use only `x86_64` in the loop.

```bash
set -e
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    ../coil-lang/examples/perf/vec_reduce.coil -o target/vec_reduce.ccoil
kernels=sum,sum_guarded,dot,scale,vmax,count,xor,map_total,dot_keep
for arch in x86_64 aarch64 riscv64; do
    scripts/archive-object.sh target/vec_reduce.ccoil "$kernels" "$arch" \
        "target/$arch-vec-reduce.o" --coil-unwind report_panic --optimize --debug-lines --unwind-tables
    scripts/run-linux-fixture.sh "$arch" "target/$arch-vec-reduce" \
        testing/vec_reduce.c "target/$arch-vec-reduce.o"
    echo "$arch passed"
done
```

To time the three store loops and four integer reductions on the x86-64
host, reuse the object above. The first command grants word views and
the second grants unsigned byte views for values cycling from 0 to 255.
The third times the same stores with packed inputs and destinations.
It uses integers from 0 to 127 and exactly representable floating-point
products so the runtime can keep the packed layout throughout.

```bash
scripts/run-linux-fixture.sh x86_64 target/time-stores -DTIME_STORES \
    testing/vec_reduce.c target/x86_64-vec-reduce.o
scripts/run-linux-fixture.sh x86_64 target/time-bytes -DTIME_BYTES \
    testing/vec_reduce.c target/x86_64-vec-reduce.o
scripts/run-linux-fixture.sh x86_64 target/time-packed -DTIME_PACKED \
    testing/vec_reduce.c target/x86_64-vec-reduce.o
```

The harness checks all nine functions first. It reports median CPU
nanoseconds per element over nine samples after warm-up, alternating
between declined and granted views. Each sample runs 201 calls over
8,192 elements with starting indices cycling through 0, 1 and 2.
These timings include the harness hooks and exclude compilation.
Use a native host for timing. Emulation is useful for correctness checks.

#### Check the spectral norm workload

With the [archive driver](#compile-selected-functions-from-a-coil-archive)
built, run the following on a supported 64-bit Linux host.

```bash
COIL_LANG=../coil-lang scripts/bench-spectral.py --rounds 15
```

The script compiles `times_a` and `times_at` from Coil's
`examples/perf/nbody.coil`. The [host harness](../benchmarks/spectral.c)
supplies vector storage and runs the same 250-element calculation for ten
rounds. Every run must agree with the scaled norm printed by Coil. The
script reports median process times for a contiguous view and for a
declined view. Compilation is excluded. To compare code generators,
pass `--baseline-object PATH` with another object defining those same two
functions and hooks. This comparison times the generated matrix kernels
inside the C harness. It does not time the entire Coil runtime.

### Choose a minimum or maximum

The [extrema fixture](../adapters/fixtures/extrema.coil) folds a borrowed
vector into a seed. A loop compares each element `x` to the current
accumulator and replaces the accumulator only if the comparison succeeds.
The adapter accepts these four format 35 reductions for signed integers,
doubles and single-precision values.

| Function prefix | Replacement condition | Which equal value wins |
| --- | --- | --- |
| `min_first_` | `x < acc` | First |
| `min_last_` | `x <= acc` | Last |
| `max_first_` | `x > acc` | First |
| `max_last_` | `x >= acc` | Last |

Append `int`, `float` or `single` to the prefix. For example, compile
one function of each type with the [archive driver](#compile-selected-functions-from-a-coil-archive).

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/extrema.coil -o target/extrema.ccoil
scripts/archive-object.sh target/extrema.ccoil max_first_int,min_last_float,max_last_single \
    x86_64 target/extrema.o --coil-unwind report_panic --optimize --unwind-tables \
    2>target/extrema.sites
```

All three functions take `(context, handle, seed)`. Use a live Coil
context, a borrowed handle of the matching vector type and the
[same runtime helpers](#reduce-an-integer-vector) as for other reductions.
For `int`, the seed and result are signed I64. Both floating-point
variants pass and return F64. The `single` variant rounds the seed and
each incoming value to F32 before comparison.

The seed participates as the first value, so an empty array returns the
seed at the selected precision. With a seed of `+0.0` and one element
`-0.0`, `min_first_float` returns `+0.0` and `min_last_float` returns
`-0.0`. Comparisons against NaN are false. A NaN element leaves the
accumulator unchanged, and a NaN seed stays NaN. The indexed and
read-only view paths use the same comparisons.

#### Compare computed candidates

The [computed extrema example](../adapters/fixtures/mapped_extrema.coil)
returns the best value from `start` onward, or `seed` for an empty range.
Each iteration computes its candidate before comparing it to the current
best. No temporary vector is needed.

| Function | Candidate | Replace the current best when |
| --- | --- | --- |
| `min_shifted(ctx, xs, start, seed, bias)` | Checked integer `xs[i] + bias` | Strictly smaller |
| `max_scaled(ctx, xs, start, seed, factor)` | Double `xs[i] * factor` | Greater or equal |
| `min_product(ctx, a, b, start, seed)` | Integer `a[i]` converted to double and multiplied by double `b[i]` | Strictly smaller |

The product loop uses the length of `a`. A short second input or
overflowing addition resumes scalar execution so the original source
location is available even after an earlier candidate won. For
`max_scaled`, equal zeros take the sign of the latest candidate.
An unordered comparison keeps the current best, including a NaN seed.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/mapped_extrema.coil -o target/mapped_extrema.ccoil
scripts/archive-object.sh target/mapped_extrema.ccoil \
    min_shifted,max_scaled,min_product x86_64 target/mapped_extrema.o \
    --coil-unwind report_panic --optimize --unwind-tables
scripts/run-linux-fixture.sh x86_64 target/check-mapped-extrema \
    tests/mapped_extrema.c target/mapped_extrema.o
```

### Write a scalar vector element

Use the [write examples](../adapters/fixtures/writes.coil) with the
[archive driver](#compile-selected-functions-from-a-coil-archive).

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/writes.coil -o target/writes.ccoil
scripts/archive-object.sh target/writes.ccoil write_int,write_float,write_bool,write_byte,swap \
    x86_64 target/writes.o --coil-unwind report_panic 2>target/writes.sites
```

Pass a live runtime context, a borrowed mutable vector handle, an I64
index and a value matching the vector's element type. Use I64 for integers
and bytes, F64 for floats and Bool for booleans. The caller keeps the
vector alive and must provide exclusive access during mutation. These
examples return the unit word zero. Check the context for a pending panic
before continuing in [unwind mode](#propagate-a-panic-to-coil).

For example, `write_int(context, xs, 1, 9)` updates the second element.
`swap(context, xs, 0, 1)` then exchanges the first two elements. The swap
reads both elements before either write, so an invalid second index
leaves the vector unchanged. In general, a panic stops later instructions
and preserves earlier writes.

Each scalar store checks `coil_native_len(handle)` before calling
`coil_native_store_index(context, handle, index, word)`. The word preserves
the float bit pattern and represents a boolean as zero or one. A negative
or oversized index reports reason 5 at the assignment and skips the store.
Use `--coil-rc` for standalone traps. For an owning function, use [deferred cleanup](#write-through-an-owned-vector-parameter).
Both modes support scalar stores (`storeindex.num`).

### Replace a nested vector

The [nested vector example](../adapters/fixtures/nested.coil) assigns
`xs[i] = v` where `xs` is a `Vec<Vec<int>>`. Compile both entry points
with the [archive driver](#compile-selected-functions-from-a-coil-archive).
Both require [deferred cleanup](#defer-releases-after-an-owning-read-fails)
because the function holds a temporary reference during the bounds check.

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/nested.coil -o target/nested.ccoil
scripts/archive-object.sh target/nested.ccoil 'replace,replace$own' x86_64 \
    target/nested.o --coil-unwind report_panic --defer queue_cleanup 2>target/nested.sites
```

Pass four words in order, the live context, outer vector handle, signed
index and replacement row handle. Both functions return the unit word
zero. Check the runtime panic state before continuing. Choose the entry
point according to ownership at the call site.

| Entry point | Caller transfers | Cleanup words on bounds failure |
| --- | --- | --- |
| `replace` | Neither argument | `[share]` |
| `replace$own` | One owner each for `xs` and `v` | `[xs, share]` |

Armature calls `coil_native_cow(context, v, 0)` to share the row. A pinned
row can yield a different handle. The function retains that handle and,
in the owning variant, releases the incoming owner of `v`. A bounds
failure reports reason 5 at the assignment without changing the vector.
On success, `coil_native_store_index` accounts for the old and new elements.
The function then releases its temporary share and any transferred owner
of `xs`. Later mutations of the original row follow Coil's copy-on-write
rules.

The importer checks the complete single-block share, safepoint alias,
owned store and release sequence, including the cleanup pad. Arbitrary
reference expressions and in-place uniqueness checks are outside this pattern.

### Store a string in a vector

The [string fixture](../adapters/fixtures/text_rows.coil) assigns a borrowed
string to an element of a borrowed `Vec<string>`. Compile the checked store
with the [archive driver](#compile-selected-functions-from-a-coil-archive).

```bash
coil compile --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/text_rows.coil -o target/text_rows.ccoil
scripts/archive-object.sh target/text_rows.ccoil write_text x86_64 \
    target/text_rows.o --coil-unwind report_panic --defer queue_cleanup 2>target/text_rows.sites
```

Call `write_text(context, vector, index, string)` with four 64-bit words.
Keep both handles live until return. The result is the unit word zero.
Check the panic state before continuing. In addition to the length, store
and reference-count helpers, link Coil's `coil_native_host` and provide
the [panic and cleanup hooks](#defer-releases-after-an-owning-read-fails).

Coil can copy a short view of a large string to avoid keeping the whole
buffer alive. Armature retains the input and passes that extra owner to
`string_keep` (format 35 host 245, layout zero, one argument). The returned
handle may differ from the input. On success the vector acquires the
returned string and the function releases its temporary owner. An invalid
index reports reason 5 at the assignment and queues that same temporary
handle as the only cleanup word. The vector remains unchanged.

This path requires the compiler's single-block retain, keep, store and
release-only cleanup sequence. It does not accept owning string parameters
or arbitrary host calls on references.

### Read a temporary vector without a heap allocation

The adapter recognizes a single-use scalar vector built from parameters
and scalar constants, indexed once and released before return. The [sample functions](../adapters/fixtures/temporary.coil)
return integers, floats, booleans and bytes. Compile them after building
the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/temporary.coil -o target/temporary.ccoil
scripts/archive-object.sh target/temporary.ccoil lookup_int,weights,mask,octets \
    x86_64 target/temporary.o --coil-unwind report_panic 2>target/temporary.sites
nm -u target/temporary.o
```

Only `report_panic` should appear as an external dependency. For example,
`lookup_int(context, 3, 5, 1)` returns 5. The `weights` function repeats
the pattern `[-0.0, a, 1.25]` eleven times. Calling
`weights(context, 2.5, 0)` preserves the negative zero, while index 1
returns 2.5. An index below zero or above
32 in this fixture reports reason 5 at the index expression. Follow the
[unwind calling convention](#propagate-a-panic-to-coil). Use `--coil-rc`
instead for standalone traps. Both modes keep the leading context argument.

The generated function checks bounds before materializing constants
and filling the stack buffer. Repeated constants share one IR value.
Elements occupy one byte for booleans and bytes, eight for integers and
floats. The buffer shares the 96 KiB frame budget with spills.
No temporary owner needs release on either path.

Armature can store one copy of a repeating pattern. The 33-element
`weights` example uses 24 bytes of array storage instead of 264. The
bounds check still uses 33. Only the valid path reduces the index modulo
three. Power-of-two patterns use a bit mask, and a uniform literal returns
the element directly, including byte narrowing when required.

The adapter compares IR value IDs, so distinct parameters stay distinct
even when their runtime values happen to match. It checks the entire
pattern, including any partial repeat at the end. If the search reaches
its budget of twice the element count in comparisons, it falls back to
the full buffer. This keeps the search linear with constant scratch space.

Stack lowering requires a single MIR block with optional scalar constants,
a scalar array literal, the compiler's retain and cleanup bookkeeping,
a parameter index and a direct return of the selected value. Both `--early-free on` and
`--early-free off` produce the same object code and panic sites.

### Read a small vector that Coil split into branches

For [these small literals](../adapters/fixtures/small.coil), Coil selects a
scalar directly on the valid paths. Armature handles both the two-element
`select` in `lookup_pair` and the branches and merged values in the
four-element examples. It replaces the fallback allocation and read with
a bounds trap at the original index expression. This form needs neither a
heap object nor an array on the stack.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/small.coil -o target/small.ccoil
scripts/archive-object.sh target/small.ccoil lookup_int,lookup_pair \
    x86_64 target/small.o --coil-unwind report_panic 2>target/small.sites
```

For example, `lookup_int(context, 3, 5, 3)` returns 5. Index 4 invokes
`report_panic(context, 5, 0)` for this selection order. Use a separate
object for each example because their function names overlap.

The adapter accepts one fallback block. Every edge into it must be the
true arm of a signed comparison of the same index parameter against zero
(`i < 0`) or the literal length (`i >= length`). The constants must come
from the entry block. A different guard, extra predecessor without proof
or unrecognized cleanup sequence causes an import error. Both vector
forms require the compiler's release-only cleanup pad.

### Propagate a panic to Coil

Use `--coil-unwind SYMBOL` in place of `--coil-rc` when the caller is a
Coil runtime frame that checks for panic after a call. This mode uses
the same leading context argument and automatically emits a
[site table](#report-source-locations-for-traps) on standard error.
For example, build the [bounds fixture](../testing/bounds.coil) after
building the archive driver.

```bash
coil compile --root adapters/fixtures --root ../coil-stdlib/src \
    --fold-calls off --auto-par off testing/bounds.coil -o target/bounds.ccoil
scripts/archive-object.sh target/bounds.ccoil samples::read_int x86_64 \
    target/read.o --coil-unwind report_panic 2>target/read.sites
```

The library equivalent is
`coil::section::import_coil_unwind(section, names, "report_panic")`.
It returns the graphs and their shared `TrapSite` table. For each
function with bounds or arithmetic guards, Armature redirects failures
to one block that calls the supplied symbol and returns a zero value
of the function's result type. Successful paths keep their ordinary results.

The driver must provide the following hook and caller behavior.

1. Define `int64_t report_panic(int64_t context, int64_t reason, int64_t site)`.
   Use the [reason codes](#integer-traps) unchanged. Map the local site
   through this object's table to the native site assigned by your linker
   or runtime driver. Preserve the body, source span and inline scope.
2. Call `coil_native_unwind(context, reason, native_site)` and return zero.
   The hook's result is ignored. Passing `coil_native_unwind` directly is
   rejected because the two site number spaces are independent.
3. **Check the context before using the result.** On panic, discard the
   placeholder, propagate the failure with the caller's site and perform
   the caller's cleanup. A zero result alone cannot indicate failure.

Run `scripts/check-runtime.sh` on x86-64 Linux to compare a mixed
executable's panic output, caller trace and exit status with both Coil
engines. The [test hook](../tests/runtime_unwind.c) looks up one known
frame in the toolkit's private report table. That lookup is specific to
the fixture. Production drivers need their own site mapping.

### Transfer owned parameters

When a caller finishes using its arguments at a call, Coil may emit a
second body with the suffix `$own`. Use `--coil-rc` or `import_coil_rc`
for this body. Check the archive with `--list` first. The compiler decides
which variants to generate. Quote the name so the shell preserves `$own`.

```bash
coil compile --root adapters/fixtures --root ../coil-stdlib/src \
    --fold-calls off --auto-par off testing/rc_program.coil -o target/rc-program.ccoil
scripts/archive-object.sh target/rc-program.ccoil 'retained::sign_text$own' \
    x86_64 target/sign-owned.o --coil-rc
nm target/sign-owned.o
```

Both variants take the current runtime context first. They differ in
what the caller gives up.

| Symbol | Input ownership | Result |
| --- | --- | --- |
| `retained::sign_text` | Caller lends three handles | Callee retains the selected handle |
| `retained::sign_text$own` | Caller transfers three owners | Callee releases two and transfers the remaining owner |

The caller must supply one owner **per managed argument position**, even
if two positions contain the same handle. After calling the owning variant,
release only the returned owner and any independent references you kept.
Passing a borrowed handle in an owning position can free a live object.

Armature checks the original function name inside the archive against
the variant name. It follows the compiler's unconditional `rc.dec`
operations in order, emitting `coil_native_rc(context, word, 1)` at each
release. All incoming paths to a block must agree on the owners still
live. A managed return must transfer exactly one remaining argument.
A scalar return must release all incoming owners before returning.
The verifier rejects length reads, indexed reads and writes after release.

Owning functions support length reads, scalar constants, comparisons,
branches and [one-word selectors](#consume-an-option-or-result). [Checked arithmetic](#defer-releases-after-an-arithmetic-failure)
requires cleanup support. Calls to other functions, conditional releases
and fresh managed allocations remain unsupported.
The adapter leaves the choice between the two variants to the driver.

### Defer releases after an owning read fails

When the compiler emits an [owning variant](#transfer-owned-parameters)
with a release-only cleanup pad, add `--defer SYMBOL` to unwind mode.
For example, the [owning fixture](../testing/owned_bounds.coil) reads two
boolean vectors and returns one of two strings.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    testing/owned_bounds.coil -o target/owned_bounds.ccoil
scripts/archive-object.sh target/owned_bounds.ccoil 'pick$own' x86_64 \
    target/pick.o --coil-unwind report_panic --defer queue_cleanup 2>target/pick.sites
```

The equivalent API is
`coil::section::import_coil_cleanup(section, names, "report_panic", "queue_cleanup")`.
Follow the [unwind calling convention](#propagate-a-panic-to-coil) and
provide a second hook with this signature.

```c
int64_t queue_cleanup(int64_t context, const int64_t *words, int64_t count);
```

Armature calls the panic hook first. The queue hook must arrange for
each nonzero word to lose one owner when Coil runs deferred cleanup.
**Copy the words before returning.** The buffer is valid only during
the hook. Coil's `coil_native_defer` copies it when supplied with a
matching cleanup function. Return zero. See the [runtime test](../tests/runtime_unwind.c)
for a four-word example.

| Execution path | Words sent to the queue |
| --- | --- |
| First index fails | `[left, right, a, b]` |
| Second index fails | `[0, right, a, b]` |
| Function succeeds | No queue call |

A cleared slot represents an owner already released by the function.
Equal handles in distinct positions still represent separate owners.
The verifier tracks these positions across control flow. Generated code
writes the temporary buffer only on failure. Its eight bytes per position
share the function's stack frame budget.

This mode accepts the compiler's contiguous parameter homes in argument
order, clears paired with unconditional decrements and a validated pad
that releases those homes and resumes unwinding. Arbitrary user `defer`
bodies remain unsupported. A [retained loop element](#scan-a-vector-of-managed-values)
uses one home per simultaneously retained element. The importer rejects unrecognized
cleanup code.

### Write through an owned vector parameter

An owning function can update a live scalar vector and read it again.
Use the same panic and queue hooks as for [owning reads](#defer-releases-after-an-owning-read-fails).
The caller transfers the vector owner to the function. The scalar being
stored carries no owner.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    testing/owned_write.coil -o target/owned_write.ccoil
scripts/archive-object.sh target/owned_write.ccoil 'assign$own' x86_64 \
    target/assign.o --coil-unwind report_panic --defer queue_cleanup 2>target/assign.sites
```

The [example](../testing/owned_write.coil) takes the context followed by
`left, right, i, a, b`. It reads `left[0]` and releases `left`. A false
value skips the write entirely and returns the owner of `b`. Otherwise
it sets `right[i]` to true and reads it back to choose the result.

If the write fails its bounds check, the panic hook receives reason 5
at the assignment. The queue receives `[0, right, a, b]`. The store and
subsequent read do not run. A failure at the earlier read instead queues
`[left, right, a, b]`. On success the function releases the vector and
the unselected string in the order specified by Coil.

### Defer releases after an arithmetic failure

An owning function with the same verified cleanup pad can combine scalar
reads with checked I64 addition, subtraction, multiplication, division,
remainder, exponentiation, negation and shifts. Use the same two hooks and keep the
[site table](#report-source-locations-for-traps) with the generated object.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    testing/owned_arithmetic.coil -o target/owned_arithmetic.ccoil
scripts/archive-object.sh target/owned_arithmetic.ccoil 'ratio$own' x86_64 \
    target/ratio.o --coil-unwind report_panic --defer queue_cleanup 2>target/ratio.sites
```

In [this example](../testing/owned_arithmetic.coil), the function reads
`flags[0]` and releases the vector before evaluating `x / y + x`. If the
flag is false, it skips the arithmetic and returns the second string.
A failed division or addition queues `[0, a, b]`. A failed vector read
queues `[flags, a, b]`. The two arithmetic operations have separate sites.
Division by zero reports reason 2. Signed overflow reports reason 1 at
the division or addition that failed.

The [power fixture](../testing/owned_power.coil) uses the same hooks for
`x ** y`. The negative exponent check and both multiplication checks
share one site for this expression. A negative exponent reports reason 3.
Overflow while squaring the factor or multiplying the accumulator reports
reason 1. The loop preserves the owners that were live when it started.
In this fixture, both failures queue `[0, a, b]` exactly once.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    testing/owned_power.coil -o target/owned_power.ccoil
scripts/archive-object.sh target/owned_power.ccoil 'powered$own' x86_64 \
    target/powered.o --coil-unwind report_panic --defer queue_cleanup 2>target/powered.sites
```

### Link a second object or C helper

Use `coil::section::import_bound(section, names, handler, bindings, locations)`
when a direct call targets a function outside the group. It returns
`Result<(Vec<Graph>, Vec<TrapSite>), string>`. Set `locations` to true for
the [source site table](#report-source-locations-for-traps). Otherwise the
table is empty and the handler receives ordinary MIR value numbers.

Each `coil::section::Binding` takes the original entry label, the linker
symbol and an `armature::ir::Prototype`. For example, a driver can use
`new Binding(label, "select_amount", new Prototype([Width::Bool, Width::F64, Width::I64], Width::F64))`
for a provider with the C signature
`double select_amount(_Bool yes, double amount, int64_t delta)`.
Get the label from the callee's entry in the same compilation. It can
change on recompilation. The symbol can name another Armature definition
or a C implementation with the same behavior and ABI. The driver must
ensure the linked provider implements that contract.

The command-line equivalent is `--import LABEL SYMBOL RESULT[,PARAM...]`.
Repeat the option for each binding. Omit the comma and parameters for a
zero-argument function. Scalar types are `i64`, `bool` and `f64`.
For a [two-word result](#return-two-scalar-words), join the two scalar
result types with `+`. The numeric combinations `i64+i64`, `i64+f64`,
`f64+i64` and `f64+f64` use prototype result widths `I64Pair`,
`I64F64`, `F64I64` and `F64Pair`.

For Boolean fields, call `coil::section::import_typed_group` with the
same arguments as `import_c_group`, followed by a `Vec<PairBinding>`.
For example, use `new PairBinding(label, "swap_flags", [Width::Bool,
Width::Bool], Width::Bool, Width::Bool)`. The last two widths describe
the fields in declaration order. Supply each label once, either in this
list or in `options.bindings`. Ordinary `Binding` prototypes describe
numeric pairs only.

The fixture scripts above write the current compilation's arguments to `target/caller.args`.

```sh
read -r -a imports < target/caller.args
target/test-section x86_64 weighted_total target/caller.cnmir "${imports[@]}" > target/caller.o
target/test-section x86_64 bump_base target/provider.cnmir > target/provider.o
readelf -rW target/caller.o
```

Here `weighted_total` calls `bump_base` in the second object and
`select_amount` in the [C test](../tests/section_calls.c). The reader
rejects missing labels, conflicting signatures and collisions with
definitions or the handler. Ordinary direct-call bindings do not implement
Coil's dynamic library initialization or `extern` calls.

### Dispatch function parameters

For a scalar Coil function that calls a function parameter, bind that
parameter to a C dispatcher with
`--callback FUNCTION INDEX SYMBOL RESULT,i64[,PARAM...]`. The index is
zero-based in the selected function's MIR parameter list. The compiled
entry takes a borrowed I64 handle in place of the function value. At each
indirect call, Armature passes that handle as the dispatcher's first
argument, followed by the original arguments in order. The dispatcher
returns the scalar result.

For example, `compose_word(f, x)` in the
[fixture](../adapters/fixtures/callbacks.coil) calls `f(f(x))` and adds
`x`. Its C signature is `int64_t compose_word(int64_t handle, int64_t x)`.
The binding below calls `int64_t apply_word(int64_t handle, int64_t x)`
twice. The [example provider](../tests/dispatch.c) uses the handle to
choose an implementation. The second function has two independent
bindings with Boolean and floating-point results.

After [building the archive driver](#compile-selected-functions-from-a-coil-archive),
run on Linux x86-64 with the following commands.

```sh
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/callbacks.coil -o target/callbacks.ccoil
scripts/archive-object.sh target/callbacks.ccoil --closure \
    bump,scale,positive,chain_word,relay_amount x86_64 target/dispatch.o \
    --callback compose_word 0 apply_word i64,i64,i64 \
    --callback choose_amount 1 test_word bool,i64,i64 \
    --callback choose_amount 2 apply_amount f64,i64,f64,i64
cc -DDISPATCH_MAIN tests/dispatch.c target/dispatch.o -o target/dispatch
target/dispatch
```

The example also exercises forwarding through direct calls. The archive
driver follows `chain_word → relay_word → compose_word` and
`relay_amount → choose_amount`. Bind only parameters that actually invoke
the callback. A wrapper that just forwards a handle needs no additional
binding. The adapter tracks parameter positions even when a helper changes
their order. The same borrowed handle reaches the dispatcher.

With the Coil API, create `options = Imports::new()` from
`coil::section`. Push a `CallbackBinding` into `options.callbacks` for
each parameter used as a callee. For example, use
`new CallbackBinding("compose_word", 0, "apply_word", new Prototype([Width::I64, Width::I64], Width::I64))`.
Call `import_configured(section, names, options)?` to obtain the graphs
and optional site table. Set `options.handler`, `bindings`, `hosts`,
`locations` and `access` as needed. Defaults use direct traps, no
bindings, no site table and disabled raw memory.

The embedding runtime owns the handle and keeps its target and captures
alive through the entire call. Its dispatcher must implement the function
value's behavior, including runtime state and error handling. Armature
does not inspect the handle or treat it as a code address. For actual C
function pointers use the [typed callback API](calls.md#calling-through-a-function-pointer).

A `HeapRef` parameter may be invoked by a bound one-result `CallIndirect`
or forwarded to a callback parameter of a definition or declared import.
Each handle must reach a bound call or imported callback parameter.
All uses must agree on one dispatcher symbol and signature. Recursive groups are allowed
when the forwarding chain reaches such a call. The reader rejects
conflicting, missing, duplicate or unused bindings, and keeps ordinary
integers distinct from handles even though both occupy I64 registers.

Returning borrowed parameters, reading object fields, dictionary calls and multiword
results remain unsupported. The archive driver cannot infer targets
chosen solely by an external dispatcher. Include those definitions as
roots or link them separately. With `--closure`, the driver automatically
includes targets of function values constructed by the selected Coil code.

### Choose a callback at runtime

A function can choose between borrowed callbacks in a branch or carry
the choice into the next loop iteration. The reader accepts both MIR
`phi` and `select` for these handles. When the function invokes the
chosen callback, bind **every possible source parameter** to the same
dispatcher and signature. A function that only forwards the choice can
still rely on the destination's binding.

In [this example](../adapters/fixtures/choices.coil), `pick_word` invokes
one of two functions and `pick_loop` changes the function between calls.
Both take callbacks at zero-based positions 1 and 2. A third function,
`named_choice`, passes the named functions `bump` and `decrease` to
`pick_word` from Coil. The
[C dispatcher](../tests/choices.c) maps handle 11 to `bump` and 22 to
`decrease`. Run on x86-64 Linux after building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/choices.coil -o target/choices.ccoil
scripts/archive-object.sh target/choices.ccoil --closure named_choice,pick_loop \
    x86_64 target/choices.o \
    --function @bump 11 invoke_choice i64,i64,i64 \
    --function @decrease 22 invoke_choice i64,i64,i64 \
    --callback pick_word 1 invoke_choice i64,i64,i64 \
    --callback pick_word 2 invoke_choice i64,i64,i64 \
    --callback pick_loop 1 invoke_choice i64,i64,i64 \
    --callback pick_loop 2 invoke_choice i64,i64,i64
cc -DCHOICES_MAIN tests/choices.c target/choices.o -o target/choices
target/choices
```

The program prints the branch, loop and named-call results for inputs from −2
through 16 and checks how often the dispatcher ran. The caller must keep
both handles valid throughout the call. A MIR `ClearWord` on a borrowed
handle has no managed frame root to release and yields the false unit
token.

### Pass named functions from Coil

Use `--function LABEL HANDLE DISPATCHER RESULT,i64[,PARAM...]` for each
capture-free function value created by the selected bodies. Use
`@NAME` as shown above or get the numeric label with `--list`. Choose a
stable integer handle unique within the dispatcher and teach the dispatcher
to call the corresponding target. Here `--closure` finds `bump` and
`decrease` when `named_choice` constructs the two callbacks. To link a
target separately, supply a matching `--import`. The target takes
only the scalar arguments after the handle. For example, the dispatcher
`invoke_choice` takes two integers and calls `bump` with just the second.
The adapter verifies both signatures. The dispatcher owns the mapping
from handles to implementations.

For library use, pass a vector of
`new FunctionBinding(label, handle, symbol, signature)` as the fourth
argument to `coil::section::import_functions(section, names, options, functions)`.
Use the same `Imports` options and dispatcher prototypes as for borrowed
parameters. This API also returns the graphs and trap sites.

The generated code uses constant handles. There is no runtime allocation
or reference counting for these values. The reader accepts only the
compiler's reference cleanup for these handles. Custom cleanup, partial
application and escaping handles remain unsupported with `--function`.

### Borrow a closure with scalar captures

Use `--capture LABEL DISPATCHER RESULT,i64[,PARAM...]` when a lambda
captures scalar values and all calls finish before the creating function
returns. Armature saves a snapshot of the captures on the stack and
generates the dispatcher in the same object. Use the dispatcher name
in the matching `--callback` declarations. Lambdas with the same call
signature can [share a dispatcher](#share-one-dispatcher-across-lambdas).

The [fixture](../adapters/fixtures/captures.coil) passes a lambda to
`apply_twice`. It captures an integer, a double and a Boolean, then takes
one integer argument. The dispatcher takes the environment address and
that integer. It loads the three captures in MIR order and calls the
lambda with the captures first. No C dispatcher or heap allocator is
required.

Run on x86-64 Linux after building the archive driver. With
`--capture-in captured`, the driver finds the single distinct captured
lambda constructed by `captured`. This works even when edits change the
lambda's source offset. The option fails if the function constructs no
captured lambda or constructs several different ones. Use `--list` and
`--capture LABEL` to identify a specific target in that case.
`--closure` selects the lambda and `apply_twice` from the single root.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/captures.coil -o target/captures.ccoil
scripts/archive-object.sh target/captures.ccoil --closure captured \
    x86_64 target/captures.o \
    --capture-in captured invoke_capture i64,i64,i64 \
    --callback apply_twice 0 invoke_capture i64,i64,i64
cc -DCAPTURES_MAIN tests/captures.c target/captures.o -o target/captures
target/captures
```

The [C test](../tests/captures.c) checks two sets of captures for each
input from −10 through 10 and prints the first result for each input.
The first three lines should be `318`, `259` and `206`.

For library use, call
`coil::section::import_captures(section, names, options, functions, captures)`.
The last argument is a vector of
`new CaptureBinding(label, symbol, signature)`. The returned graphs start
with the selected definitions, followed by one dispatcher per distinct
symbol in order of first appearance. Export each appended graph under
that symbol.
Trap site body indices still refer to the selected definitions.

**Lifetime and ABI.** The current reader accepts 1–16 scalar words
(`i64`, `f64`, `bool`) per environment. Each occupies an eight-byte slot. Repeated calls may borrow
the same environment. Any external provider must use the matching
dispatcher and must never retain the address. An arbitrary integer handle
is invalid for these dispatchers. To return a fresh closure, use a
[factory](#return-a-closure-to-its-caller). Capturing managed references,
partial application and user cleanup remain unsupported.

### Return a closure to its caller

Use `--factory FUNCTION DISPATCHER RESULT,i64[,PARAM...]` for a local
function that constructs a new closure and returns it. The caller owns
the storage, so the result remains valid when the factory returns. A
factory binding covers all captured lambdas returned by the function. The types
describe the dispatcher, starting with its result and environment address.

In [this example](../adapters/fixtures/factory.coil), `adder` captures
an integer and `adjust` captures a double and a Boolean. Both return
functions from integer to integer. The caller `combine` keeps both
results live and calls the first again after invoking the second.
`rolling` creates the next closure before using the previous one.
`pick_op` returns either an adder capturing one integer or a multiply-add
function capturing two. Both branches use the same dispatcher and can
write directly into the same buffer. `joined` assigns an `if` expression
to a local variable and returns that variable. Its two branches meet at
one return. `nested` chooses between three closures using nested `if`
expressions. The wrapper `preset` supplies a default bias to `configured`,
which calls `nested` with a different offset for positive inputs and merges
the results. `run_choice` keeps all three factory results live and
calls each once.

Run on x86-64 Linux after building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/factory.coil -o target/factory.ccoil
scripts/archive-object.sh target/factory.ccoil --closure combine,rolling,run_choice \
    x86_64 target/factory.o \
    --factory adder invoke_add i64,i64,i64 \
    --factory adjust invoke_add i64,i64,i64 \
    --factory pick_op invoke_pick i64,i64,i64 \
    --factory joined invoke_pick i64,i64,i64 \
    --factory nested invoke_pick i64,i64,i64 \
    --forward-factory preset configured --forward-factory configured nested
cc -DFACTORY_MAIN tests/factory.c target/factory.o -o target/factory
target/factory
```

The [C test](../tests/factory.c) checks buffer boundaries, prints the
three results for each input from −10 to 20 and checks 10,000 iterations.
For input 2 the results are 9, 7 and 16.

**Calling convention.** The generated factory takes its ordinary scalar
arguments followed by an eight-byte-aligned writable address in an I64
slot. It writes the environment there and returns the same address.
Allow eight bytes per capture plus eight bytes for the tag if multiple
targets share the dispatcher. Size the buffer for the largest possible
result. Here `adder` needs 16 bytes. `adjust`, `pick_op` and `joined` need
24 bytes each. `nested` needs 32 bytes for its tag and up to three captures.
Nested choices reuse the same buffer at every join.
Keep buffers distinct until their last use. Generated Coil
callers reserve these buffers automatically and reuse them across
iterations when safe. The dispatcher borrows the address only for the
duration of each invocation.

The factory must be defined in the same group and take scalar arguments.
A return can use a fresh captured lambda constructed in the same block
or a `phi.heapref` in the return block. Each incoming block must construct
a fresh closure or merge earlier choices with its own `phi.heapref`, then
jump directly to the next join. The adapter traces each input back to
its constructor and rejects cycles. All targets must agree on the
dispatcher and its signature.

**Forwarding through wrappers.** Use `--forward-factory WRAPPER CALLEE`
once per wrapper in the archive command. Give the final constructor its
usual `--factory` binding. The order of these options is arbitrary.
Each wrapper takes scalar arguments and forwards the caller's writable
address as the last argument to its declared callee. The wrapper returns
that same address. In the example, a C caller of `preset(n, out)` must
supply the 32 bytes required by `nested`. Neither wrapper allocates a
second closure buffer.

Every return path must forward a fresh result from the same named
callee. Wrappers can compute arguments or supply defaults. Cycles and
returning a borrowed parameter are unsupported. For an external destination,
[declare a factory import](#import-a-closure-factory-from-another-object).
The closure cannot outlive the caller's buffer. General managed returns
remain unsupported.

For raw sections, use `--factory LABEL,TARGET,WORDS[,TARGET,WORDS...] SYMBOL TYPES`.
After the factory entry label, give one pair per distinct target. Each
pair specifies the lambda entry label and capture count excluding the tag.
Library users can call
`coil::section::import_factories(section, names, options, functions, captures, factories)`.
For each target, pass `new Factory(label, target, words)` in the last vector and the
lambda's `CaptureBinding` in `captures`. The reader checks the binding
against the constructor and the returned value.

For raw sections, `--forward-factory LABEL CALLEE` takes two numeric
entry labels. Library users can call `coil::section::import_wrappers`
with the same arguments as `import_factories` followed by a vector of
`new FactoryWrapper(label, callee)` bindings. A wrapper inherits its
callee's capture layout and dispatcher.

### Import a closure factory from another object

Use `--import-factory @NAME SYMBOL FACTORY_TYPES WORDS DISPATCHER DISPATCH_TYPES`
to stop archive dependency selection at a factory or forwarding wrapper.
The provider exports the factory and the dispatcher that understands its
layout. The consumer can call the factory directly or forward its own
output buffer to it.

- `FACTORY_TYPES` starts with the I64 result, then the ordinary scalar
  arguments, then the I64 output address. The factory must write a fresh
  closure at that address and return the same address.
- `WORDS` counts **all** eight-byte words needed by the largest result,
  including the tag when targets share a dispatcher. This differs from
  the per-target capture counts in a local raw `--factory` declaration.
  The current range is 1 through 17.
- `DISPATCH_TYPES` starts with the result and the I64 environment address,
  followed by the arguments to the returned function.

**Trust boundary.** The adapter checks the declared signatures against
calls in the consumer. ELF linking cannot verify the provider's memory
writes. An undersized buffer can corrupt memory. Keep the declarations
in sync when changing a provider or regrouping targets. Always use the
dispatcher from the same provider build.

To split the [previous example](#return-a-closure-to-its-caller), use
the same `target/factory.ccoil` archive for both commands. The consumer
contains the two wrappers and the callers, including the loop in `rolling`.

```bash
scripts/archive-object.sh target/factory.ccoil --closure adder,adjust,pick_op,joined,nested \
    x86_64 target/factories.o \
    --factory adder invoke_add i64,i64,i64 --factory adjust invoke_add i64,i64,i64 \
    --factory pick_op invoke_pick i64,i64,i64 --factory joined invoke_pick i64,i64,i64 \
    --factory nested invoke_pick i64,i64,i64
scripts/archive-object.sh target/factory.ccoil --closure combine,rolling,run_choice \
    x86_64 target/uses.o \
    --forward-factory preset configured --forward-factory configured nested \
    --import-factory @adder adder i64,i64,i64 2 invoke_add i64,i64,i64 \
    --import-factory @adjust adjust i64,f64,bool,i64 3 invoke_add i64,i64,i64 \
    --import-factory @pick_op pick_op i64,bool,i64,i64,i64 3 invoke_pick i64,i64,i64 \
    --import-factory @joined joined i64,bool,i64,i64,i64 3 invoke_pick i64,i64,i64 \
    --import-factory @nested nested i64,i64,i64,i64,i64 4 invoke_pick i64,i64,i64
cc -DFACTORY_MAIN tests/factory.c target/uses.o target/factories.o -o target/split-factory
target/split-factory
```

Raw sections use the numeric entry label in place of `@NAME`. Library
users pass `new FactoryBindings(local, wrappers, imports)` as the last
argument of `coil::section::import_factory_group(section, names, options, functions, captures, contracts)`.
Each import is a `new FactoryImport(binding, capacity, dispatcher, signature)`.
Use a `Binding` with the complete factory signature and a `Prototype` for
the dispatcher. Declare each imported factory only once.

### Create a closure inside a loop

A branch or loop can create a borrowed closure. Armature reserves one
stack slot per construction site when no older handle reaches that site.
It rewrites the captures each time the site executes. The frame size
stays fixed as the iteration count grows.

The [example](../adapters/fixtures/iteration.coil) captures the current
index and adds it to a running total, skipping index 2. Build on x86-64
Linux after building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/iteration.coil -o target/iteration.ccoil
scripts/archive-object.sh target/iteration.ccoil --closure repeated \
    x86_64 target/iteration.o \
    --callback visit 0 invoke_i i64,i64,i64 \
    --capture-in repeated invoke_i i64,i64,i64
cc -DITERATION_MAIN tests/iteration.c target/iteration.o -o target/iteration
target/iteration
```

The [C test](../tests/iteration.c) prints the totals for −2 through 20
and checks that 10,000 iterations produce 49,994,998.

### Keep closures across iterations

The [overlapping example](../adapters/fixtures/carried.coil) constructs a
new closure before invoking one saved from a previous iteration. The
`carried` loop retains one previous closure and `lag` retains two. Both
start with a closure supplied by their caller.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/carried.coil -o target/carried.ccoil
scripts/archive-object.sh target/carried.ccoil --closure run_carried,run_lag \
    x86_64 target/carried.o \
    --callback consume 0 invoke_old i64,i64,i64 \
    --capture-in carried invoke_old i64,i64,i64 \
    --capture-in lag invoke_old i64,i64,i64 \
    --capture-in run_carried invoke_old i64,i64,i64 \
    --capture-in run_lag invoke_old i64,i64,i64
cc -DCARRIED_MAIN tests/carried.c target/carried.o -o target/carried
target/carried
```

The [test](../tests/carried.c) prints both totals for each input from
−2 through 20, then checks 10,000 iterations. With a seed of 7 and two
iterations, the totals are 7 and 14.

The adapter follows each handle through block arguments, including
merges and back edges. If up to *k* incoming arguments can hold older
handles from the same site, it reserves *k + 1* slots there and chooses
an unused one before writing the new captures. Duplicate handles and
merges can cause conservative overestimates. Each slot includes the tag
when sharing a dispatcher. The normal [stack frame limit](memory.md#local-stack-storage)
still applies. Callers must keep all borrowed environments alive through
the call. No closure may outlive the frame that owns its storage.

### Share one dispatcher across lambdas

Use `--capture-all-in FUNCTION DISPATCHER TYPES` when all captured
lambdas constructed by a function use the same callback signature. The
archive driver visits the function's MIR instructions in order and binds
each distinct captured target once. It rejects an empty set. Use repeated
`--capture` bindings for a subset or for different signatures. Both
drivers accept comma-separated numeric labels in `--capture`.

In [this example](../adapters/fixtures/two_captures.coil), `two` calls
`apply` twice. The first lambda captures an integer. The second captures
a double and a Boolean. Both take one integer and return one integer.
Build and run on x86-64 Linux after building the archive driver.

```bash
coil compile --root ../coil-stdlib/src --fold-calls off --auto-par off \
    adapters/fixtures/two_captures.coil -o target/two_captures.ccoil
scripts/archive-object.sh target/two_captures.ccoil --closure two \
    x86_64 target/two.o \
    --callback apply 0 invoke_two i64,i64,i64 \
    --capture-all-in two invoke_two i64,i64,i64
cc -DTWO_MAIN tests/two_captures.c target/two.o -o target/two
target/two
```

A shared dispatcher adds one eight-byte tag to each environment. It
checks the tag in binding order before reading any fields. Unknown tags
trap. A single-target dispatcher still uses just the capture slots.
Treat the environment pointer as opaque and pass it only to the matching
dispatcher. Tags are local to the compilation. Keep the constructors and
their generated dispatcher together when linking multiple objects.

### Forward callbacks across objects

Declare a borrowed parameter on a [typed import](#link-a-second-object-or-c-helper)
with `--callback`. Use the import's **linker symbol** as the function name
and give the parameter an I64 slot in the import signature. A scalar I64
declaration alone does not accept a handle. Use the same callback declarations
on the provider to check the definition, including wrappers that only
forward the handle. On such wrappers the declaration checks the inferred
dispatcher and cannot establish one by itself.

For example, split the preceding archive into two objects. The caller
contains `chain_word` and `relay_amount`. The provider contains the remaining
definitions, including the callback targets used by the C test. Run in Bash
after creating `target/callbacks.ccoil` above.

```sh
archive=target/callbacks.ccoil
contract=(--callback relay_word 1 apply_word i64,i64,i64
          --callback choose_amount 1 test_word bool,i64,i64
          --callback choose_amount 2 apply_amount f64,i64,f64,i64)
scripts/archive-object.sh "$archive" --closure chain_word,relay_amount x86_64 target/consumer.o \
    "${contract[@]}" --import @relay_word relay_word i64,i64,i64 \
    --import @choose_amount choose_amount f64,i64,i64,i64,f64
scripts/archive-object.sh "$archive" --closure bump,scale,positive,relay_word,choose_amount \
    x86_64 target/dispatch-provider.o "${contract[@]}" --callback compose_word 0 apply_word i64,i64,i64
cc -DDISPATCH_MAIN tests/dispatch.c target/consumer.o target/dispatch-provider.o -o target/split-dispatch
target/split-dispatch
```

With `import_configured`, add the `Binding` to `options.bindings` and
the corresponding `CallbackBinding` to `options.callbacks`. The reader
checks the position, handle width, dispatcher name and consistency of
prototypes within each import group. Each provider must borrow the handle
only for the duration of the call and must use the declared dispatcher.
The linker cannot verify these semantics across independently built objects.
Keep the declarations shared between builds. A provider with borrowed
parameters cannot double as a host shim or dispatcher in the same group.

### Bind scalar runtime operations

A driver can supply its own C entry points for scalar Coil `HostInvoke`
operations. Call `coil::section::import_linked(section, names, handler,
bindings, hosts, locations)`. It returns the same graphs and optional
site table as `import_bound`. Use `Vec::new()` for an empty list of
ordinary bindings or host bindings.

Each `coil::section::HostBinding` contains the host ID from the compiler
that produced the section, the linker symbol and an
`armature::ir::Prototype`. For example, wall-clock time in nanoseconds
uses `new HostBinding(121, "read_unix_nanos", new Prototype(Vec::new(), Width::I64))`
with a C provider declared as `int64_t read_unix_nanos(void)`. The driver
is responsible for supplying implementations with Coil's semantics,
including scheduler behavior, permissions and error handling. An operation
that needs runtime state can use a wrapper to retrieve it.

The fixture below uses the [clock program](../adapters/fixtures/clock_calls.coil)
and deterministic [test providers](../tests/section_calls.c). Run it
after `scripts/check-sections.sh`. The last provider takes milliseconds.
The unit result of this operation has an I64 zero word in the MIR.

```sh
target/test-section x86_64 read_elapsed,read_wall,delay_for target/clocks.cnmir \
    --host 121 test_wall i64 --host 122 test_mono i64 \
    --host 123 test_sleep i64,i64 > target/clock-calls.o
readelf -rW target/clock-calls.o
```

The adapter checks the scalar argument and result widths and treats each
call as observable even when its result is discarded. Host IDs and direct
call labels occupy separate namespaces. Unbound operations, duplicate host
IDs, high result words and nonzero layout flags are rejected. Numeric
intrinsics 261–266 and [FFI conversions](#convert-between-a-c-float-and-its-bits)
230–231 always use the built-in lowering. Only bind operations
with plain I64, F64 or Boolean values. Boxed objects, ownership transfers
and multiword returns require additional runtime integration.

### Compile raw memory operations

For the in-process host, [compile raw loads, stores and copies directly](direct-memory.md)
with `--typed --allow-memory`. This grants memory access to all source modules.

For a trusted module using `mem::raw`, explicitly enable memory access
both when compiling Coil source and when importing its MIR. For example,
after [building the archive driver](#compile-selected-functions-from-a-coil-archive)
run the following commands.

```sh
coil compile --allow-memory --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/raw.coil -o target/raw.ccoil
scripts/archive-object.sh target/raw.ccoil exchange32 riscv64 target/exchange.o --allow-memory
```

The example exports `int64_t exchange32(int64_t address, int64_t value)`.
It reads the old unsigned 32-bit value, writes the low 32 bits of
`value` and returns the old value. This sequence is **not atomic**.
The caller must supply valid, live, readable and writable storage.
Generated code has no pointer checks.

In the same fixture, `repeated_byte(p)` returns `load8(p) | load8(p)`.
With `--optimize`, the two reads share a value and the OR disappears.
To compare the result with the single read in `read_byte(p)`, run

```sh
scripts/archive-object.sh target/raw.ccoil read_byte,repeated_byte x86_64 \
    target/reads.o --allow-memory --optimize
objdump -d target/reads.o
```

Both functions read one unsigned byte and return it. The optimizer can
reuse ordinary memory reads across calculations. Calls and possibly
overlapping writes prevent reuse. Use dedicated host calls for volatile
accesses or synchronization.

The binary adapter supports `load8/16/32/64` and `store8/16/32/64`
(host IDs 270–277). Narrow loads zero-extend to I64. Stores truncate
and produce Coil's zero unit word. Accesses may be unaligned and use
little-endian byte order. The CLI uses native loads and stores for
ordinary memory on all x86-64 and AArch64 targets. RV64 uses byte operations
to avoid depending on misaligned hardware accesses.

For an embedding driver, use `coil::section::import_with_memory` with
the same arguments as `import_linked` followed by a `MemoryAccess` value.
Use `Disabled` for the default behavior, `Bytewise` for portable little-endian
accesses, or `Native` only when the target supports unaligned integer
accesses of all four widths. Only enable direct access for authorized
bodies. The section alone cannot establish source-module permissions.
Explicit host bindings for IDs 270–277 remain available in disabled mode
and conflict with direct lowering. Atomics and heap management operations
remain separate.

With `--allow-memory`, the adapter also inlines
[`mem::raw::copy(dst, src, count)`](memory.md#overlap-safe-copies)
(host 280). This operation accepts overlapping ranges, does nothing for
nonpositive counts and returns the zero unit word. The CLI chooses
`AlignedWords` for RV64 and `UnalignedWords` for all x86-64 and AArch64 targets.
The embedding API uses `AlignedWords` in `MemoryAccess::Bytewise` mode,
so any unaligned copy still works without unaligned hardware support.

To share a single implementation across callers, supply
`--host 280 shared_copy i64,i64,i64,i64`. This binding takes precedence
over inlining while other raw loads and stores still lower directly.
The provider must follow Coil's signed length and zero result conventions.
A C `memmove` needs a wrapper to implement these conventions.

### Link atomic word operations

For the in-process host, follow the [direct typed example](direct-memory.md#atomic-words).
The file driver uses explicit host bindings as shown below.

The [atomic helpers](memory.md#atomic-word-operations) implement
`mem::raw::cas64` (host 278) and `mem::raw::fetch_add64` (host 279).
They use the existing typed binding interface. The source module requires
Coil's memory permission. The adapter's `--allow-memory` option for
ordinary loads and stores alone does not bind atomic calls.

After [building the archive driver](#compile-selected-functions-from-a-coil-archive),
run this example on Linux x86-64. It builds the helpers, compiles three
Coil callers and runs a threaded C test.

```sh
coil compile --allow-memory --root ../coil-stdlib/src --auto-par off --fold-calls off \
    adapters/fixtures/atomic.coil -o target/atomic.ccoil
target/armature-emit x86_64 --atomic-runtime > target/atomic-runtime.o
scripts/archive-object.sh target/atomic.ccoil compare_word,increment_word,publish_word \
    x86_64 target/atomic-caller.o \
    --host 278 armature_cas64 i64,i64,i64,i64 \
    --host 279 armature_fetch_add64 i64,i64,i64
cc -O2 -pthread tests/atomics.c target/atomic-caller.o target/atomic-runtime.o -o target/atomic-example
target/atomic-example
```

To cross-compile, replace both occurrences of `x86_64` with `aarch64`,
`aarch64-macos`, `x86_64-macos` or `x86_64-windows`. On macOS or Windows,
copy the two objects to the destination and use the portable thread test.
On macOS, use Apple Clang.

```sh
clang++ -std=c++17 -O2 tests/platform_atomics.cpp target/atomic-caller.o target/atomic-runtime.o -o target/check-atomics
./target/check-atomics
```

On Windows, run these commands from an x64 Native Tools Command Prompt.
Using the compiler bundled with Visual Studio keeps its version compatible
with the installed C++ standard library. Pass the COFF files directly
to the linker so their `.o` suffix is accepted.

```bat
cl /std:c++17 /EHsc /O2 tests\platform_atomics.cpp /Fe:target\check-atomics.exe /link target\atomic-caller.o target\atomic-runtime.o
target\check-atomics.exe
```

For RV64 with the A
extension use `riscv64+a` for the runtime and `riscv64` for the caller.
Link with the target toolchain. Run `scripts/check-atomics.sh` after
`scripts/check-sections.sh` to compare helper bytes with Clang and run the
cross-target tests under QEMU. The concurrency tests run on the host.

### Report source locations for traps

Call `coil::section::import_located(section, names, handler)` to
distinguish failures across functions in one section. It returns
`Result<(Vec<Graph>, Vec<TrapSite>), string>`. Use
`typed::sites::TrapSite` for the table entry type. The handler keeps the
same [two-word calling convention](#integer-traps). Its second argument
now indexes the returned table, starting at zero. Keep the table with the
corresponding object. IDs are local to this import. If several objects
share a runtime, use separate handler wrappers to identify the table.

The file driver accepts `--sites` after the handler. For example, after
running the fixture scripts above, generate an object and its table.

```sh
target/test-section x86_64 sum,divide,power,series,left_shift target/sites.cnmir report --sites \
    > target/checked.o 2> target/checked.sites
```

On success each line of standard error contains seven space-separated
integers in this order.

| Field | Meaning |
| --- | --- |
| Site | Index passed to the handler |
| `body` | Zero-based index in `names` |
| `value` | Original MIR destination number within that body |
| `file` | Index in Coil's source file table, or 4294967295 when unknown |
| `start_byte`, `end_byte` | Start and exclusive end in the original file |
| `scope` | Zero for the function itself, otherwise one plus the inline scope table index |

Check `site.known()` before using the byte range. When debug information
is absent, use the body and value for diagnostics. Keep Coil's file and
inline scope tables to resolve the indices. The adapter prefers the
operation's location and falls back to the value's location. It keeps
one entry per guarded expression, including a single entry for all
checks generated from one exponentiation. The default imports skip
the location tables and continue to pass the MIR value number.

## Catch a Coil panic in a native host

A Coil export can return zero both on success and after catching a panic.
Include the program’s generated C header before
[`coil_panic.hpp`](../adapters/coil_panic.hpp) in a Linux C++17 host.
For example, bind the address below to a JIT import or call it inside an
`extern "C"` wrapper with the symbol your object imports.

```cpp
auto checked_read = armature::coil::checked<panic_read>;
```

1. Use `ARM_CLEANUP_HEADER` and flags 2 or 3. Prepend a plain `ARM_I64`
   runtime pointer to the original import arguments. Pass the live runtime
   already attached to this thread. The wrapper does no attachment.
2. Supply a nonthrowing release hook that can release handles while a panic
   is pending. The wrapper checks `coil_runtime_panicked` before and after
   the export, including void calls. A pending panic prevents another call.
3. Catch `armature::coil::runtime_panic` around the generated entry point
   in native code, before returning to Coil. Inspect the runtime through
   `error.runtime`. Only call `coil_runtime_clear_panic(error.runtime)` once
   cleanup is complete and you intend to resume. Writes are not rolled back.
   Handle nonpanic ABI errors separately. A null runtime throws
   `std::invalid_argument`.

See the [shared host](../tests/jit_panic.cpp) and [Coil exports](../testing/panic_values.coil).
Run `scripts/check-jit-panic.sh` for JIT bindings or build the shared library
with `scripts/build-library.sh` and run `scripts/check-aot-panic.sh` for objects.

## Integration and testing

With `adapters` and `interface` on the module search path, call
`coil::mir::import_mir(dump, name)` to obtain a `Result<Graph, string>`.
Use `coil::mir::import_with_handler(dump, name, "report")` for the
named handler variant. Choose a different symbol from the function being
imported. A graph with a handler call requires relocation support.
Pass a successful graph through your own transforms or to any graph
backend. The dump is a diagnostic text format that can change between
toolkits. This path is intended for small functions and compatibility
testing. For compiler integration, use the versioned binary reader above.

Run `scripts/check-adapter.sh` to compare the native Armature objects with
Coil's native and WebAssembly engines, including boundary results and
panic messages.
