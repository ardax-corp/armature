# Atomic bitwise operations

Use `armature::atomics::atomic_helpers` to emit any subset of the
[atomic word helpers](memory.md#atomic-word-operations). Each bitwise
helper takes the address of an eight-byte word and a 64-bit mask. It
performs one sequentially consistent read-modify-write and returns the
**previous** word, even if the mask leaves every bit unchanged.

| Operation | New word | Typical use |
| --- | --- | --- |
| `Operation::FetchAnd` | `old & mask` | Clear the bits where the mask is zero |
| `Operation::FetchOr` | `old \| mask` | Set the bits where the mask is one |
| `Operation::FetchXor` | `old ^ mask` | Toggle the bits where the mask is one |

Supply distinct C symbol names. This example builds a Linux x86-64
object in memory. Write the returned bytes to an object file and link
it once with the calling program.

```coil
use armature::atomics::{Operation, atomic_helpers};
use tests::assert;

fn main() {
    let helpers: Vec<(Operation, string)> = [
        (Operation::FetchAnd, "fetch_and_word"),
        (Operation::FetchOr, "fetch_or_word"),
        (Operation::FetchXor, "fetch_xor_word"),
    ];
    let bytes = atomic_helpers("x86_64", helpers)?;
    assert!(bytes.len() > 0);
}
```

A C caller can check whether it was the first to set a flag by testing
the returned word. Use only atomic operations on the same word during
concurrent access. The caller must provide writable, eight-byte aligned,
ordinary shared memory.

```c
#include <stdint.h>
extern uint64_t fetch_or_word(uint64_t *address, uint64_t mask);

int claim_flag(uint64_t *flags) {
    const uint64_t bit = UINT64_C(1) << 42;
    return (fetch_or_word(flags, bit) & bit) == 0;
}
```

## Target support

- x86-64 Linux, macOS and Windows use a locked `cmpxchg` loop. A failed
  comparison supplies the next observed word. Only volatile registers
  are modified.
- AArch64 Linux and macOS use `ldaxr` and `stlxr`, with a retry on
  exclusive store failure. No LSE extension is required. The
  [`aarch64+lse`](cpu-features.md) target uses one atomic instruction instead.
- Linux RV64 requires the explicit `riscv64+a` profile. The helpers use
  `amoand.d.aqrl`, `amoor.d.aqrl` and `amoxor.d.aqrl`. The object
  advertises the A extension.
