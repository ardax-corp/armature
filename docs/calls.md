# Calling C through a function pointer

Use `Node::Call(pointer, arguments, result)` in a typed function or
block. The first operand is the local ID holding a function pointer.
The second is a vector of argument IDs in C declaration order.
The last is the return width. The node produces the returned integer.

The following program compiles the equivalent of
`uint64_t apply(uint64_t (*fn)(uint64_t), uint64_t x) { return fn(x) + x; }`.
It keeps the object in memory. Pass the pointer at run time to keep the
generated object independent of the address space of the compiler.

```coil
use armature::Target;
use armature::ir::{Node, Function, Width, Binary};
use armature::elf::typed_object;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let response = f.push(Node::Call(0, [1], w));
    let out = f.push(Node::Apply(Binary::Add, response, 1));
    f.output = out;
    let object = typed_object(Target::SystemV64, "apply", f)?;
}
```

## ABI contract

- The pointer is an I64 value. Pass a valid executable function address
  for the selected target. The verifier checks the IDs and pointer width.
  It cannot check the C declaration behind an address.
- Match I32 arguments and results with `uint32_t` or `int32_t`, I64 with
  `uint64_t`, `int64_t` or native pointers. For no arguments use
  `Vec::new()`. Use explicit [integer conversions](typed.md) when needed.
- The built-in targets support up to 256 outgoing integer arguments.
  System V x86-64 uses six argument registers and AAPCS64 uses eight.
  Further outgoing arguments occupy successive eight-byte stack slots.
  Incoming arguments to generated functions are still register-only.
- Use fixed signatures with one integer or pointer result. Variadic
  functions, void results, floating-point arguments, aggregates and
  unwinding across the call are unsupported. A discarded result still
  needs the correct result width.
- Each call temporarily reserves space for stack arguments, saved
  registers and alignment. The backend preserves values used after the
  call and restores the stack pointer. The AArch64 emitter also saves the
  caller's link register. This storage is separate from the block spill
  frame.

## Try a round trip

The [callback example](../examples/callback.coil) calls a ten-argument C
function three times, once for its side effects alone. The native harness
implements the C side. Run from the checkout with the toolkit on PATH.

```sh
scripts/test.sh
```

With Unicorn installed, `scripts/test.sh --cross` also runs the generated
callers on both emulated architectures. The test double checks the argument
registers, stack arguments and alignment, then overwrites volatile registers
before returning. To inspect just the generated object, run

```sh
coil --root ../coil-stdlib/src examples/callback.coil -- x86_64 > callback.o
objdump -d callback.o
```

## Pass and target authors

A call may read or write memory even if its result is dead. Preserve it,
its pointer and every argument in source order. The built-in load forwarding
pass forgets all known memory values at a call. Like a store, an unused
call result has its own node ID as its last use. The variable-length
arguments and pointer must be visited explicitly when walking dependencies.
An unsupported backend can return `Error::Unsupported`.

These calls use runtime pointers. Calling an external symbol by name
requires relocation support. The experimental Coil MIR adapter still
rejects calls.
