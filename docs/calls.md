# Calling C

## Calling by name

Use `Node::Direct(name, arguments, result)` when the linker knows the
callee. This example emits a wrapper for a C function declared as
`uint64_t transform_word(uint64_t)`. Link the resulting object with
the object or library providing that function.

```coil
use armature::ir::{Node, Function, Width};
use armature::Target;
use armature::elf::typed_object;

fn main() {
    let w = Width::I64;
    let f = Function::new([w], w);
    f.output = f.push(Node::Direct("transform_word", [0], w));
    let object = typed_object(Target::SystemV64, "wrapper", f)?;
}
```

The same operation works in graph blocks. A name must be nonempty and
contain no NUL bytes. Supply argument IDs in declaration order. For ELF and [Windows x64 COFF](modules.md#windows-x64), use the exact
linker symbol name. For [Mach-O](modules.md#macos-x86-64), use the C name
before the platform adds its leading underscore. [Module signature checks](modules.md#checking-call-signatures)
ensure typed calls and definitions agree within one object. Declare external
prototypes with `Module.declare` to check the first use too. You still need
to match the linked C implementation.

## Variadic C calls

Use a variadic call whenever the C declaration ends in `...`, even when
the call supplies no extra arguments. For example, this wrapper calls
`snprintf(dst, capacity, format, n, x)`. Its caller supplies a format
such as `"%d %.2f"` that matches the promoted arguments.

```coil
use armature::ir::{Function, Node, Prototype, Width};
use armature::elf::Module;
use armature::Target;

fn main() {
    let w = Width::I64;
    let i = Width::I32;
    let m = Module::new(Target::SystemV64);
    let _ = m.declare_variadic("snprintf", [w, w, w], i)?;
    let f = Function::new([w, w, w, i, Width::F64], i);
    let sig = new Prototype(f.params, i);
    f.output = f.push(sig.variadic_direct("snprintf", [0, 1, 2, 3, 4], 3));
    let _ = m.function("format_pair", f)?;
    let object = m.finish();
}
```

The prototype lists **all** actual parameter types. The last argument
to `variadic_direct` counts the fixed parameters. To call a function
pointer use `sig.variadic_indirect(pointer_id, args, fixed)`, where
`pointer_id` names an I64 value. Both helpers build `Node::Variadic`.
For a [callback with a source location](#record-callback-locations),
use `sig.variadic_indirect_at(pointer_id, args, fixed, key, log)`.
The raw fields are pointer ID, symbol, argument IDs, prototype and fixed
count. A named call uses pointer ID `-1`. A pointer call uses an empty symbol.

Apply C's default promotions before building the tail. Use
`Node::Convert(Conversion::Promote, id)` for F32 to F64 and
`Conversion::BoolToI32` for Bool to I32. Sign- or zero-extend narrow
integers to I32 as appropriate. The tail accepts I32, I64 and F64.
Fixed parameters and results also accept F32 and Bool. A result can
be Void. Aggregate, vector and I128 arguments and results, and defining
a variadic callee with `va_arg`, are outside this interface.

ELF, Mach-O, COFF and flat image modules can optionally check the fixed
prefix up front with `declare_variadic`. Otherwise the first named call
establishes it. Calls may vary the tail but must agree on the prefix,
result and whether the function is variadic. Use `Body.variadic(name)`
to interpret a cached body's declaration, which stores only the prefix.
The verifier cannot check a format string or the linked implementation.

| Target | Caller behaviour |
| --- | --- |
| System V x86-64, including macOS | Set AL to the number of FP argument registers used, including fixed arguments. |
| Windows x64 | Copy FP arguments in the first four positions into the matching integer registers too. |
| Linux AArch64 | Continue ordinary scalar placement. |
| Apple Silicon | Place unnamed arguments in eight-byte stack slots after the aligned fixed stack area. |
| RV64 LP64D | Pass unnamed doubles as raw bits through the integer argument bank and then the stack. |

Target authors select a `Variadic` rule on `Convention`. Use
`Variadic::Unsupported` to reject these calls. The SysV rule takes a
callback to emit the vector count after all argument moves.
See [the executable fixture](../testing/variadic.coil) and run
`scripts/check-variadic.sh --cross` for Linux cross-target checks.

## Returning a record from a call

To forward a two-field result unchanged, set `Function.output` or
`Exit::Return` to the call ID. Use the same result width, including
field order, in both signatures. This works with named and indirect
calls. For example, a wrapper around a function returning two floats
can use `Width::F32Pair` in both places without extracting the fields.

When the call is the last instruction in its block, the emitter can
leave a register result where the caller expects it. The call still
executes, has a source location when supplied, and returns through
the wrapper's normal epilogue. A later call can overwrite those
registers, so Armature saves a result that must survive one.
On Windows x64, 16-byte results still use a private buffer to keep
the callee's writes separate from the caller's destination.

## Calling and defining void functions

Use `Width::Void` as the result in a function, graph, declaration or
call prototype for a C function that returns nothing. This example
defines `void save_word(uint64_t *p, uint64_t value)` and calls it from
`uint64_t save_and_report(uint64_t *p, uint64_t value)`.

```coil
use armature::ir::{Node, Function, Width};
use armature::elf::Module;
use armature::Target;

fn main() {
    let m = Module::new(Target::SystemV64);
    let w = Width::I64;
    let save = Function::new([w, w], Width::Void);
    save.output = save.push(Node::Store(0, 1));
    let _ = m.function("save_word", save)?;

    let caller = Function::new([w, w], w);
    caller.output = caller.push(Node::Direct("save_word", [0, 1], Width::Void));
    let _ = m.function("save_and_report", caller)?;
    let bytes = m.finish();
}
```

A void definition still needs a valid I64 ID in `Function.output` or
`Exit::Return(id)`. Use an existing I64 value such as the store above,
or push `Node::Const(Width::I64, 0)`. The ABI ignores that value.

Every call has an ID in the IR. A void call's ID denotes I64 zero,
so `save_and_report` always returns zero. Ignoring the ID keeps the
call and its side effects. No return register is read. Declare the
exact result type when linking because a void signature is distinct
from an I64 signature. Void cannot be a parameter, constant or load type.
See [the full example](../examples/void.coil) for function pointers.

## Calling through a function pointer

Use `Node::Indirect(pointer, arguments, prototype)` when the callback type
is known. The pointer is an I64 value ID. Supply argument IDs in C
declaration order. Create a reusable `armature::ir::Prototype` with the
parameter widths and one result width. The call produces that result type.

The following program compiles the equivalent of
`uint64_t apply(uint64_t (*fn)(uint64_t), uint64_t x) { return fn(x) + x; }`.
It keeps the object in memory. Pass the pointer at run time to keep the
generated object independent of the address space of the compiler.

```coil
use armature::Target;
use armature::ir::{Node, Function, Width, Binary, Prototype};
use armature::elf::typed_object;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let callback = new Prototype([w], w);
    let response = f.push(Node::Indirect(0, [1], callback));
    let out = f.push(Node::Apply(Binary::Add, response, 1));
    f.output = out;
    let object = typed_object(Target::SystemV64, "apply", f)?;
}
```

Verification checks the argument count and each argument's type, even
when two types share a calling convention such as Bool and I32. A call
with the wrong count returns `Error::CallArity(id, expected, actual)`.
A type mismatch returns `Error::CallWidth(id, index, expected, actual)`
with a zero-based argument index. The prototype travels with the call
through SSA localization and optimization. Treat it as immutable after use.

For a callback without parameters, pass `Vec::new()` for both the argument
IDs and the prototype's parameter list. If the frontend already checked
the signature, `Node::Call(pointer, arguments, result)` still infers the
parameter types from the supplied values. Both forms use the same machine
code paths. A prototype describes one call site. The caller must ensure
the runtime pointer actually refers to a compatible function.

To show a callback’s signature and address in GDB, add a
[function pointer type](modules.md#inspect-function-pointers) to
your DWARF type table.

To end a function with a call instead of returning to it, use a
[tail call](blocks.md#tail-calls) in a graph.

### Record callback locations

For a callback with a source position, use
`Node::IndirectAt(pointer, arguments, prototype, key, log)`. It has
the same signature checks, side effects and machine code as
`Node::Indirect`. The integer key identifies this occurrence in your
frontend. Create one fresh `armature::CallLog` per function emission.
After successful generation, each pair in `log.sites` holds the key
and the function-relative byte offset of the call instruction, in final
code order. Use this offset for a [source line](modules.md#linux-source-maps).
A call removed with an unreachable block has no entry.

```coil
use armature::CallLog;
use armature::dwarf::Line;
use armature::ir::{Function, Node, Prototype, Width, generate};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, w], w);
    let log = new CallLog(Vec::new());
    let sig = new Prototype([w], w);
    f.output = f.push(Node::IndirectAt(0, [1], sig, 42, log));
    let bytes = generate(new SystemV(), f)?;
    for site in log.sites {
        let (key, offset) = site;
        let _ = new Line(0, offset, "sample.coil", key, 1);
    }
}
```

For a variadic callback such as `int64_t report(int tag, ...)`, give
the prototype the complete promoted argument list. This example passes
one unnamed double and records the call at source key 42.

```coil
use armature::CallLog;
use armature::ir::{Function, Prototype, Width, generate};
use armature::x64::SystemV;

fn main() {
    let w = Width::I64;
    let f = Function::new([w, Width::I32, Width::F64], w);
    let log = new CallLog(Vec::new());
    let sig = new Prototype([Width::I32, Width::F64], w);
    f.output = f.push(sig.variadic_indirect_at(0, [1, 2], 1, 42, log));
    let bytes = generate(new SystemV(), f)?;
    let (key, pc) = log.sites[0];
    if key != 42 || pc >= bytes.len() {
        panic "missing callback position";
    }
}
```

The helper builds `Node::VariadicAt(pointer, args, prototype, fixed, key, log)`.
Use a nonnegative pointer ID. The same promotion rules and ABI placement
apply with or without a log. Compiling into a reusable body stores the
locations in `body.indirect_sites()` and leaves the supplied log intact.
Different keys produce distinct cache entries.

For a [vector callback](vectors.md#calling-a-c-function-pointer-with-vectors),
use `CallPlan.invoke_at` to select the target ABI. When building physical
SIMD operands yourself, use `Node::PackedCallAt(pointer, args, key, log)`.
The key follows the same rules as for scalar calls. The
[packed cleanup example](../examples/packed_cleanup.coil) uses a source
line as the key and emits a DWARF row at the callback instruction.

Include all three located variants in exhaustive matches over `Node`. Custom
emitters can call `code.mark_call(log, key)` immediately before emitting
the actual call. `code.artifact()` publishes pending positions once.
If a branch needs another layout attempt, discard the first buffer
before publishing. Use `Code::reserve(capacity)` to initialize buffers.

## Mixed scalar calls

Both `Function` and [graph](blocks.md) bodies can mix F32, F64, I32, I64, I128 and Bool in
both named and indirect calls. Match F32 with C `float` and F64 with
`double`.

This wrapper takes a pointer to a C function declared as
`double evaluate(float x, uint64_t scale)` and adds a bias to its result.
Armature preserves the bias across the call even if it occupies a register
the callee can overwrite.

```coil
use armature::ir::{FloatOp, Function, Node, Width, Prototype};
use armature::Target;
use armature::elf::typed_object;

fn main() {
    let d = Width::F64;
    let f = Function::new([Width::I64, Width::F32, Width::I64, d], d);
    let evaluate = new Prototype([Width::F32, Width::I64], d);
    let response = f.push(Node::Indirect(0, [1, 2], evaluate));
    f.output = f.push(Node::Float(FloatOp::Add, response, 3));
    let object = typed_object(Target::SystemV64, "biased", f)?;
}
```

Declare the wrapper in C as
`double biased(double (*fn)(float, uint64_t), float x, uint64_t scale, double bias)`.
For a named call, use `Node::Direct("evaluate", [1, 2], d)` instead.
Remove the pointer parameter and renumber all value IDs if callers no
longer need to pass it. Use an object or `generate_artifact` for named
calls. The raw byte API reports `Error::UnresolvedRelocations`.

The [complete example](../examples/floating.coil) calls a function
pointer with 20 mixed arguments, calls a C symbol twice and calls
another function in the same object. See [the C declarations](../tests/floating.c)
and [build instructions](floating.md#generate-a-function).

For a C struct pointer, pass an I64 address and use the
[layout API](memory.md#c-structs-and-arrays) to read or update fields.

## Vector arguments and results

On every target, the six 16-byte vector widths work in the same signatures
as the scalar types above, including stack arguments, callbacks and result
buffers. See [Vectors in ordinary signatures](vectors.md#vectors-in-ordinary-signatures)
for an example, the register rules of each ABI and the unsupported cases.

## 128-bit integer arguments

Use one [`Width::I128`](typed.md#128-bit-integers) per C `__int128`
or `unsigned __int128` parameter or result. Use the same width in
function definitions, block parameters, named calls and callback
prototypes. Pass one value ID for each argument in declaration order.
Armature inserts any padding and assigns both halves automatically.

This example builds the C function
`unsigned __int128 relay(unsigned __int128 (*fn)(unsigned __int128), unsigned __int128 x)`.
It calls the supplied function with `x + 1` and returns its result.

```coil
use armature::ir::{Binary, Function, Node, Prototype, Width, generate};
use armature::a64::Aapcs;

fn main() {
    let q = Width::I128;
    let f = Function::new([Width::I64, q], q);
    let one = f.push(Node::Const(q, 1));
    let next = f.push(Node::Apply(Binary::Add, 1, one));
    f.output = f.push(Node::Indirect(0, [next], new Prototype([q], q)));
    let code = generate(new Aapcs(), f)?;
}
```

| Target | Argument registers | Only one register left | Result, low then high |
| --- | --- | --- | --- |
| x86-64 System V | Two consecutive integer registers | Both halves on the stack. A later scalar may use R9. | RAX, RDX |
| [Apple arm64](modules.md#apple-silicon) | Two consecutive integer registers, including odd starts | Skip X7 and put both halves on the stack. | X0, X1 |
| Linux AArch64 AAPCS64 | Even-numbered register followed by the next register | Skip X7 and put both halves on the stack. | X0, X1 |
| RV64 LP64D | Two consecutive integer registers | Low half in a7, high half in the next stack slot. | a0, a1 |

A value entirely on the stack starts at a 16-byte boundary. The low
word comes first. On RV64, floats beyond the eighth can consume integer
registers before the wide argument. On AArch64 a dedicated indirect
result pointer in X8 leaves X0 available.

The System V rule for R9 matches GCC 14 and Clang 22 in our tests.
Older Clang versions can place the following scalar on the stack too.
When linking across compiler versions, check this signature or pass the
wide integer by pointer. A struct containing two I64 fields follows
[separate placement rules](#two-word-integer-arguments). The manual
`WordPlan` aggregate API does not accept I128 slots. See the [linked
examples](../examples/records.coil) and [C tests](../tests/records.c).

## Small structs by value

On the three built-in little-endian Linux targets, an integer-only C struct
of at most eight bytes including padding occupies one integer slot. Use
`armature::records::WordRecord` to validate the [layout](memory.md#c-structs-and-arrays).
Represent that slot with one I64 parameter, argument or result in Armature.
Keep the actual struct type in the C prototype.

For example, this function swaps the members of a C pair.

```c
struct pair { unsigned first, second; };
extern struct pair swap_pair(struct pair value);
```

```coil
use armature::layout::Layout;
use armature::records::{WordRecord, extract, pack};
use armature::ir::{Function, Width};

fn main() {
    let member = Layout::scalar(Width::I32);
    let pair = WordRecord::new(Layout::record([member, member])?)?;
    let f = Function::new([Width::I64], Width::I64);
    let x = extract(f, pair, 0, 0)?;
    let y = extract(f, pair, 0, 1)?;
    f.output = pack(f, pair, [y, x])?;
}
```

Use the same helpers with a `Block` or `ssa::Builder`. They append ordinary
scalar instructions, so later passes can optimize the shifts, masks and
conversions. No temporary buffer is required. Reuse the plan across
functions with the same struct type.

- `record.count()` counts scalar fields, visiting nested structs in declaration
  order and fixed arrays in index order. `record.field(i)?` gives the bit
  position (`shift`), significant bit count (`bits`), IR `width` and `extension`.
- `extract(builder, record, word, i)?` returns the value ID of zero-based
  field i. Byte and halfword integers extend to I32 with the specified
  signedness. Bool uses one bit. I32 and I64 retain their raw bits.
- `pack(builder, record, values)?` takes one value ID per scalar field in
  that order. Use I32 for byte and halfword values. Only their low 8 or
  16 bits are stored. Padding and unused high bits are zeroed. Incoming
  padding from C is unspecified, so compare fields individually.
- For an outgoing call, pass the packed ID in the argument vector and
  use I64 for the slot in any prototype or declaration. Extract fields
  from an I64 call result in the same way. The module checker sees a
  single I64 and cannot distinguish two different struct layouts. Keep
  your C declarations and layouts in sync.

`WordRecord::new` rejects a non-struct root, layouts over eight bytes
and floating-point members. Larger arguments have separate plans. Packed structs, bit-fields, unions and over-aligned structs
are unsupported. The [complete example](../examples/records.coil)
passes a struct as the ninth argument and calls a [C function](../tests/records.c)
that returns another struct by value.

### Planning fixed pairs as single values

Call `armature::pair_args::plan_pairs(abi, params)?` with a
`PlatformAbi` and the logical parameter widths. Use ordinary scalar
widths and any combination of `I64Pair`, `F64Pair`, `I64F64`, `F64I64`,
`F32Pair`, `I32F32` and `F32I32`. A scalar-only signature returns `None`. For a returned
`PairPlan`, use `plan.slots` for the physical parameter list and
`plan.incoming(block)` at the start of the entry block to get logical
IDs. Use `plan.outgoing(block, values)?` to append any required
conversions or copies and obtain IDs for a named or indirect call.
Each pair occupies one ID in `values`. For two 64-bit fields use
`Node::Words` and `Node::Word`. For two floats use `records::pair_result`
and `records::result_fields`. For an integer and a float use
`records::mixed_result` and `records::mixed_fields` with the matching
`MixedOrder`. These last two helpers always take or return the integer
ID first, even for `F32I32`. The caller must pass values in
the declared types and order.

If the function or call returns through a
[result buffer](#indirect-struct-results), use
`plan_signature(abi, params, result)?` with the same I64 buffer as
parameter zero. AAPCS64 and Apple Arm64 pass the buffer in X8, outside
the argument registers. `plan_pairs` counts it as an ordinary integer
and can then move a later pair to the stack. Other results do not change
the plan, and the two functions agree on the remaining ABIs.

[Vector widths](vectors.md#vectors-in-ordinary-signatures) are ordinary
scalar entries in both plans. I128 is not accepted beside a pair.

### Two-word integer arguments

Use `Argument::TwoWords` for naturally aligned integer-only C structs
of **9 through 16 bytes**, including padding. Plan the complete signature
once for the selected target. A later scalar may reuse a register that
the struct could not use.

For example, this wrapper takes five `uint64_t` arguments, a
`struct words { uint64_t x, y; }` and a `uint32_t`. It swaps the two
fields and calls `consume` with the same signature, returning a
`uint64_t`. Compile the function in a [module](modules.md).

```coil
use armature::builtins::{Native, word_plan};
use armature::ir::{Function, Node, Width};
use armature::word_args::Argument;

fn main() {
    let w = Argument::Scalar(Width::I64);
    let tail = Argument::Scalar(Width::I32);
    let plan = word_plan(Native::SystemV64, [w, w, w, w, w, Argument::TwoWords, tail])?;
    let f = Function::new(plan.slots(), Width::I64);
    let ids = plan.parameters();
    let x = ids[5];
    ids[5] = ids[6];
    ids[6] = x;
    let args = plan.arguments(f, ids)?;
    f.output = f.push(Node::Direct("consume", args, Width::I64));
}
```

- List scalar arguments in declaration order with `Argument::Scalar(w)`.
  Use I64 for pointers and already packed single-word integer records.
  The planner also accepts [larger struct arguments](#large-struct-arguments).
- Use `plan.slots()` for the function parameters, declarations and
  callback prototypes. `plan.parameters()` returns the incoming IDs in
  source order with two adjacent entries per two-word struct, low address first.
  The vectors are independent copies. For the example on System V the
  last three IDs are 6, 7 and 5.
- For calls, build a vector of IDs in the same flattened source order.
  `plan.arguments(builder, ids)?` returns the physical argument list,
  inserting a zero for any skipped register. It checks the ID count
  before emitting instructions. The builder can be a function, block
  or SSA builder. The limit of 256 slots includes skipped registers.
- For nested fields or padding, build `WideRecord::new(layout)?`. Its
  `first` and `second` members are independent `WordRecord` plans.
  Use `extract` and `pack` as above on each word, restarting field
  indices at zero for the second word. The first word covers offsets
  0–7, the second starts at offset 8. Natural fields never straddle
  this boundary. Packing clears unused bits, including tail padding.

| Target with one integer register left | Placement |
| --- | --- |
| System V | Both words on the stack. A later integer scalar can use the register. |
| AAPCS64 | Both words on the stack. Later integers also use the stack. |
| LP64D | First word in the register and second on the stack. |

The [linked example](../examples/records.coil) exchanges two structs
separated by a double.

### Two-word integer results

For naturally aligned integer-only C structs of 9 through 16 bytes,
use `Width::I64Pair` as the result on definitions, declarations, named
calls and callback prototypes. The following wrapper calls a factory
and swaps the two fields of its result.

```c
struct words { uint64_t x, y; };
typedef struct words (*factory)(uint64_t, uint64_t);
extern struct words swapped(factory make, uint64_t a, uint64_t b);
```

```coil
use armature::ir::{Function, Node, Prototype, Width};
use armature::x64::SystemV;
use armature::ir::generate;

fn main() {
    let w = Width::I64;
    let pair = Width::I64Pair;
    let f = Function::new([w, w, w], pair);
    let proto = new Prototype([w, w], pair);
    let value = f.push(Node::Indirect(0, [1, 2], proto));
    let first = f.push(Node::Word(value, 0));
    let second = f.push(Node::Word(value, 1));
    f.output = f.push(Node::Words(second, first));
    let code = generate(new SystemV(), f)?;
}
```

`Node::Words(low, high)` takes two I64 IDs in increasing memory address
order. `Node::Word(value, index)` extracts one I64 using literal index 0
or 1. The pair can cross internal graph edges, survive other calls or
be returned directly. To pass it to another function, extract both
words and use the [argument plan](#two-word-integer-arguments).

| Target | First word | Second word |
| --- | --- | --- |
| System V x86-64 | RAX | RDX |
| AAPCS64 | X0 | X1 |
| LP64D | A0 | A1 |

For a shorter struct, use the actual `WideRecord` layout and extract
only declared fields. Unused bits in the second register can be
arbitrary. Use `pack` on each word to clear padding before constructing
a new result. The carrier itself occupies 16 bytes. Access the actual
fields through their layout to avoid reading past a shorter object.
Single-node constants, loads and stores reject `I64Pair`.

## Large struct arguments

For naturally aligned records larger than 16 bytes, use
`builtins::large_argument(target, layout)?` with the complete C
[layout](memory.md#c-structs-and-arrays). Use the same target for
planning and emission. The planner recognizes homogeneous aggregates
of three or four doubles, including nested records and arrays.

| Target | How the caller passes the value | Where the callee finds it |
| --- | --- | --- |
| System V | Inline stack words, low address first | Consecutive I64 parameter IDs |
| AAPCS64, three or four doubles only | Consecutive floating registers if all fields fit, otherwise the entire record on the stack | Consecutive F64 parameter IDs |
| AAPCS64, other large records | Pointer to a private copy | One I64 address parameter |
| LP64D | Pointer to a private copy | One I64 address parameter |

When an AAPCS64 double aggregate spills to the stack, later floating
arguments also use the stack. For example, after five double parameters,
a three-double record occupies D5 through D7. A four-double record in
that position goes on the stack and D5 through D7 remain unused.
The planner includes any unused registers in `slots()` and supplies
their placeholders in `arguments()`. Always use `parameters()` to
find the first field. See [relay_doubles](../examples/records.coil)
for a complete example that modifies and forwards a copy.

For example, this builds the body of
`uint64_t last(struct triple value)` where
`struct triple { uint64_t words[3]; }`. It reads only the third word.

```coil
use armature::builtins::{Native, large_argument, word_plan};
use armature::ir::{Function, Width, generate};
use armature::x64::SystemV;
use armature::layout::{Layout, LayoutError};
use armature::large_args::LargeArgument;
use armature::word_args::PlanError;

fn last(Native target, LargeArgument record) -> Result<Function, PlanError> {
    let plan = word_plan(target, [record.argument()])?;
    let f = Function::new(plan.slots(), Width::I64);
    f.output = record.word(f, plan.parameters()[0], 2)?;
    return Ok(f);
}

fn triple(Native target) -> Result<LargeArgument, LayoutError> {
    let member = Layout::scalar(Width::I64);
    let layout = Layout::record([member.array(3)?])?;
    return large_argument(target, layout);
}

fn main() {
    let target = Native::SystemV64;
    let record = match triple(target) {
        Ok(value) => value,
        Err(_) => {
            raise "invalid triple layout";
        },
    };
    let body = match last(target, record) {
        Ok(value) => value,
        Err(_) => {
            raise "invalid signature";
        },
    };
    if generate(new SystemV(), body).is_err() {
        raise "generation failed";
    }
}
```

Include `record.argument()` at the corresponding position in the
[whole signature](#two-word-integer-arguments). Use `plan.slots()` for
parameters and declarations. In `plan.parameters()`, the record begins
at the first ID after all preceding flattened arguments and occupies
`record.slots()` entries. Later scalars can use registers skipped by
System V stack arguments.

- `record.word(builder, first, index)?` returns an I64 ID for a
  zero-based eight-byte chunk, clearing bits beyond the end of the
  object. Padding inside the object is unspecified. No scratch storage
  is needed. Use this for read-only access. For a double field, convert
  the returned bits with `Node::Convert(Conversion::Bitcast, bits)` to
  obtain an F64 on any target.
- `record.incoming(builder, first, scratch)?` returns an I64 address
  for a writable copy. System V materializes the stack words and AAPCS64
  materializes homogeneous double fields. Pointer arguments already
  have private storage, so the helper returns that address directly.
- `record.outgoing(builder, source_id, scratch)?` reads from an I64
  source pointer and returns the flattened IDs to append in source order.
  Finish with `plan.arguments(builder, ids)?`. The helper prepares a
  private copy for pointer arguments. It reads inline words or double
  fields directly for the other cases.

Pass `None` for automatic scratch storage. The helpers emit a
[local stack slot](memory.md#local-stack-storage) only when a copy
is needed. Each such slot consumes frame space for the whole function.
Earlier versions rejected `None` when a buffer was required.

To reuse your own storage, pass `Some(buffer_id)` with a writable
I64 address, at least `layout.size()` bytes and `layout.alignment()`
alignment. Keep each active copy separate from the source, other
arguments and the result buffer. The outgoing helper rejects reuse
of the source ID for a private copy. It cannot detect aliasing through
other IDs. Incoming storage must outlive local
accesses. Outgoing storage must live through the call and can be
overwritten by the callee.

The copy helpers emit ordinary loads and stores at the record's alignment.
They copy padding and leave bytes beyond the record untouched. To bound
code expansion, a full copy above 2,048 bytes returns
`PlanError::CopyTooLarge`. For larger pointer-passed records, prepare a
private copy in a loop and pass its address as the single flattened ID.
System V inline words count toward the 256-slot limit, including any
register placeholders. See [the working example](../examples/records.coil)
and [linked C checks](../tests/records.c).

## Indirect struct results

Use `builtins::indirect_result(target, layout)?` for naturally aligned C
structs larger than 16 bytes. It returns the signature marker
`Width::IndirectResult`. It rejects non-record layouts and returns
`LayoutError::RegisterResult` for smaller records and for AAPCS64
homogeneous aggregates of three or four doubles, including nested
records and arrays. Use [large_result](#three-and-four-double-results)
to cover both indirect and homogeneous double returns.

The C declaration returns the struct by value. In Armature, prepend an
I64 buffer address to the parameters. Store the fields through that
address and return the original address on every path. This generates
a System V implementation of the following function.

```c
struct triple { uint64_t a, b, c; };
extern struct triple make(uint64_t a, uint64_t b, uint64_t c);
```

```coil
use armature::builtins::{Native, indirect_result};
use armature::ir::{Function, Node, Width, generate};
use armature::layout::{Layout, LayoutError};
use armature::x64::SystemV;

fn build() -> Result<Function, LayoutError> {
    let w = Width::I64;
    let field = Layout::scalar(w);
    let triple = Layout::record([field, field, field])?;
    let result = indirect_result(Native::SystemV64, triple)?;
    let f = Function::new([w, w, w, w], result);
    let _ = f.push(Node::Store(0, 1));
    let _ = f.push(Node::StoreAt(0, 8, 2));
    let _ = f.push(Node::StoreAt(0, 16, 3));
    f.output = 0;
    return Ok(f);
}

fn main() {
    let f = match build() {
        Ok(body) => body,
        Err(_) => {
            raise "invalid triple layout";
        },
    };
    if generate(new SystemV(), f).is_err() {
        raise "generation failed";
    }
}
```

To call this function from generated code, use
`Node::Direct("make", [dst, a, b, c], result)`. For a callback use
`Node::Indirect(ptr, [dst, a, b, c], new Prototype([w, w, w, w], result))`.
Use the same lowered signature for module declarations. The call node
produces the I64 address `dst`, which you can use immediately in loads.
The call executes even when its ID is unused. The marker is valid only
as a signature result. The verifier checks address types and cannot
prove pointer identity, buffer capacity or non-aliasing.

| Target | Buffer location | First visible integer argument | Address returned by C |
| --- | --- | --- | --- |
| System V | RDI | RSI | RAX |
| AAPCS64 | X8 | X0 | Unspecified |
| LP64D | A0 | A1 | Unspecified |

On AAPCS64 and LP64D Armature preserves the destination across the call
when the call ID is used. Supply writable storage of at least
`layout.size()` bytes with `layout.alignment()` alignment. Keep it
alive until the last read. Use storage separate from the callee's other
inputs. Use [a local stack slot](memory.md#local-stack-storage) if
the result is consumed locally. A wrapper can forward its own
destination to a callee producing the same layout.

The buffer counts toward the 256-slot limit. With two-word arguments,
pass only visible arguments to `builtins::indirect_word_plan(target, args)?`.
The plan includes the buffer as its first parameter. Prepend its ID when
calling `plan.arguments`. [The example](../examples/records.coil) and
[linked C tests](../tests/records.c) cover incoming stack parameters,
a callback and a named call with separate destinations.

## Three- and four-double results

Use `builtins::large_result(target, layout)?` for a naturally aligned
record larger than 16 bytes. It selects `Width::F64TripleResult` or
`Width::F64QuadResult` on AAPCS64 for records containing exactly three or
four doubles, including nested arrays and records. It selects
`Width::IndirectResult` for other large records and on System V and LP64D.

This builds a function for `struct triple { double v[3]; }` with the C
signature `struct triple repeat(double x)`. Parameter zero in the IR
gives the output address. The C caller supplies only the double.

```coil
use armature::builtins::{Native, large_result};
use armature::ir::{Function, Node, Width};
use armature::layout::Layout;

fn main() {
    let d = Layout::scalar(Width::F64);
    let layout = Layout::record([d.array(3)?])?;
    let result = large_result(Native::Aapcs64, layout)?;
    let f = Function::new([Width::I64, Width::F64], result);
    let _ = f.push(Node::Store(0, 1));
    let _ = f.push(Node::StoreAt(0, 8, 1));
    let _ = f.push(Node::StoreAt(0, 16, 1));
    f.output = 0;
}
```

Use the same marker and leading I64 in the definition, declarations
and callback prototypes. To call the function, reserve 24 bytes with
`Node::StackSlot(24)` and pass the resulting ID as `dst` in
`Node::Direct("repeat", [dst, x], result)`. Use 32 bytes for four doubles.
The call writes the supplied buffer even if its returned address is unused.
The [indirect result rules](#indirect-struct-results) for buffer lifetime,
alignment, argument planning and returning the original address apply.

On AAPCS64 the result buffer occupies one IR parameter and no external
argument register. Fill every field before returning and keep the address
local to the invocation. The callee returns the fields in D0–D2 or D0–D3.
After a call Armature stores those registers to the caller's destination.
Other targets use their normal indirect return conventions.

For a function or single-block graph like the example above, Armature
can omit the callee's private result buffer. Write each field once with
an F64 `Store` or `StoreAt` through parameter zero at its natural offset,
ignore the store result IDs and return parameter zero. Stores may appear
in any order. The example returns the input in three registers with two
copies and a return instruction. Other operations can still require
stack space for spills, calls or locals.

Reading a field back, passing the buffer address to a callback or using
multiple blocks keeps the private stack object. The IR interface is the
same either way. See [the records example](../examples/records.coil)
for a four-way rotation, a callback and a multi-block return.

## Floating-point structs

On the three Linux targets, a naturally aligned struct containing only
one `float` or one `double` uses the corresponding F32 or F64 parameter
and result type. For **arguments** of type `struct pair { float x, y; }`,
select the target's plan with `builtins::f32_pair_argument(target, prefix)`.
The prefix contains all preceding Armature parameter widths in order,
including the slots used for any earlier structs.

This example constructs the body of `float sum_pair(struct pair value)`
for AArch64. Choose the same target when emitting the function.

```coil
use armature::builtins::{Native, f32_pair_argument};
use armature::records::{pair_slots, unpack_pair};
use armature::ir::{FloatOp, Function, Node, Width};

fn main() {
    let params: Vec<Width> = Vec::new();
    let first = params.len();
    let plan = f32_pair_argument(Native::Aapcs64, params);
    for w in pair_slots(plan) {
        params.push(w);
    }
    let f = Function::new(params, Width::F32);
    let (x, y) = unpack_pair(f, plan, first);
    f.output = f.push(Node::Float(FloatOp::Add, x, y));
}
```

For outgoing calls, append the IDs from `pack_pair(builder, plan, x, y)`
to the argument vector. Use the same `pair_slots(plan)` in any declaration
or callback prototype. Classify each pair at its position in that callee's
signature. `unpack_pair` takes the first ID of the contiguous incoming
slots. Both helpers work with functions, blocks and SSA builders.

| Target | Placement of a pair of floats |
| --- | --- |
| System V x86-64 | Both fields together in one XMM register or one stack slot |
| AAPCS64 | Two FP registers if both are available, otherwise one stack slot |
| RV64 LP64D | Two FP registers if both are available, otherwise one integer register or one stack slot |

The helpers use bitcasts when two F32 fields travel in a single F64 or
I64 slot. Keep those bits intact until unpacking. With one FP register
left, AAPCS64 skips it and places the pair and later FP arguments on the
stack. The plan accounts for that register with an unused F64 slot. On
RV64 the register remains available to a later scalar float. Count all
lowered slots toward the 256-argument limit.

For a **return value**, use `Width::F32Pair` on all three targets. This
example calls `struct pair make(float x, float y)` through a function
pointer, swaps the fields and returns the resulting struct by value.

```coil
use armature::ir::{Function, Node, Prototype, Width, generate};
use armature::records::{pair_result, result_fields};
use armature::x64::SystemV;

fn main() {
    let s = Width::F32;
    let pair = Width::F32Pair;
    let f = Function::new([Width::I64, s, s], pair);
    let value = f.push(Node::Indirect(0, [1, 2], new Prototype([s, s], pair)));
    let (x, y) = result_fields(f, value);
    f.output = pair_result(f, y, x);
    let bytes = generate(new SystemV(), f)?;
}
```

For a named call, use `Node::Direct("make", [1, 2], Width::F32Pair)` and
the same result width in the declaration. System V returns both fields
packed in XMM0. AAPCS64 returns them in S0 and S1, and LP64D in FA0 and
FA1. Armature keeps the two bit patterns together as one opaque value
across calls, spills and internal block parameters. You can forward it
directly as a result. Extract the fields before doing arithmetic or
using `pack_pair` for another call. The verifier rejects `Width::F32Pair`
as a function parameter or call argument.

### Float struct arguments

Use `Argument::Floats(n)` for a naturally laid out C struct containing
only two, three or four floats. Plan the whole signature once. For
example, this wrapper reverses the fields of `struct point { float x, y, z; }`
and passes the struct to a function returning a 64-bit integer.

```coil
use armature::builtins::{Native, word_plan};
use armature::ir::{Function, Node, Width};
use armature::word_args::Argument;

fn main() {
    let plan = word_plan(Native::SystemV64, [Argument::Floats(3)])?;
    let f = Function::new(plan.slots(), Width::I64);
    let ids = plan.incoming(f);
    let args = plan.outgoing(f, [ids[2], ids[1], ids[0]])?;
    f.output = f.push(Node::Direct("consume", args, Width::I64));
}
```

Use `plan.slots()` for both the function and the callee declaration.
`incoming` and `outgoing` work with one F32 ID per field in declaration
order. They preserve each field's bits, including signed zero and NaN
payloads. For a wrapper forwarding the packed values unchanged, use
`plan.parameters()` and `plan.arguments(f, ids)?` together. Those methods
use the target's packed slots and omit padding from the source ID list.
The 256-slot limit includes padding and applies after packing.

| Target | Three or four floats |
| --- | --- |
| System V x86-64 | Two XMM registers or the whole struct on the stack. A remaining XMM register can hold a later scalar. |
| AAPCS64 | One FP register per field or the whole struct on the stack. Later FP arguments also go on the stack after overflow. |
| RV64 LP64D | Two integer words, which may split between the last integer argument register and the stack. |

For two floats, the placement rules above for pairs apply.

### Float struct results

Use `float_result(target, n)?` for a natural C struct of two, three or
four floats. Use `plan.width()` for the result in the function, call and
declaration. This example calls `struct point make(float)` and returns
the point with its outer fields exchanged.

```coil
use armature::builtins::{Native, float_result};
use armature::ir::{Function, Node, Width};

fn main() {
    let plan = float_result(Native::Aapcs64, 3)?;
    let w = Width::I64;
    let s = Width::F32;
    let params: Vec<Width> = if plan.buffered() { [w, s] } else { [s] };
    let f = Function::new(params, plan.width());
    let args: Vec<int> = if plan.buffered() { [0, 1] } else { [0] };
    let value = f.push(Node::Direct("make", args, plan.width()));
    let ids = plan.fields(f, value);
    f.output = plan.pack(f, 0, [ids[2], ids[1], ids[0]])?;
}
```

`fields` returns F32 IDs in declaration order. `pack` takes the same
number of F32 IDs and produces the function's return ID. The destination
argument to `pack` is ignored unless `buffered()` is true.

| Target | Return convention for three or four floats | IR result |
| --- | --- | --- |
| System V x86-64 | First pair in XMM0, remaining fields in XMM1 | F64Pair |
| AAPCS64 | S0 through S2 or S3 | F32TripleResult or F32QuadResult |
| RV64 LP64D | First pair in a0, remaining fields in a1 | I64Pair |

On AAPCS64 for three or four fields, `buffered()` is true. Prepend an
I64 destination to the IR signature and call arguments. The pointer
uses no C argument register. Inside a function, parameter zero points
to private storage. The example reuses it as the destination of the
nested call. For independent results, give each call its own writable
`Node::StackSlot(n * 4)` or another four-byte aligned destination of
at least that size. The call evaluates to its destination address.
The emitter can return independent field stores directly in registers.

For the packed conventions, keep both words opaque until extracting
fields. A triple uses only the low 32 bits of the second word. For two
fields the helper always uses `Width::F32Pair` without a buffer.

### Two-double struct arguments

Use `Argument::F64Pair` for a naturally aligned C argument such as
`struct point { double x, y; }`. Plan the entire signature, including any
later scalars. This wrapper swaps the coordinates and calls a C function
with the same arguments and a 64-bit integer result.

```coil
use armature::builtins::{Native, word_plan};
use armature::ir::{Function, Node, Width};
use armature::word_args::Argument;

fn main() {
    let d = Argument::Scalar(Width::F64);
    let tail = Argument::Scalar(Width::F32);
    let params: Vec<Argument> = [d, d, d, d, d, d, d, Argument::F64Pair, tail];
    let plan = word_plan(Native::Lp64d, params)?;
    let f = Function::new(plan.slots(), Width::I64);
    let ids = plan.incoming(f);
    let x = ids[7];
    ids[7] = ids[8];
    ids[8] = x;
    let args = plan.outgoing(f, ids)?;
    f.output = f.push(Node::Direct("consume", args, Width::I64));
}
```

Use `plan.slots()` in the physical signature and callback prototypes.
`incoming` exposes each point as two consecutive F64 entries in the
source-order list. `outgoing` takes the same flattened order. These
helpers insert bitcasts for integer carriers. The lower-level
`parameters` and `arguments` methods work directly with carrier types.

With two floating registers available, both fields travel in registers.
With one left, System V stacks the point and passes the trailing float
in XMM7. AAPCS64 stacks both the point and the trailing float. LP64D
passes the point as two integer words, possibly split across a register
and the stack, and uses FA7 for the trailing float. See
[the linked C example](../examples/records.coil) for consecutive points.

### Two-double struct results

Use `Width::F64Pair` for a function returning `struct point { double x, y; }`
by value. This example accepts a function pointer and two doubles. It
calls the supplied function and returns the point with its fields swapped.

```coil
use armature::ir::{Function, Node, Prototype, Width};

fn main() {
    let d = Width::F64;
    let point = Width::F64Pair;
    let f = Function::new([Width::I64, d, d], point);
    let callback = new Prototype([d, d], point);
    let p = f.push(Node::Indirect(0, [1, 2], callback));
    let x = f.push(Node::Word(p, 0));
    let y = f.push(Node::Word(p, 1));
    f.output = f.push(Node::Words(y, x));
}
```

For a named call use `Node::Direct("make_point", [1, 2], point)` with
the same result width in the declaration. To return the point unchanged,
set `f.output = p`. A pair can also flow through internal block parameters.
`Node::Word(p, index)` extracts an F64 using a literal index of 0 or 1.
`Node::Words(x, y)` constructs the pair from two F64 values in declaration
order. Both operations preserve all bits, including signed zeros and NaN
payloads. System V returns the fields in XMM0 and XMM1, AAPCS64 in D0
and D1, and LP64D in FA0 and FA1.

To pass a point as a C argument, extract its fields and use
[the argument plan](#two-double-struct-arguments). For memory, load or
store each F64 at offsets 0 and 8. A single scalar access cannot carry
both fields.

### Mixed struct arguments

For an eight-byte C struct containing one `float` and one signed or
unsigned 32-bit integer, choose `MixedOrder::IntegerFirst` or
`MixedOrder::FloatFirst` to match the C declaration. This example reads
the weight from `struct item { float weight; unsigned tag; }` after an
initial 64-bit argument.

```coil
use armature::builtins::{Native, mixed_argument};
use armature::records::{MixedOrder, mixed_slots, unpack_mixed};
use armature::ir::{Function, Width};

fn main() {
    let params: Vec<Width> = [Width::I64];
    let first = params.len();
    let plan = mixed_argument(Native::Lp64d, params, MixedOrder::FloatFirst);
    for w in mixed_slots(plan) {
        params.push(w);
    }
    let f = Function::new(params, Width::F32);
    let (tag, weight) = unpack_mixed(f, plan, first);
    f.output = weight;
}
```

Pass the already lowered parameter widths preceding the struct to
`mixed_argument`. Compute a plan for each position in each signature.
For either field order, `unpack_mixed` returns the I32 ID followed by
the F32 ID. For outgoing calls append the IDs from
`pack_mixed(builder, plan, tag, weight)` in order. Use `mixed_slots(plan)`
for the matching declaration or prototype.

When planning a whole signature with `word_plan`, use
`Argument::Mixed32Fields(order)`. Its `incoming` and `outgoing` methods
work with two separate IDs in integer-then-float order. The plan tracks
the available registers across preceding scalars and aggregates.

System V and AAPCS64 pass a single I64 word in memory order. LP64D uses
one integer and one float register when both are available. The helpers
use an I64 slot for the register containing the integer and discard its
unspecified upper bits on entry. If either bank is full, LP64D uses one
packed integer word in a register or on the stack.

### Mixed 64-bit struct arguments

For a naturally aligned 16-byte C struct containing one 64-bit integer
and one `double`, use `Argument::Mixed64` in the whole signature. Choose
`MixedOrder::IntegerFirst` or `MixedOrder::FloatFirst` in declaration order.
Signed and unsigned integers use the same I64 field.

This wrapper accepts a 64-bit tag followed by
`struct item { double weight; uint64_t key; }`. It exchanges the tag
and key, then calls a function with the same signature.

```coil
use armature::builtins::{Native, word_plan};
use armature::ir::{Function, Node, Width};
use armature::records::MixedOrder;
use armature::word_args::Argument;

fn main() {
    let item = Argument::Mixed64(MixedOrder::FloatFirst);
    let tag = Argument::Scalar(Width::I64);
    let plan = word_plan(Native::Aapcs64, [tag, item])?;
    let f = Function::new(plan.slots(), Width::I64);
    let ids = plan.incoming(f);
    let args = plan.outgoing(f, [ids[2], ids[1], ids[0]])?;
    f.output = f.push(Node::Direct("consume", args, Width::I64));
}
```

Use `plan.slots()` for the physical parameters of declarations and
callback prototypes. `incoming` and `outgoing` use **declaration order**
for both fields. In the example, the three IDs represent the tag, weight
and key. The helpers preserve the double's exact bits when passing it
through an integer register or stack word.

| ABI | Placement |
| --- | --- |
| System V | Use one register of each kind if both are free. Otherwise stack both fields and leave any remaining registers for later arguments. |
| AAPCS64 | Use two integer registers if available. Otherwise stack both fields and exhaust the integer bank. |
| LP64D | Use one register of each kind if both are free. Otherwise pass two integer words, splitting across the last integer register and stack if necessary. |

For multiple records, build one plan covering all arguments. See
[`exchange_mixed64`](../examples/records.coil) for both field orders
in one signature.

### Mixed 64-bit struct results

Use `Width::I64F64` for a C result such as
`struct integer_double { uint64_t key; double value; }` and
`Width::F64I64` for `struct double_integer { double value; uint64_t key; }`.
The integer can also be signed. Use the matching width in the definition,
declaration, call node and any callback prototype.

This wrapper calls `struct integer_double make_id(uint64_t, double)` and
returns its fields in the opposite order. Emit the wrapper in a
[module](modules.md) and link it with the C definition of `make_id`.

```coil
use armature::ir::{Function, Node, Width};

fn main() {
    let f = Function::new([Width::I64, Width::F64], Width::F64I64);
    let item = f.push(Node::Direct("make_id", [0, 1], Width::I64F64));
    let key = f.push(Node::Word(item, 0));
    let weight = f.push(Node::Word(item, 1));
    f.output = f.push(Node::Words(weight, key));
}
```

`Node::Words` infers the result from the two field types in declaration
order. `Node::Word(item, 0)` retrieves the first declared field and
`Node::Word(item, 1)` retrieves the second. A pair can also flow unchanged
through a block parameter or return. For C arguments, extract the fields
and use [the signature planner](#mixed-64-bit-struct-arguments).

System V returns the integer in RAX and the double in XMM0. LP64D uses
A0 and FA0. AAPCS64 returns the first field in X0 and the second in X1,
preserving the double's bits. The same wrapper works on all three targets.

### Mixed struct results

Use `Width::I32F32` for `struct { unsigned tag; float weight; }` and
`Width::F32I32` for the reverse order. A signed 32-bit integer uses the
same representation. The result width is independent of the preceding
arguments. Use it consistently for declarations, callback prototypes,
call nodes and function results.

This wrapper calls an integer-first factory and returns a float-first
struct. Emit it in a [module](modules.md) and link with the C definition
of `make_item`.

```coil
use armature::ir::{Function, Node, Width};
use armature::records::{MixedOrder, mixed_fields, mixed_result, mixed_width};

fn main() {
    let source = MixedOrder::IntegerFirst;
    let dest = MixedOrder::FloatFirst;
    let f = Function::new([Width::I32, Width::F32], mixed_width(dest));
    let item = f.push(Node::Direct("make_item", [0, 1], mixed_width(source)));
    let (tag, weight) = mixed_fields(f, source, item);
    f.output = mixed_result(f, dest, tag, weight);
}
```

`mixed_width(order)` selects the corresponding result width.
`mixed_fields` always returns the integer ID followed by the float ID.
`mixed_result` takes those IDs in the same order. The verifier rejects
extraction with the wrong order. Forward an opaque result unchanged
through block parameters or a return, or extract the fields before
arithmetic and [argument packing](#mixed-struct-arguments).

System V returns the packed word in RAX and AAPCS64 in X0. LP64D
returns the integer in A0 and the float in FA0 for either order.
See [indirect results](#indirect-struct-results) for larger structs.
Use a pointer for other unsupported field combinations. See the
[complete example](../examples/records.coil) and [linked C tests](../tests/records.c)
for register and stack cases.

## ABI contract

For [Windows x64](modules.md#windows-x64), use positional scalar arguments.
[Compact and two-word struct results](modules.md#windows-x64-c-structs) also work
for direct and indirect calls. `armature::ir::word_pair_width(x, y)`
returns the corresponding width for two I64 or F64 field widths in
memory order, or `None` for unsupported field types.
The following rules cover incoming and outgoing Linux calls. See
[mixed scalar signatures](floating.md#register-and-stack-conventions)
for register assignments and stack placement.

- The pointer is an I64 value. Pass a valid executable function address
  for the selected target. The verifier checks the IDs and pointer width.
  It cannot check the C declaration behind an address.
- Match I32 arguments and results with `uint32_t` or `int32_t`, I64 with
  `uint64_t`, `int64_t` or native pointers and I128 with [`__int128`](#128-bit-integer-arguments). For no arguments use
  `Vec::new()`. Use explicit [integer conversions](typed.md) when needed.
- Use C `_Bool` for [Bool](typed.md#booleans) arguments and results on
  the three built-in Linux targets. Existing `uint32_t` declarations
  accepting and returning exactly 0 or 1 also work. Use the same C type
  consistently for each function and its pointers. Armature takes the
  low bit of incoming Boolean arguments and callback results on System V
  x86-64 and AAPCS64. LP64D already requires widened values. Armature
  sends a canonical 0 or 1 in the integer argument or return location.
  Use `Conversion::ToBool` on an integer for general nonzero testing.
- The built-in targets support up to 256 scalar slots in either direction.
  I128 uses two slots plus any alignment padding or skipped registers.
  System V x86-64 uses six integer argument registers and AAPCS64 and RV64 use eight.
  Floating arguments use a separate sequence of eight registers. On RV64
  excess floats use any remaining integer registers before the stack.
  Further arguments occupy successive eight-byte stack slots in declaration
  order. At function entry the first such slot is at RSP + 8 on x86-64
  and SP on AArch64 and RV64. On [RV64](riscv64.md), sign-extend I32
  values through all 64 bits in registers and slots, including unsigned
  arguments and results. The other targets use only the low 32 bits.
- Use one result and mark [variadic C calls](#variadic-c-calls) explicitly.
  Aggregates outside the [integer](#small-structs-by-value),
  [large argument](#large-struct-arguments), [indirect result](#indirect-struct-results) and [floating-point](#floating-point-structs) subsets and
  unwinding across the call are unsupported. A discarded result still
  needs the correct result width.
- Each call temporarily reserves space for stack arguments, saved
  registers and alignment. The backend preserves values used after the
  call and restores the stack pointer. AArch64 and RV64 also save the
  caller's link register. This storage is separate from the shared
  function frame.

## Argument placement

Pass argument IDs in declaration order. The built-in targets handle
permutations, repeated arguments and overlaps with the pointer register.
In integer-only functions, the allocator prefers a free argument
register when the call is the computed value’s last use. For repeated
arguments it tries positions in order. This preference applies to fresh
register allocations only. It leaves input reuse and spill allocation
unchanged. You can build values in any order.

The emitters write outgoing stack arguments before moving register inputs. They
use the same parallel copy scheduler as block transfers, with the function
pointer as an extra destination for indirect calls. Integer-only direct
calls reuse the target’s register list. Both forms schedule only the
registers needed for the supplied arguments. If several register arguments
read the same spill slot, the scheduler [loads it once](design.md#redundant-copies-and-reloads)
and copies from that register. A scratch register breaks cycles. Only
registers holding values needed after the call need a save and reload.
For the `apply` example above, x86-64 saves and restores `x` once. AArch64
also saves and restores its link register.

### Forwarding incoming stack arguments

A single-block wrapper that returns the result of its only call can
read incoming arguments directly from the caller’s stack. This applies
to direct calls and callbacks in the scalar ABI classifier. The callback
address can itself come from the stack. You can repeat or reorder
arguments. The wrapper writes into a separate outgoing area and never
overwrites incoming slots. It still makes a normal call and returns,
so the call site remains available for debugging and unwinding.

This shortcut requires at least one stack argument and a non-void
result returned in registers. Narrow or unaligned incoming slots,
stacked booleans and floating inputs passed through integer registers
use ordinary parameter lowering. No producer option is required.

## Preserved registers

Integer-only functions and graphs mixing floats and integers can use
callee-saved registers for integer values live across repeated calls.
For example, a pointer can stay in a register through two calls taking
and returning F32. In mixed graphs, two saves of the same register must
occur on a common reachable path, or one save must occur in a loop.
Two calls on mutually exclusive arms alone do not qualify.
The unwind tables of [Linux](modules.md#linux-stack-walking),
[macOS](modules.md#macos-compact-unwind) and
[Windows](modules.md#windows-x64-stack-walking) describe the saves.

F32 and F64 values can use the preserved floating registers of AArch64,
RV64 and Windows x64 in the same way. System V x86-64 has none, so its
floating values still go to the stack around a call. A function that
handles a vector in a register leaves these registers alone, because
AArch64 preserves only their low 64 bits.

When the backend selects a preserved register, it saves the original
contents once at function entry and restores them on returns and trap
exits. With macOS unwind tables a trap keeps them in the frame. Back edges to block zero skip this setup. A leaf loop can also
use preserved registers for spills. An isolated call outside a loop
keeps the usual caller saves.

| Target | Integer registers | Floating registers | Left available for a frame pointer |
| --- | --- | --- | --- |
| System V x86-64 | RBX, R12–R15 | none | RBP |
| Windows x64 | RBX, RSI, RDI, R12–R15 | XMM6–XMM15 | none, RBP is the frame pointer |
| AArch64 | X19–X28 | D8–D15 | X29 |
| RV64 | s1–s11 | fs0–fs11 | s0 |

These registers share the 96 KiB fixed frame limit with spill slots.
Spills take priority. If the saves would exceed the limit, the remaining
values use caller saves. Apple Silicon saves registers in pairs, one
instruction for two, right below the frame record. The choice is an optimization and may change
between releases. See the measurements for [integer](design.md#callee-saved-registers)
and [floating](design.md#registers-around-internal-calls) registers.

## Try a round trip

The [callback example](../examples/callback.coil) takes eight integer words
followed by a function pointer. It calls that pointer three times with ten
arguments, once for side effects alone. See the [C harness](../tests/native.c)
for the declaration and a caller. Run from the checkout with the toolkit on PATH.

```sh
scripts/test.sh
```

With Unicorn installed, `scripts/test.sh --cross` also runs the generated
callers on all three emulated architectures. The test double checks the argument
registers, stack arguments and alignment, then overwrites volatile registers
before returning. To inspect just the generated object, run

```sh
coil --root ../coil-stdlib/src examples/callback.coil -- x86_64 > callback.o
objdump -d callback.o
```

## Pass and target authors

A call may read or write memory even if its result is dead. Preserve it,
its pointer if present and every argument in source order. The built-in load forwarding
pass forgets all known memory values at a call. Like a store, an unused
call result has its own node ID as its last use. The variable-length
arguments and pointer must be visited explicitly when walking dependencies.
An unsupported backend can return `Error::Unsupported`.

The experimental Coil MIR adapter still
rejects calls.

## Finding live values during a call

The built-in System V, AAPCS64 and RV64 targets support **conservative scanning**
at synchronous calls. For every nonconstant I64 value defined before the
call and needed after it in the final IR, the suspended caller retains a
whole, unmodified word in an aligned stack slot or a callee-saved integer
register. A scanner must cover both
locations, including register saves made by intervening callees. No fixed
slot numbering is part of the API.

This contract covers pointers represented as I64, independent of the
source language. It excludes constants, dead values, arguments with no
later use and the pending result. An optimizer may discard a source value
with no remaining IR use. Scanning can also find stale words. There is no
precise root list, address rewriting for moving collectors, or guarantee at
arbitrary instruction boundaries.

Keep the original allocation address live when passing an interior address
such as `base + 16` across a call. Armature cannot infer the owner of that
address. If the base has no subsequent IR use, publish it through the
runtime's root mechanism before the call and release it afterwards. A
frontend must preserve those effects through optimization. The experimental
Coil adapter still rejects managed values and calls. Its eventual integration
must cover explicit root lifetimes, tagged words and collector safepoints.

[The callback test](../tests/callback.py) overwrites the volatile registers
and inspects the suspended frame and preserved registers before returning.
It checks runtime values held across three calls, including 18 words that
never appear in the argument list. Run `scripts/test.sh --cross` to exercise
all three targets.
