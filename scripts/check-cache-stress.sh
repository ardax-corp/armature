#!/usr/bin/env bash
# Linux host. Build into one cache directory from many processes while others
# prune it, damage its entries or die. Every surviving build must be correct.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/cache-stress.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
roots=(--root src --root "${COIL_STDLIB:-../coil-stdlib/src}")
"${COIL:-coil}" package --fold-calls off --allow-read --allow-write "${roots[@]}" \
    testing/cache_files.coil -o "$work/store" &
store=$!
"${COIL:-coil}" package --release --fold-calls off --allow-read --allow-write "${roots[@]}" \
    examples/cached.coil -o "$work/build"
wait "$store"

python3 - "$work" "${1:-8}" <<'PY'
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import random
import signal
import subprocess
import sys
import time

work, seconds = Path(sys.argv[1]), float(sys.argv[2])
entries = work / "entries"
COUNT = 48
JOBS = [(arch, revision) for arch in ("x86_64", "aarch64", "riscv64", "riscv64+v")
        for revision in (1, 2)]


def command(job, directory, out):
    return [work / "build", job[0], directory, str(COUNT), str(job[1]), out]


def build(job, name, directory=entries):
    out = work / f"{name}.o"
    log = subprocess.check_output(command(job, directory, out), text=True)
    hits, misses, failures, _ = map(int, log.split())
    return out.read_bytes(), hits, misses, failures


def store(*args):
    return int(subprocess.check_output([work / "store", entries, *args], text=True))


expected = {job: build(job, "direct", "-")[0] for job in JOBS}
assert len(set(expected.values())) == len(JOBS)
deadline = time.monotonic() + seconds


def builder(index):
    rng, builds, reused = random.Random(index), 0, 0
    while time.monotonic() < deadline:
        job = rng.choice(JOBS)
        data, hits, misses, failures = build(job, f"builder{index}")
        assert data == expected[job], f"{job}: a shared cache changed the object"
        # Pruning may drop any entry. It must not make a publication fail.
        assert hits + misses == COUNT and not failures
        builds, reused = builds + 1, reused + hits
    return builds, reused


def victim():
    """Kill builds at arbitrary points, including between mkdir and rename."""
    rng, killed = random.Random(99), 0
    while time.monotonic() < deadline:
        process = subprocess.Popen(command(rng.choice(JOBS), entries, work / "victim.o"),
                                   stdout=subprocess.DEVNULL)
        try:
            process.wait(rng.uniform(0.002, 0.05))
        except subprocess.TimeoutExpired:
            process.kill()
            killed += process.wait() == -signal.SIGKILL
    return killed


def damage(data, rng):
    """Flip one bit or cut the entry short, possibly to nothing."""
    if not data:
        return False
    if rng.randrange(2):
        data[rng.randrange(len(data))] ^= 1 << rng.randrange(8)
    else:
        del data[rng.randrange(len(data)):]
    return True


# An entry can be cut to nothing and then drawn again before a build replaces it.
for seed in range(8):
    assert not damage(bytearray(), random.Random(seed))
    sample = bytearray(b"x")
    assert damage(sample, random.Random(seed)) and sample != b"x"


def evictor():
    rng, removed, damaged = random.Random(7), 0, 0
    while time.monotonic() < deadline:
        removed += store("prune", str(rng.randrange(200_000)))
        # Replace some entries the way a publisher would, with bad contents.
        found = sorted(entries.glob("*.armcache"))
        for path in rng.sample(found, min(4, len(found))):
            try:
                data = bytearray(path.read_bytes())
            except FileNotFoundError:
                continue
            if not damage(data, rng):
                continue
            part = work / "damaged"
            part.write_bytes(data)
            os.replace(part, path)
            damaged += 1
        time.sleep(0.02)
    return removed, damaged


with ThreadPoolExecutor(5) as pool:
    builders = [pool.submit(builder, i) for i in range(3)]
    dying, pruning = pool.submit(victim), pool.submit(evictor)
    results = [job.result() for job in builders]
    killed, (removed, damaged) = dying.result(), pruning.result()
builds, reused = map(sum, zip(*results))
assert min(builds, reused, killed, removed, damaged) > 0

# A dead publisher can leave its staging directory. Later builds ignore it.
abandoned = entries / ".armature-1-0"
abandoned.mkdir()
(abandoned / "entry").write_bytes(b"partial")
staging = sum(path.name.startswith(".armature-") for path in entries.iterdir())
store("clear")
assert sum(path.name.startswith(".armature-") for path in entries.iterdir()) == staging
for job in JOBS:
    # The second revision of each target changes one function.
    misses = COUNT if job[1] == 1 else 1
    assert build(job, "cold") == (expected[job], COUNT - misses, misses, 0)
for job in JOBS:
    assert build(job, "warm") == (expected[job], COUNT, 0, 0)

# An entry published for another function must not be accepted.
first, second = sorted(entries.glob("*.armcache"))[:2]
first.write_bytes(second.read_bytes())
misses = 0
for job in JOBS:
    data, _, missed, failures = build(job, "swapped")
    assert data == expected[job] and not failures
    misses += missed
assert misses == 1
print(f"{builds} concurrent builds reused {reused} functions and matched clean objects "
      f"with {killed} killed builds, {removed} evictions, {damaged} damaged entries "
      f"and {staging} abandoned staging directories")
PY
