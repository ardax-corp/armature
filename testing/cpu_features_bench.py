"""Code size and cost of each loop with and without one optional feature."""
from pathlib import Path
import platform
import random
import struct
import subprocess
import sys

import unicorn as u
from unicorn import riscv_const as rv

from cpu_features_check import MACHINES, emit, WORK
from elf_functions import functions
import rv64_optional as optional

BASE, DATA, STOP, TOP = 0x100000, 0x200000, 0x180000, 0x80000
COUNT = 256


def save(target, prefix, mode="loops"):
    path = WORK / f"{prefix}{target}-{mode}.o"
    path.write_bytes(emit(target, mode, prefix))
    return path


def sizes(path, arch, prefix):
    return {k.removeprefix(prefix): len(v) for k, v in functions(path, MACHINES[arch]).items()}


def executed(code):
    """Instructions per element of one RV64 loop over pseudorandom words."""
    cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
    for start, size in ((BASE, 0x1000), (STOP, 0x1000), (DATA, 0x1000), (TOP - 0x1000, 0x2000)):
        cpu.mem_map(start, size)
    cpu.mem_write(BASE, code)
    rng = random.Random(1)
    words = [rng.getrandbits(64) >> rng.randrange(64) for _ in range(COUNT)]
    cpu.mem_write(DATA, struct.pack(f"<{COUNT}Q", *words))
    for reg, value in ((10, DATA), (11, COUNT), (1, STOP), (2, TOP)):
        cpu.reg_write(rv.UC_RISCV_REG_X0 + reg, value)
    seen = [0]

    def step(*_):
        seen[0] += 1

    cpu.hook_add(u.UC_HOOK_CODE, step, begin=BASE, end=BASE + len(code) - 1)
    optional.install(cpu, code, BASE)
    cpu.emu_start(BASE, STOP)
    return seen[0] / COUNT


def report(arch, features, cost, unit):
    print(f"\n{arch}: code bytes and {unit} per element")
    base = save(arch, "base_")
    small = sizes(base, arch, "base_")
    for feature in features:
        tuned = save(f"{arch}+{feature}", "tuned_")
        large = sizes(tuned, arch, "tuned_")
        costs = cost(base, tuned)
        for name in small:
            if functions(base, MACHINES[arch])["base_" + name] != functions(tuned, MACHINES[arch])["tuned_" + name]:
                a, b = costs[name]
                print(f"  {feature:7} {name:9} {small[name]:4} -> {large[name]:4} bytes"
                      f"  {a:7.2f} -> {b:7.2f} {unit} ({b / a - 1:+.0%})")


def timed(base, tuned):
    subprocess.run(["cc", "-std=gnu11", "-O2", "tests/cpu_features_bench.c", base, tuned, "-o", WORK / "bench"],
                   check=True)
    rows = subprocess.check_output([WORK / "bench"], text=True).split("\n")
    return {name: (float(a), float(b)) for name, a, b in map(str.split, filter(None, rows))}


def counted(base, tuned):
    old, new = functions(base), functions(tuned)
    return {k[5:]: (executed(old[k]), executed(new["tuned_" + k[5:]])) for k in old}


if __name__ == "__main__":
    if platform.machine() == "x86_64":
        flags = Path("/proc/cpuinfo").read_text().split("flags", 1)[1].split("\n")[0].split()
        usable = [f for f, flag in (("popcnt", "popcnt"), ("lzcnt", "abm"), ("bmi1", "bmi1"), ("bmi2", "bmi2"))
                  if flag in flags]
        report("x86_64", usable, timed, "ns")
    report("riscv64", ["zba", "zbb"], counted, "instructions")
    print("\naarch64: bytes of each atomic helper")
    old = functions(save("aarch64", "", "atomics"), 183)
    new = functions(save("aarch64+lse", "", "atomics"), 183)
    for name in old:
        print(f"  lse     {name:9} {len(old[name]):4} -> {len(new[name]):4} bytes")
