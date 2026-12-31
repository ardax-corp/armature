"""Check typed source keys against final ELF instructions and relocations."""
from pathlib import Path
import re
import subprocess
import sys

from elf_functions import functions


def readelf(option):
    return subprocess.check_output(["readelf", option, obj], text=True)


(arch, flags, plain, obj, ffi_plain, ffi_debug, compact_plain, compact_debug,
 args_plain, args_debug, memory_plain, memory_debug, slots_plain, slots_debug,
 division_plain, division_debug, fallible_plain, fallible_debug, cleanup_plain, cleanup_debug,
 moves_plain, moves_debug) = sys.argv[1:]
machine, trap = {
    "x86_64": (62, "0f0b"),
    "aarch64": (183, "000020d4"),
    "riscv64": (243, "73001000"),
}[arch.split("+")[0]]
code = functions(Path(obj), machine)
assert code == functions(Path(plain), machine)
symbols = {fields[-1]: int(fields[1], 16)
           for fields in map(str.split, readelf("-Ws").splitlines())
           if len(fields) == 8 and fields[3] == "FUNC"}
expected = {10: symbols["typed_choose"], 18: symbols["typed_checked"]}
expected[20] = expected[18] + code["typed_checked"].index(bytes.fromhex(trap))
calls = {"typed_single": 11, "typed_wide": 12, "typed_less": 19}
for fields in map(str.split, readelf("-Wr").splitlines()):
    if len(fields) >= 5 and fields[4] in calls:
        expected[calls[fields[4]]] = int(fields[0], 16) - (machine == 62)
assert len(expected) == 6, expected
rows = re.findall(r"typed\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
actual = [(int(line), int(pc, 0)) for line, pc in rows]
assert actual == sorted(expected.items(), key=lambda row: row[1]), (actual, expected)

# Compare mixed-bank and integer-only callback rows to their actual
# instruction encodings. Direct calls still use linker relocations.
def check_callbacks(code, starts, pcs, sites):
    for line, name in sites:
        at = pcs[line] - starts[name]
        assert 0 <= at < len(code[name])
        insn = code[name][at:at + 4]
        if machine == 62:  # REX + CALL r64
            assert insn[0] in (0x40, 0x41) and insn[1] == 0xff and insn[2] & 0xf8 == 0xd0
        elif machine == 183:  # BLR Xn
            assert int.from_bytes(insn, "little") & 0xfffffc1f == 0xd63f0000
        else:  # JALR ra, 0(rs1)
            assert int.from_bytes(insn, "little") & 0xfff07fff == 0xe7


for obj, reference, source, lines, callbacks in [
    (ffi_debug, ffi_plain, "ffi", [9, 10, 12, 13],
     [(10, "typed_relay"), (13, "typed_notify")]),
    (cleanup_debug, cleanup_plain, "cleanup", [11, 20, 21, 30, 31, 40, 41], []),
    (fallible_debug, fallible_plain, "fallible", [21, 33], [(33, "typed_merge")]),
    (division_debug, division_plain, "division", [14, 15], [(14, "checked_divide")]),
    (slots_debug, slots_plain, "slots", [30], []),
    (moves_debug, moves_plain, "moves", [27], []),
    (memory_debug, memory_plain, "memory", [15, 24], [(24, "typed_counted")]),
    (args_debug, args_plain, "args", [10, 11, 12, 13],
     [(11, "typed_map"), (13, "typed_shuffle")]),
    (compact_debug, compact_plain, "compact", [20, 30, 40, 50],
     [(20, "typed_apply32"), (50, "typed_relay32")]),
]:
    code = functions(Path(obj), machine)
    if source == "moves" and int(flags) & 1:
        # A known seven-byte copy should avoid the general loop.
        assert 0 < len(code["typed_move_fixed"]) < len(code["typed_move"])
    assert code == functions(Path(reference), machine)
    starts = {fields[-1]: int(fields[1], 16)
              for fields in map(str.split, readelf("-Ws").splitlines())
              if len(fields) == 8 and fields[3] == "FUNC"}
    # Check the final instruction ranges, including epilogues after calls.
    if int(flags) & 2:
        ranges = re.findall(r" FDE .* pc=([0-9a-f]+)\.\.([0-9a-f]+)", readelf("-wf"))
        frames = sorted((int(lo, 16), int(hi, 16)) for lo, hi in ranges)
        expected = sorted((starts[name], starts[name] + len(body)) for name, body in code.items())
        assert frames == expected, (frames, expected)
    rows = re.findall(rf"{source}\.coil\s+(\d+)\s+(\S+)\s+x", readelf("-wL"))
    assert [int(line) for line, _ in rows] == lines, rows
    pcs = {int(line): int(pc, 0) for line, pc in rows}
    check_callbacks(code, starts, pcs, callbacks)
    if source == "division":
        start = pcs[15] - starts["checked_divide"]
        assert code["checked_divide"].startswith(bytes.fromhex(trap), start)
    if source == "cleanup":
        # Four relocations share a symbol. Match each occurrence to its
        # own source row rather than collapsing them into a symbol map.
        names = ["typed_stage", "host_observe", "host_replace"] + ["host_dispose"] * 4
        calls = sorted((int(fields[0], 16) - (machine == 62), fields[4])
                       for fields in map(str.split, readelf("-Wr").splitlines())
                       if len(fields) >= 5 and fields[4] in names)
        assert calls == [(pcs[line], name) for line, name in zip(lines, names)], calls
    direct = {"moves": {"typed_move_difference": 27},
              "fallible": {"host_append": 21},
              "compact": {"host_gp32": 30, "host_fp32": 40},
              "memory": {"host_step": 15}, "slots": {"host_edit": 30}}
    if source in direct:
        expected = {name: pcs[line] for name, line in direct[source].items()}
        sites = {fields[4]: int(fields[0], 16) - (machine == 62)
                 for fields in map(str.split, readelf("-Wr").splitlines())
                 if len(fields) >= 5 and fields[4] in expected}
        assert sites == expected, (sites, pcs)
