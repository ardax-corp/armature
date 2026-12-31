#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/cache-files.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --allow-read --allow-write --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/cache_files.coil -o "$work/probe"

python3 - "$work" <<'PY'
from pathlib import Path
import os
import subprocess
import sys

root = Path(sys.argv[1])
store = root / "nested" / "entries"
probe = root / "probe"
first, second = root / "first", root / "second"
first.write_bytes(bytes(range(256)) * 128)
second.write_bytes(b"\xff\0\x80" * 15000)
a, b, c = "0123456789abcdef" * 4, "b" * 64, "c" * 64
pa, pb, pc = (store / (key + ".armcache") for key in (a, b, c))

def run(*args, directory=store):
    return subprocess.check_output([probe, directory, *args], text=True).strip()

run("miss", a)
for bad in ("", a[:-1], a + "0", a.upper(), "../" + a[3:], "g" * 64):
    run("reject", bad)
    run("miss", bad)
assert not store.exists()
run("reject", a, directory=first)
run("miss", a, directory=first)
run("write", a, first, "1")
run("read", a, first, first, "1")
run("write", a, second, "1")
run("read", a, second, second, "1")

# Race independent processes replacing the same file. A reader must always
# find one whole version, including when the two payload lengths differ.
jobs = [subprocess.Popen([probe, store, "write", a, item, "48"])
        for item in (first, second, first, second)]
jobs.append(subprocess.Popen([probe, store, "read", a, first, second, "64"]))
assert [job.wait() for job in jobs] == [0] * len(jobs)
assert list(store.iterdir()) == [pa]

# A failed rename cleans up only the publisher's own staging directory.
pb.mkdir()
run("reject", b)
run("miss", b)
assert set(store.iterdir()) == {pa, pb}
pb.rmdir()
run("write", a, first, "1")
run("write", b, first, "1")
os.utime(pa, (100, 100))
os.utime(pb, (200, 200))
unrelated = store / ("Z" * 64 + ".armcache")
unrelated.write_bytes(b"keep")
staging = store / ".armature-0-0"
staging.mkdir()
pc.symlink_to(first.resolve())
run("miss", c)
assert run("prune", "-1") == "0"
assert run("prune", str(first.stat().st_size)) == "1"
run("miss", a)
run("read", b, first, first, "1")
assert run("clear") == "1"
assert set(store.iterdir()) == {pc, unrelated, staging}
assert pc.is_symlink() and unrelated.read_bytes() == b"keep"
with pa.open("wb") as f:
    f.truncate(64 * 1024 * 1024 + 1)
run("miss", a)
assert run("clear") == "1"
assert run("clear") == "0"
print("file cache publication, concurrent reads, size limit and pruning passed")
PY
