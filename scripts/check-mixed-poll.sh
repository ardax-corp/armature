#!/usr/bin/env bash
# Linux native signal delivery in a package containing different loop polling requirements.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-poll.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
unset COIL_ARMATURE_BLOCKS
export COIL_ARMATURE_TAILS=1
export COIL_ARMATURE_LEAVES=poll_loop,counted_loop,poll_host
"${ARMATURE_MIXED_COMPILER:-target/mixed-build/debug/coil}" package --no-build-cache --fold-calls off --auto-par off \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed_poll.coil \
    -o "$work/package" 2>"$work/log" || { cat "$work/log" >&2; exit 1; }
cat "$work/log" >&2
grep -qx 'armature: fallback poll_loop (loop polling)' "$work/log"
grep -q '^armature: return tail poll_loop block ' "$work/log"
grep -qx 'armature: fallback poll_host (loop polling)' "$work/log"
grep -q '^armature: defined counted_loop ' "$work/log"
if grep -Eq '^armature: defined (poll_loop|poll_host) ' "$work/log"; then exit 1; fi
python3 - "$work/package" <<'PY'
import select
import subprocess
import sys
import time

binary = sys.argv[1]
finite = subprocess.check_output([binary], timeout=10)
if finite != b"12\n10\n":
    raise SystemExit(f"unexpected loop output {finite!r}")

# Wait for handler installation and the counted result before asking the
# runtime to interrupt an otherwise infinite loop. Bound both waits.
with subprocess.Popen([binary, "spin"], stdout=subprocess.PIPE) as child:
    try:
        if not select.select([child.stdout], [], [], 10)[0] or child.stdout.readline() != b"12\n":
            raise SystemExit("signal fixture did not become ready")
        time.sleep(0.05)
        child.terminate()
        if child.wait(timeout=10) != 7:
            raise SystemExit(f"expected signal handler exit 7, got {child.returncode}")
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
PY
echo "mixed Coil loop polling passed"
