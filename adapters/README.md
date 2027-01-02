# Adapters

The [Coil Wasm runtime adapter](coil_wasm/README.md) is an opt-in client
of the typed interface and is tested separately in CI.

## Coil MIR and archive importer, suspended

**This code is no longer maintained.** It reads the output of Coil's own
compiler (text MIR, binary MIR format 35 and `.ccoil` archives) and lowers
it with Armature. It is not built or tested by CI, and new Armature work
does not need to keep it working. It last passed on 1 January 2027 against
the Coil `edge` toolkit `a798e38`.

Compilers in any language, Coil included, should use the
[typed C interface](../docs/handoff.md) or call `src/armature` directly.
Start with the [example clients](../docs/clients.md). Coil's own
integration lives in [coil-lang](https://github.com/ardax-corp/coil-lang).

## What was reused

| From the adapter | Now |
| --- | --- |
| Typed input reader, handle ownership, cleanup, checked arithmetic, powers, source rows, object and image output | [interface/typed](../interface/typed), about 4,700 lines without a Coil import |
| Interval proof for whole expressions (`coil/lane_bounds.coil`) | [guard_ranges.coil](../interface/typed/guard_ranges.coil) removes checks along a chain of arithmetic for every typed client |
| Tests of check insertion that lived among importer tests | [typed_guards.coil](../tests/typed_guards.coil) |
| Linux, macOS and Windows atomic helpers, tested with functions from a Coil archive | [emit_atomics.coil](../testing/emit_atomics.coil) and `scripts/check-atomics.sh`, with handwritten callers |
| Code size limits and the recursive call benchmark on imported MIR | The same functions written as graphs in [benchmarks](../benchmarks) |

## What is worth reusing later

These ideas are general, but the code reads Coil's MIR and calls its
runtime. Rewrite them against plain graphs when a measured workload needs
them. All belong to [SIMD and loop shapes](../docs/backend-handoff.md#6-extend-simd-and-target-feature-selection).

- **Check a loop once.** `coil/reduction.coil`, `coil/mapped.coil` and
  `coil/paired.coil` test the whole index range before the loop, then read
  memory without a bounds check per element. If the test fails, the
  original loop runs from the start and reports the error.
  [Counted loops](../docs/counted-loops.md) now cover this case.
- **Stop before a failing element.** A loop combines all overflow flags of
  one element and commits its result only if none is set. The original
  loop continues at that element, so the error and its site stay the same.
- **Choose a loop by input size.** `coil/lane_bounds.coil` proves that an
  expression cannot overflow when every input is below 2^29. One test per
  iteration can then replace all checks in it.
- **Drop a repeated test.** `coil/match_checks.coil` passes a proven
  condition to a successor that has no other predecessor.

## What stays tied to Coil

| Files | Why |
| --- | --- |
| `coil/section.coil`, `coil/mir.coil`, `coil/driver.coil`, `import.coil`, `native.coil`, `cached.coil` | Parse Coil's MIR and archive formats |
| `coil/arena.coil`, `niche.coil`, `product.coil`, `reference.coil`, `regions.coil`, `words.coil`, `store_*.coil`, `temporary.coil`, `region.h` | Encode Coil's object layouts and allocator |
| `coil/children.coil`, `ownership.coil`, `lifetime.coil`, `transfers.coil`, `forwarding.coil`, `externs.coil`, `startup.coil`, `unwind.coil`, `coil_panic.hpp` | Follow Coil's reference counting, closures, startup and panic rules. Typed handles cover ownership for other clients |
| `archive`, `mixed` | Link against or patch Coil's compiler |

## Run it by hand

The scripts still work from a checkout with the matching toolkit. Expect
them to break as Coil and Armature change.

```sh
coil test --root testing --root interface --root adapters --root src \
    --root "$COIL_STDLIB" adapters/tests
scripts/check-adapter.sh
python3 adapters/tests/cross.py target
scripts/check-sections.sh
```

The [manual workflow](../.github/workflows/adapter.yml) runs everything CI
used to run, including the archive driver and the mixed packages. The
guides are [Coil functions](../docs/coil.md), [mixed packages](../docs/mixed.md)
and their [build notes](../docs/mixed-build.md).
