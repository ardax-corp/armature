# Road to Coil integration

Coil still uses Cranelift for native compilation. Keep Armature usable as
a library outside Coil, and keep the existing backend available for
differential tests throughout migration.

1. **Typed functions and the first Coil adapter.** Add value IDs, explicit
   signatures, integer widths, comparisons, blocks, block arguments, jumps
   and returns. Verify types and dominance before emission. Lower a small
   subset of Coil MIR after optimization into this API. Test a branch and
   a loop against both Cranelift and Coil's wasm interpreter. Report
   unsupported MIR explicitly. Keep the postfix API as a convenience builder.
2. **Register allocation and memory.** Add last-use tracking, spills,
   stack alignment, loads and stores. Reuse per-function scratch buffers.
   Track compile time, peak RSS, allocations, code bytes, generated stack
   usage and runtime on small functions, large CFGs and real Coil programs.
3. **Calls and FFI.** Extend the current two-integer C entry point to
   incoming and outgoing calls, stack arguments, callee saves, floating
   point, aggregate passing, callbacks and external symbol relocations.
   Test both directions against C and link multi-function objects.
4. **Cross-compilation and SIMD.** Separate ISA, ABI, object format and
   CPU features in target descriptions. Add COFF/Win64 and Mach-O/Darwin
   with target link tests. Keep host feature detection out of cross builds.
   Add typed vector lanes, loads, shuffles, SSE2 and NEON lowering, scalar
   fallback and explicit opt-in feature sets. Compare lanes with scalar
   references on native and emulated targets.
5. **Bootstrap and cutover.** Package Armature with a narrow versioned
   adapter that Coil's Rust driver can load without a circular build.
   Cover runtime calls, data, JIT loading, AOT packaging, debug info and
   unwind requirements. Run the existing Coil corpus and benchmarks with
   an opt-in backend. Verify Armature can compile itself. Switch defaults
   only after correctness, platform coverage, compilation cost, generated
   memory use and execution performance are measured and accepted. Remove
   Cranelift once the bootstrap and release paths no longer depend on it.
