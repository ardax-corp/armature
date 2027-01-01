#!/usr/bin/env bash
# Run after build-archive.sh, build-adapter-library.sh and build-inprocess.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
work=$(mktemp -d target/library-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
# Test producer-only MIR cases that the frontend may simplify away.
LIBRARY_PATH="$PWD/target/adapter${LIBRARY_PATH:+:$LIBRARY_PATH}" \
LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    cargo test --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build \
    --features embedded --bin armature-inprocess --bin armature-select
# Exercise the standalone adapter without pulling in the CLI.
LIBRARY_PATH="$PWD/target/adapter${LIBRARY_PATH:+:$LIBRARY_PATH}" \
LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    cargo test --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build \
    --no-default-features --features leaves --lib
selector=target/archive-build/debug/armature-select
host=target/archive-build/debug/armature-inprocess
"${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/group.coil -o "$work/group.ccoil"
names=$("$selector" --line-map "$work/lines" "$work/group.ccoil" --closure weighted_total "$work/group.cnmir")
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget/adapter tests/library.c -Ltarget/adapter -larmature \
    -Wl,-rpath,'$ORIGIN/../adapter' -o "$work/host"
"$work/host" "$work/group.cnmir" "$names" >"$work/first.o"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for mode in default optimized handler; do
        options=()
        if [[ $mode == optimized ]]; then options=(--optimize --unwind-tables); fi
        if [[ $mode == handler ]]; then options=(on_trap); fi
        target/armature-emit "$arch" "$names" "$work/group.cnmir" "${options[@]}" >"$work/reference.o"
        "$host" "$work/group.ccoil" weighted_total "$arch" "${options[@]}" >"$work/actual.o"
        cmp "$work/actual.o" "$work/reference.o"
        if [[ $arch == x86_64 && $mode == optimized ]]; then
            cmp "$work/first.o" "$work/actual.o"
        fi
    done
    "$host" --source --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/group.coil \
        weighted_total "$arch" --optimize --unwind-tables >"$work/source.o"
    "$host" "$work/group.ccoil" weighted_total "$arch" --optimize --unwind-tables >"$work/archive.o"
    cmp "$work/source.o" "$work/archive.o"
    debug=(--optimize --unwind-tables)
    target/armature-emit "$arch" "$names" "$work/group.cnmir" "${debug[@]}" \
        --line-map "$work/lines" >"$work/ref-debug.o"
    "$host" "$work/group.ccoil" weighted_total "$arch" "${debug[@]}" --debug-lines >"$work/archive-debug.o"
    "$host" --source --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/group.coil \
        weighted_total "$arch" "${debug[@]}" --debug-lines >"$work/src-debug.o"
    cmp "$work/ref-debug.o" "$work/archive-debug.o"
    cmp "$work/ref-debug.o" "$work/src-debug.o"
    if [[ $arch == x86_64 ]]; then
        readelf -wL "$work/src-debug.o" >"$work/decoded"
        for line in 18 19; do
            grep -Eq "group[.]coil[[:space:]]+$line[[:space:]]" "$work/decoded"
        done
        cp "$work/src-debug.o" "$work/live.o"
    fi
    # The source branch must see the destination, even on a different host.
    os=linux
    case "$arch" in
        *-macos) os=macos ;;
        *-windows) os=windows ;;
    esac
    cpu=${arch%%[-+]*}
    cat > "$work/gated.coil" <<EOF
use target;
comptime if target::os() == "$os" && target::arch() == "$cpu" {
    #[inline(never)]
    fn selected(int n) -> int { return n + 4; }
}
fn main() {
    let _ = selected(3);
}
EOF
    "$host" --source "$work/gated.coil" selected "$arch" >"$work/gated.o"
    test -s "$work/gated.o"
    echo "$arch in-process, source and command-line objects match"
done
# The last condition selects Windows only. A Linux compile must fail
# before emission and keep the frontend's diagnostic on stderr.
if "$host" --source "$work/gated.coil" selected x86_64 >"$work/rejected.o" 2>"$work/error"; then
    echo "expected source rejection" >&2
    exit 1
fi
test ! -s "$work/rejected.o"
grep -q 'selected' "$work/error"
if "$host" "$work/group.ccoil" weighted_total bad-target >"$work/rejected.o" 2>"$work/error"; then
    echo "expected target rejection" >&2
    exit 1
fi
test ! -s "$work/rejected.o"
grep -q 'unknown architecture' "$work/error"
cc -std=c11 -O2 -Wall -Wextra -Werror "$work/live.o" -xc - -o "$work/run" <<'C'
#include <stdint.h>
extern double weighted_total(int64_t, double);
int main(void) {
    for (int i = -100; i <= 100; ++i) {
        double base = i * 0.25;
        if (weighted_total(i, base) != (i > 0 ? base + i + 17 : base)) return 1;
    }
    return 0;
}
C
"$work/run"
echo "embedded object linked and ran 201 calls"
scripts/check-direct.sh
