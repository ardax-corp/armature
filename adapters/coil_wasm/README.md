# Coil Wasm runtime adapter

This optional client translates Coil prelude calls at link time. It
consumes Armature IR or typed words. It has no dependency on Coil MIR,
archives or the suspended importer.

## C clients

Build and exercise the Linux shared library from the repository root.

```sh
scripts/build-coil-wasm.sh
scripts/check-coil-wasm.sh
# With the Emscripten SDK on PATH
scripts/check-wasm-web.sh
```

For a Coil Wasm build, select the header and library in
`target/coil-wasm/` together. Existing callers can keep the
`armature_compile_typed_v1` API, target names and flags. The library
also exports the debug, cached and debug-cached variants, cache
management and result accessors. It accepts Wasm targets only.
Use `interface/typed.h` for word definitions.

The ordinary `scripts/build-library.sh` still builds the generic
`target/libarmature.so`. Choose one library for a client. Both export
the same compilation symbols and manage their own handles. Keep handles
and their runtime in the library that created them.

## Direct callers

Add `--root adapters` alongside `--root src` and import
`coil_wasm::runtime::runtime`. Call `module.finish_with(runtime())` on
an `armature::wasm::Module`. Calling `module.finish()` on the same
module keeps ordinary host imports. For typed input add `--root interface`
and use `typed::handoff::compile_wasm_with`, passing `runtime()` first.

## Conventions

- On both WASI targets, `coil_wasi_NAME` binds to
  `wasi_snapshot_preview1.NAME`. Either use the physical Preview 1
  signature or pass Coil int arguments with an int result. The latter
  wraps 32-bit arguments, preserves wide arguments, sign-extends errno
  and supplies zero for a returning `proc_exit` shim.
- On Emscripten, the same conversions call the original `coil_wasi_NAME`
  C symbols. Link the runtime shims with `emcc`. Enable
  `-sALLOW_MEMORY_GROWTH=1` for `coil_wasm_grow`, which uses
  `emscripten_resize_heap` to refresh JavaScript heap views.
- WASI and Emscripten recognize `coil_wasm_sp`, `coil_wasm_pages`,
  `coil_wasm_grow`, `coil_wasm_copy`, `coil_wasm_fill` and
  `coil_wasm_trap`. On WASI threads, `coil_wasm_wait` and
  `coil_wasm_notify` use atomic instructions. `coil_wasm_spawn`
  converts the result of `wasi.thread-spawn` to zero on success.
- Only calls to unresolved helpers are adapted. Explicit definitions
  take precedence. Freestanding and generic object targets retain their
  original imports.
