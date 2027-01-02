#!/usr/bin/env bash
# Run LLD's Mach-O linker: LD64_LLD, ld64.lld from the PATH, or Rust's copy.
set -euo pipefail
linker=${LD64_LLD:-ld64.lld}
if ! command -v "$linker" >/dev/null && [[ -z ${LD64_LLD:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/ld64.lld"
fi
exec "$linker" "$@"
