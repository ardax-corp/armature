"""Step through the traced function in GDB and compare every visible value.

The expected values come from the listing in testing/value_trace.coil,
independently of the scopes that the compiler emitted.
"""

import os
import re
import subprocess
import sys
import time
from pathlib import Path


def model(x, y):
    """Map a source line to the locals that its stop must show."""
    total = 42
    lines = {3: {"total": total}, 21: {"part": total}}
    part = total * x
    lines[22] = {"part": part}
    total = part + x
    lines[4] = {"total": total}
    rest = total + sum(y ^ i for i in range(1, 33))
    total ^= y
    lines[6] = {"total": total}
    total += y - 2 * total
    lines[7] = {"total": total}
    low = 8 if total < 0 else 10
    lines[low] = {"total": total}
    total = -total if total < 0 else total * 3
    lines[low + 1] = {"total": total}
    lines[12] = {"total": total, "rest": rest}
    return lines


SCRIPT = r"""
set pagination off
set width 0
set language c
set confirm off
set disable-randomization off
define trace_call
  tbreak *$base
  continue
  printf "CALL\n"
  while (unsigned long)$pc - $base < %(size)d
    printf "STEP %%lu\n", (unsigned long)$pc - $base
    bt 3
    info locals
    frame function run_trace
    printf "KEPT%(format)s\n", %(registers)s
    frame 0
    nexti
    if (unsigned long)$pc == $stop
      printf "SUSPENDED\n"
      bt 4
      up 2
      info locals
      tbreak *$pc
      continue
    end
  end
  printf "RETURNED\n"
end
break trace_ready
%(start)s
set $stop = (unsigned long)&trace_stop
break *$stop
"""

TRACE = """
set $base = (unsigned long)trace_base
trace_call
trace_call
"""


# The caller's view of these must hold at every instruction, including the
# prologue and epilogue. The return address and stack pointer come first.
PRESERVED = {
    "x86_64": ["pc", "sp", "rbp", "rbx", "r12", "r13", "r14", "r15"],
    "aarch64": ["pc", "sp", "x29"] + [f"x{i}" for i in range(19, 29)],
    "riscv64": ["pc", "sp", "s0"] + [f"s{i}" for i in range(1, 12)],
}


def locals_in(text):
    return {name: int(value) for name, value in re.findall(r"^(\w+) = (-?\d+)$", text, re.M)}


def check_call(text, want, stride):
    """Return the offset and line of each step that showed a value."""
    steps = re.findall(r"^STEP (\d+)\n(.*?)(?=^STEP |\Z)", text, re.S | re.M)
    seen, shown, suspended, kept = [], {}, [], set()
    for offset, body in steps:
        body, _, callee = body.partition("SUSPENDED\n")
        # The frame line names a source file once the prologue is over.
        frame = re.search(r"^#0\s+(?:0x\w+ in )?(\w+) \(.*\) at value_trace\.c:(\d+)$", body, re.M)
        line = int(frame[2]) if frame else 0
        name = frame[1] if frame else "follow"
        assert name == ("mix" if line in (21, 22) else "follow"), body
        # Walk to the caller from every address, not only from calls.
        trace = re.findall(r"^#\d+\s+(?:0x\w+ in )?(\w+) \(", body, re.M)
        depth = 2 if name == "mix" else 1
        assert trace[:depth + 1] == ["mix", "follow", "run_trace"][2 - depth:], body
        kept.add(re.search(r"^KEPT(.*)$", body, re.M)[1])
        values = locals_in(body)
        if values:
            assert values == want[line], (offset, line, values, want.get(line))
            shown.setdefault(line, []).append(int(offset))
        if callee:
            # The callee overwrote the preserved registers before stopping.
            assert re.search(r"^#1 .*\bprobe \(", callee, re.M), callee
            assert re.search(rf"^#2 .*\bfollow \(.*value_trace\.c:{line}$", callee, re.M), callee
            assert re.search(r"^#3 .*\brun_trace \(", callee, re.M), callee
            assert locals_in(callee.split("#3", 1)[1]) == want[line], (line, callee)
            suspended.append(line)
        seen.append(int(offset))
    assert set(shown) == set(want), (sorted(shown), sorted(want))
    assert suspended == [6, 12], suspended
    assert len(kept) == 1, ("the caller's registers changed", kept)
    # A stop covers one marker. Statements stay visible until the call returns.
    for line, offsets in shown.items():
        assert len(offsets) == 1 or line in (6, 12), (line, offsets)
    assert len(shown[6]) > 2 and len(shown[12]) > 2, shown
    assert all(offset % stride == 0 for offset in seen), seen
    return seen


def homes(obj):
    """Check that the watched variable really moved between kinds of storage."""
    dump = subprocess.check_output([os.getenv("LLVM_DWARFDUMP", "llvm-dwarfdump"), "--debug-info", obj], text=True)
    found = set()
    for block in re.split(r"DW_TAG_variable", dump)[1:]:
        if '("total")' in block:
            kinds = re.search(r"DW_AT_(const_value|location)\s+\((?:DW_OP_(\w+))?", block)
            found.add(kinds[2] or "constant")
    assert found == {"constant", "regx", "bregx"}, found


def main():
    mode, arch, program, obj, *qemu = sys.argv[1:]
    homes(obj)
    [size] = [int(row[2]) for row in map(str.split, subprocess.check_output(
        ["readelf", "-Ws", obj], text=True).splitlines()) if row[-1:] == ["follow"]]
    images = 2 if mode == "jit" else 1
    work = Path(program).parent
    guest = None
    start = "run"
    if qemu:
        # A Unix socket needs no free port and is private to this run.
        socket = work / f"gdb-{arch}"
        guest = subprocess.Popen([qemu[0], "-g", socket, program])
        for _ in range(100):
            if socket.exists():
                break
            assert guest.poll() is None, "the emulator stopped early"
            time.sleep(0.1)
        start = f"target remote {socket}\ncontinue"
    names = PRESERVED[arch]
    registers = ", ".join(f"(unsigned long)${name}" for name in names)
    script = SCRIPT % {"size": size, "start": start, "registers": registers, "format": " %lx" * len(names)} + TRACE + ("continue" + TRACE) * (images - 1) + "continue\n"
    path = work / f"{mode}-{arch}.gdb"
    path.write_text(script)
    try:
        run = subprocess.run([qemu[1] if qemu else os.getenv("GDB", "gdb"), "-nx", "-batch", "-x", path, program],
                             text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        log = run.stdout
        if guest:
            assert guest.wait(timeout=10) == 0, log
    finally:
        if guest and guest.poll() is None:
            guest.kill()
    assert "exited normally" in log, log
    calls = re.findall(r"^CALL\n(.*?)^RETURNED$", log, re.S | re.M)
    assert len(calls) == 2 * images, log
    stride = 1 if arch == "x86_64" else 4
    paths = [check_call(text, model(*[(3, 5), (-4, 9)][i % 2]), stride) for i, text in enumerate(calls)]
    assert paths[0] != paths[1] and paths[:2] * images == paths, "two images stopped at different offsets"
    (work / f"{mode}-{arch}.steps").write_text(repr(paths[:2]))
    if mode == "jit":
        assert (work / f"object-{arch}.steps").read_text() == repr(paths[:2]), "image and object offsets differ"
    print(f"GDB followed one value through {len(paths[0])} and {len(paths[1])} instructions ({arch} {mode})")


if __name__ == "__main__":
    main()
