#!/usr/bin/env bash
# Run after build-archive.sh --cache. Use real archives and separate processes so
# successful warm lookups cannot come from in-process compiler state.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
work=$(mktemp -d target/archive-reuse.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
compile=("${COIL:-coil}" compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off)
"${compile[@]}" adapters/fixtures/group.coil -o "$work/group.ccoil"
# Shift all source coordinates without changing function graphs.
{ printf '\n\n'; cat adapters/fixtures/group.coil; } > "$work/shifted.coil"
"${compile[@]}" "$work/shifted.coil" -o "$work/shifted.ccoil"
"${compile[@]}" adapters/fixtures/snapshots.coil -o "$work/snapshots.ccoil"
"${compile[@]}" --allow-libc adapters/fixtures/statics.coil -o "$work/statics.ccoil"
python3 - "$work" <<'PY'
from pathlib import Path
import os
import platform
import subprocess
import sys

work = Path(sys.argv[1])
driver = "scripts/archive-object.sh"
linux = ("x86_64", "aarch64", "riscv64")
desktop = ("x86_64-macos", "aarch64-macos", "x86_64-windows")
group = [work / "group.ccoil", "--closure", "weighted_total"]
context = [work / "statics.ccoil", "bump,reset_to,set_scale,toggle"]
runtime = ["--coil-unwind", "report_slot", "--coil-static", "0", "i64",
           "--coil-static", "1", "f64", "--coil-static", "2", "bool"]
flags = ["--debug-lines", "--unwind-tables", "--optimize"]

def emit(command):
    result = subprocess.run(command, stderr=subprocess.PIPE)
    if result.returncode:
        raise SystemExit(f"{command} failed:\n{result.stderr.decode(errors='replace')}")
    return result.stderr

def check(source, arch, output, options, count):
    cache = work / (output.stem + " cache")
    cached = ["--cache-dir", cache]
    command = [driver, *source, arch, output, *options]
    baseline = emit(command)
    reference = output.read_bytes()
    assert reference
    if source == context:
        assert len(baseline.splitlines()) == 10, baseline
    else:
        assert b"group.coil" in reference
        if arch.endswith("-macos"):
            assert b"__compact_unwind" in reference and b"__debug_line" in reference
        if arch.endswith("-windows"):
            assert b".pdata" in reference and b".debug$S" in reference
    if arch in (*linux, "riscv64+v"):
        frames = subprocess.check_output(["readelf", "-wf", output])
        assert frames.count(b" FDE ") == count
        lines = subprocess.check_output(["readelf", "-wL", output])
        assert source[0].with_suffix(".coil").name.encode() in lines

    def compare(*opts):
        # Preclude a false pass from a successful command leaving old output.
        output.write_bytes(b"replace me")
        actual = emit([*command, *opts])
        assert actual == baseline, (arch, opts, actual, baseline)
        assert output.read_bytes() == reference, (arch, opts)

    compare("--jobs", "2")
    compare("--jobs", "4")
    compare("--jobs", "4", *cached)
    entries = sorted(cache.glob("*.armcache"))
    assert len(entries) == count, (command, entries)
    # Mark hits without relying on timestamp granularity or sleeping.
    for entry in entries:
        os.utime(entry, (100, 100))
    compare(*cached)
    assert all(entry.stat().st_mtime == 100 for entry in entries)
    # Mix a missing definition, a corrupt record and at least one valid hit.
    missing, damaged, *hits = entries
    original = [entry.read_bytes() for entry in entries]
    missing.unlink()
    damaged.write_bytes(b"truncated")
    compare(*cached, "--jobs", "3")
    assert [entry.read_bytes() for entry in entries] == original
    assert all(entry.stat().st_mtime == 100 for entry in hits)
    compare("--jobs", "2", *cached)
    assert sorted(cache.iterdir()) == entries

for arch in (*linux, "riscv64+v", *desktop):
    check(group, arch, work / f"group-{arch}.o", flags, 3)
    # Repeat worker optimization without debug call tracking.
    # Compare with direct serial preparation, including frame tables.
    direct = work / "scalar-direct.o"
    parallel = work / "scalar-parallel.o"
    options = ["--optimize", "--unwind-tables"]
    baseline = emit([driver, *group, arch, direct, *options])
    for budget in ("1", "2", "5"):
        parallel.write_bytes(b"replace me")
        actual = emit([driver, *group, arch, parallel, *options, "--jobs", budget])
        assert actual == baseline and parallel.read_bytes() == direct.read_bytes(), (arch, budget)
    # Reuse the debug store to check separation of debug and ordinary graph
    # keys. Warm lookups must survive a change of thread budget.
    store = work / f"group-{arch} cache"
    existing = set(store.glob("*.armcache"))
    for extra in ([], ["--jobs", "3"]):
        parallel.write_bytes(b"replace me")
        actual = emit([driver, *group, arch, parallel, *options, "--cache-dir", store, *extra])
        assert actual == baseline and parallel.read_bytes() == direct.read_bytes(), arch
        scalar = set(store.glob("*.armcache")) - existing
        assert len(scalar) == 3, (arch, scalar)
        if not extra:
            for entry in scalar:
                os.utime(entry, (100, 100))
        else:
            assert all(entry.stat().st_mtime == 100 for entry in scalar)
for arch in linux:
    obj = work / f"context-{arch}.o"
    check(context, arch, obj, [*runtime, *flags], 4)
    if arch == platform.machine():
        subprocess.run(["cc", "-O2", "tests/context_statics.c", obj, "-o", work / "context"], check=True)
        subprocess.run([work / "context"], check=True)

# A hit reuses machine code while source rows come from the new archive.
shared = work / "group-x86_64 cache"
prior = {p: p.stat().st_mtime_ns for p in shared.glob("*.armcache")}
shift = [driver, work / "shifted.ccoil", "--closure", "weighted_total", "x86_64"]
emit([*shift, work / "shift-direct.o", *flags])
emit([*shift, work / "shift-hit.o", *flags, "--cache-dir", shared, "--jobs", "2"])
changed = (work / "shift-hit.o").read_bytes()
assert b"shifted.coil" in changed and changed != (work / "group-x86_64.o").read_bytes()
assert changed == (work / "shift-direct.o").read_bytes()
assert prior == {p: p.stat().st_mtime_ns for p in shared.glob("*.armcache")}

# A changed external binding leaves the debug alias in the graph unchanged.
# Both definitions must hit while the relocation follows the current binding.
store = work / "import-cache"
aliases = ("external_pick_a", "external_pick_b")
for iteration, alias in enumerate((*aliases, aliases[0])):
    options = [*flags, "--import", "@weighted_pick", alias, "f64,bool,f64,i64"]
    expected = work / "import-direct.o"
    actual = work / "import-reuse.o"
    command = [driver, *group, "x86_64"]
    baseline = emit([*command, expected, *options])
    for extra in ([], ["--cache-dir", store]):
        actual.write_bytes(b"replace me")
        diagnostics = emit([*command, actual, *options, "--jobs", "2", *extra])
        assert diagnostics == baseline
        assert actual.read_bytes() == expected.read_bytes()
    entries = list(store.glob("*.armcache"))
    assert len(entries) == 2, entries
    assert sum(p.stat().st_mtime == 100 for p in entries) == (0, 2, 2)[iteration]
    for entry in entries:
        os.utime(entry, (100, 100))
    assert all(other.encode() not in actual.read_bytes() for other in aliases if other != alias)
    symbols = subprocess.check_output(["readelf", "-Ws", actual], text=True)
    assert any(row.split()[-2:] == ["UND", alias] for row in symbols.splitlines())
    relocs = subprocess.check_output(["readelf", "-Wr", actual], text=True)
    # A PLT32 relocation begins one byte after the x86 call opcode. The
    # debug row for weighted_pick must describe that exact call instruction.
    field, = [int(row.split()[0], 16) for row in relocs.splitlines()
              if "R_X86_64_PLT32" in row and alias in row.split()]
    lines = subprocess.check_output(["readelf", "-wL", actual], text=True)
    assert any(row[0].endswith("group.coil") and row[1] == "19" and int(row[2], 0) == field - 1
               for row in map(str.split, lines.splitlines()) if len(row) >= 3), lines

# Startup code and initialized data share the same writer as cached functions.
startup = [driver, work / "snapshots.ccoil", "--closure",
           "started_at,elapsed_seconds,swap_bias,swap_origin", "x86_64"]
options = ["--startup", "demo_", "--host", "122", "test_clock", "i64", *flags]
emit([*startup, work / "startup-direct.o", *options])
for jobs in ("4", "2"):
    emit([*startup, work / "startup.o", *options, "--jobs", jobs,
          "--cache-dir", work / "startup-cache"])
    assert (work / "startup.o").read_bytes() == (work / "startup-direct.o").read_bytes()
if platform.machine() == "x86_64":
    subprocess.run(["cc", "-O2", "tests/startup.c", work / "startup.o", "-o", work / "startup"], check=True)
    subprocess.run([work / "startup"], check=True)

# Reuse one store while changing only target, optional frame tables, or pass
# pipeline. The unchanged group includes a constant leaf in all four builds.
for arch, options in (("aarch64", flags), ("x86_64", flags[:-1]),
                      ("x86_64", ["--debug-lines", "--optimize"])):
    expected = work / "uncached.o"
    actual = work / "reused.o"
    emit([driver, *group, arch, expected, *options])
    before = set(shared.glob("*.armcache"))
    emit([driver, *group, arch, actual, "--jobs", "3", "--cache-dir", shared, *options])
    assert actual.read_bytes() == expected.read_bytes()
    assert len(set(shared.glob("*.armcache")) - before) == 3

out = work / "existing.o"
out.write_bytes(b"keep")
for opts in (["--jobs"], ["--jobs", "0"], ["--jobs", "-1"], ["--jobs", "bad"],
             ["--jobs", "2", "--jobs", "3"], ["--cache-dir"], ["--cache-dir", ""], ["--cache-dir", "--jobs", "3"],
             ["--cache-dir", work / "a", "--cache-dir", work / "b"]):
    result = subprocess.run([driver, *group, "x86_64", out, *opts], stderr=subprocess.PIPE)
    assert result.returncode and opts[0][2:].encode() in result.stderr, (opts, result.stderr)
    assert out.read_bytes() == b"keep"

# A non-directory path disables storage and compilation still succeeds.
fallback = work / "fallback.o"
emit([driver, *group, "x86_64", fallback, *flags, "--cache-dir", out, "--jobs", "2"])
assert out.read_bytes() == b"keep"
assert fallback.read_bytes() == (work / "group-x86_64.o").read_bytes()
print("archive serial, parallel and cached objects, sites and runtime checks passed")
PY
