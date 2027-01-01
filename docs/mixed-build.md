# Optimize the mixed compiler for repeated package builds

> **Support is suspended.** The code described here stays in the repository
> but is not built, tested or extended. See the [adapter status](../adapters/README.md).

Follow the [mixed package setup](mixed.md#run-the-example) through the
shared library build. On the pinned Coil revision, run

```sh
scripts/build-mixed.sh --optimized
LD_LIBRARY_PATH="$PWD/target/adapter" RUST_MIN_STACK=16777216 \
  COIL_ARMATURE_LEAVES='*' COIL_ARMATURE_AUDIT=1 \
  target/mixed-build/ci-debug/coil package --no-build-cache \
    --fold-calls off --auto-par off --root "$COIL_STDLIB" \
    adapters/fixtures/mixed.coil -o target/mixed-demo
target/mixed-demo triple 3 4 0 0 0
# Expected output is true,-3.25,7
```

This uses Coil's Cargo `ci-debug` profile at optimization level 1. It
keeps debug assertions, overflow checks and MIR verification enabled.
The first build spends extra time compiling Rust dependencies and
stores a separate set of artifacts under `target/mixed-build/ci-debug`.
Use this compiler for large packages or repeated builds. To try the
[driver bootstrap](mixed.md#bootstrap-the-command-line-driver-in-a-mixed-package),
use this same compiler for the full driver package.
The profile only changes the host compiler build. Choose target program
optimization with the usual Coil package flags.

Plain `scripts/build-mixed.sh` still produces
`target/mixed-build/debug/coil` for the standard mixed fixture scripts.
Both compiler builds load the same `target/adapter/libarmature.so`. Rebuild it
with `scripts/build-adapter-library.sh` after changing the backend.
