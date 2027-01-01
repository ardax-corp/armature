# WebAssembly target

Armature emits a complete WebAssembly binary directly from typed
[functions](typed.md) and [graphs](blocks.md). Select
`open_target("wasm32", false)` or `TargetRegistry::new().open("wasm32", false)`
for the standard `Emitter`. For a driver that only needs WebAssembly,
use `armature::wasm::Module::new()` as in [the example](../examples/wasm.coil).
Both paths verify input before committing a definition. Run any desired
IR passes before emission.

## Try it

Run from the Armature checkout with Coil and Node on PATH.

```sh
coil --root src --root ../coil-stdlib/src examples/wasm.coil > divide.wasm
node -e 'const bytes = require("fs").readFileSync("divide.wasm");
const instance = new WebAssembly.Instance(new WebAssembly.Module(bytes));
console.log(instance.exports.divide(84n, 2n))'
```

The example prints `42n`. The output needs no assembler, linker, WASI
runtime or JavaScript glue. Run `scripts/check-wasm.sh` to validate and
execute a larger [fixture](../testing/wasm.coil) against independent
[Node assertions](../tests/wasm.mjs).

## Host contract

- Every definition is exported by name. Direct calls can resolve forward
  or recursively. A called but undefined name imports a function from
  `env` with that name. Declarations alone create no imports. Inspect
  `WebAssembly.Module.imports(module)` before instantiation and supply
  only the host functions the program should have.
- I32 and Bool use i32. Bool parameters and call results normalize any
  nonzero input to one. I64 uses i64 (JavaScript BigInt). F32 and F64
  use f32 and f64. Void has no Wasm result. A void call produces the
  usual internal I64 zero. Floating-point operations use WebAssembly
  rounding and NaN rules. Saturating conversions require the standard
  non-trapping float-to-int instructions.
- `Node::Address` resolves a function defined in this module. Its I64
  pointer is the definition ID plus one. Zero is null. `Call` and
  `Indirect` check the table index and Wasm signature at runtime.
  Bool and I32 share a physical signature. Table indices are local
  to an instance and cannot refer to native host addresses.
- Modules using loads, stores or slots export `memory`. Reserve that
  name in these modules. Pointers are I64 byte offsets. Effective
  addresses must fit wasm32 and the entire access must fit memory.
  Memory starts at one 64 KiB page and the host can grow it.
- With stack slots, memory starts at 17 pages. Page zero remains
  available to the client. Pages 1 through 16 hold a downward-growing
  stack with 16-byte aligned slots. Frames larger than 1 MiB fail
  emission and runtime stack exhaustion traps. The reserved pages are
  visible to code with memory access. A trap or throwing import can
  bypass the normal return that restores the stack pointer. Discard
  the instance after such a failure.

## Coverage and limits

The scalar path handles all I32 and I64 binary operations, including
high products and Armature's total division, scalar unary operations,
float arithmetic and comparisons, scalar conversions and bitcasts,
selects, full and narrow memory operations with displacements, and
aligned and ordinary stack slots. A loop with a branch table dispatches
graph blocks. Edge operands are read before any destination is written.
A bare trap emits `unreachable`. To report its reason and site, call
a host function before the trap.

The target currently excludes I128, record and SIMD values, variadic
calls, data symbols, logged calls and traps, native unwind and debug
metadata, and relocatable objects. It uses one local per IR value,
so very large functions may reach a host's local or nesting limits.
The native `TargetSpec`, object writers, C handoff and archive driver
retain their existing platform choices. A frontend migrating to this
target must supply scalar IR and a host contract for runtime services.
