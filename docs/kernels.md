# Kernels

Sixty-two small loops of the kind that programs spend their time in. They show
how far Armature is behind GCC and Clang, family by family, and CI stops a
change that makes one of them slower. Today's results are in
[what each graph pass costs and saves](costs.md#compare-kernels).

```sh
scripts/bench-kernels.sh
scripts/bench-kernels.sh --family bytes --no-times
```

The whole report takes about a minute. It needs an x86-64 Linux host with Clang and with GCC for
x86-64, AArch64 and RV64.

| Option | Effect |
| --- | --- |
| `--kernel NAME` | Measure one kernel. Repeat the option for more |
| `--family NAME` | Measure the kernels of a family |
| `--samples 9` | Take more samples of each timing. The default is 5 |
| `--no-times` | Leave out the timings |
| `--json FILE` | Also save every number |
| `--census` | Only count which operations use each other |
| `--check` | Fail if a kernel executes over 1% more than [recorded](../benchmarks/kernels/results.txt), or if another compiler's number differs |
| `--check --armature-only` | The same without the other compilers, as in CI |
| `--record` | Replace the recorded results |

## The corpus

Kernels in italics are [held back](#held-back-kernels).

| Family | Kernels |
| --- | --- |
| [Models](../testing/kernels/models.coil) | `dot_f32`, `axpy_f32`, `matvec_f32`, `matmul_f32`, *`rmsnorm_f32`*, `softmax_f32`, `argmax_f32`, `relu_f32`, `dot_i8`, *`quantize_f32`*, `dequantize_i8`, `table_rows_f32` |
| [Bytes and text](../testing/kernels/bytes.coil) | `sum_u8`, `count_byte`, *`first_difference`*, `find_byte`, `lower_case`, `copy_u8`, `zero_u8`, *`fill_u32`*, `utf8_sequences`, `hex_decode`, `sum_decimals` |
| [Hashes and ciphers](../testing/kernels/hashes.coil) | `fnv1a`, *`rotate_mix`*, `xxhash32_lanes`, `crc32_bits`, `crc32_table`, `adler32`, *`sha256_blocks`*, `chacha20_blocks` |
| [Images and signals](../testing/kernels/images.coil) | `sad_u8`, `blend_u8`, `gray_u8`, *`stencil_f32`*, `blur_u8`, `fir_f32`, `saturating_add_u8`, `clip_f32`, *`mix_i16`*, `max_i32`, `power_f32` |
| [Data structures](../testing/kernels/structures.coil) | `hash_probe`, `binary_search`, *`partition_i32`*, `heap_replace`, `histogram_u8`, `prefix_sum_u32`, `intersect_u64`, *`merge_i32`*, `filtered_sum`, `list_sum` |
| [Bits](../testing/kernels/bits.coil) | `popcount_loop`, `popcount_masks`, *`leading_zeros_loop`*, `lowest_bit`, `byte_swap_shifts`, `rotate_shifts`, `parity_folds`, *`bit_reverse_masks`*, `absolute_shifts`, `morton_codes` |

Each kernel has two versions with the same meaning:

- **A graph**, written as a simple frontend would emit it. Addresses are
  recomputed from the index at every access, loops test at the top, and
  nothing is unrolled or packed by hand. It uses no operation that a
  frontend would first have to recognise, such as a bit count or a rotation.
- **[C](../benchmarks/kernels)**, which gives the expected result and is what
  GCC and Clang compile. No pointer is `restrict`, because a graph can't say
  that either.

An `if` in C is a branch in the graph. A `?:` is a `Select`.

[kernel_inputs.py](../benchmarks/kernel_inputs.py) makes the input of each
kernel. Where Python's library computes the same function, as for SHA-256 and
CRC-32, its answer checks the C version too.

### Add a kernel

1. Add the C function and its `RUN` line to the family's file in
   `benchmarks/kernels`.
2. Add the graph to the same family in `testing/kernels`. `code.coil` has
   short names for loops, conditions and memory.
3. Add its name, element count and input to `kernel_inputs.py`. Choose inputs
   that reach every path and both sides of every limit, and have results that
   are not zero.
4. Hold back every fifth new kernel, chosen before you see its result. A
   kernel that is held back stays so.
5. Run `scripts/bench-kernels.sh --record`.

## What it is compared with

`standard` and `full` are Armature's
[configurations](costs.md#what-it-measures). For kernels `full` also
[reuses loads](graph-forward.md) before the loop passes, and vectorizes
[counted loops](counted-loops.md) and [searches](search-loops.md). Three
rulers stand for what is possible:

| Ruler | Compiler |
| --- | --- |
| Scalar | GCC `-O2` without vectorizing |
| Strict | The better of GCC and Clang at `-O3`, with exact float results |
| Relaxed | The same with `-ffast-math` |

All use the instructions that every CPU of the target has. Strict is the
goal: the same results are allowed to both sides. The distance from strict to
relaxed shows what a client could gain by letting float operations change
order.

- Every program must return the C version's result and leave the same memory.
  Under relaxed rules the F32 results that `kernel_inputs.py` names may differ
  by rounding. Integers and all other bytes may not.
- No compiler may call a library. Otherwise a loop that clears memory would
  measure `memset`.
- Instructions are counted in an emulator. They are the same on each run, so
  they are what `--check` compares.
- Run time is the mean of four
  [code placements](costs.md#code-placement-changes-run-time), on x86-64 only.
- On RV64 the report checks the results but compares nothing, because the
  baseline there has no packed instructions.

## Held back kernels

Every fifth kernel is held back: twelve of the 62. The report measures them, but leaves them
out of the gaps it lists and out of the census. Design no optimization
against them. If a change improves the other kernels but not these, it fits
the corpus and not programs in general.

## Which operations meet

`--census` counts the operations that reach the emitter after `standard`,
and which of them use each other's results. `Load(Add(Mul))` is a load whose
address is a sum with a product. An underscore is an input of any other kind. A pattern that
many kernels from many families share is worth a rule.

Taken on 2 January 2027 from the fifty kernels that are not held back:

| Pattern | Kernels | Uses | What it is |
| --- | ---: | ---: | --- |
| `Add(Mul(Const))` | 36 | 130 | The address of an element |
| `Load(Add(Mul))` | 30 | 62 | A load from it |
| `Store(_, Add(Mul))` | 19 | 38 | A store to it |
| `Mul(Add, Const)` | 10 | 29 | An index with an offset, scaled |
| `Or(Shl, ShrU)` | 3 | 41 | A rotation |
| `FloatAdd(FloatMul)` | 7 | 12 | Multiply and add |
| `Mul(Mul)` | 6 | 7 | A scaled index, scaled again |

The same count over 288 programs of the
[Coil compiler's benchmarks](https://github.com/ardax-corp/coil-lang/tree/feature/self-hosted/examples/perf)
looks different. Its frontend already folds addresses into loads and
stores. 2,632 functions were counted, without the runtime:

| Pattern | Programs | Uses | What it is |
| --- | ---: | ---: | --- |
| `Branch(Ne(LoadAt))`, `Branch(Eq(LoadAt))` | 288 | 28,695 | A word in memory compared, then a branch |
| `Branch(LtS(_, LoadAt))`, `Branch(GeS(_, LoadAt))` | 288 | 25,774 | An index checked against a length in memory |
| `Branch(Ne(And))` | 288 | 13,569 | A test of bits, then a branch |
| `Branch(Eq(LoadNarrowAt))` | 284 | 11,599 | A byte in memory compared, then a branch |
| `LoadAt(And(Const))` | 277 | 5,244 | A load through a pointer with its low bits cleared |
| `StoreAt(Truncate(Add))` | 287 | 5,610 | A narrow counter in memory increased |

So these programs wait mostly for comparisons, branches and checks, and the
kernels for addresses, loops and packed operations.
