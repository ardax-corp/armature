"""Compare the emitted unsigned I128 loop against independent integer division."""
import random
import subprocess
import sys
from pathlib import Path


def cases():
    rng = random.Random(91673)
    # Vary the divisor width so that large quotients and both word
    # boundaries are common. A uniform 128-bit divisor rarely does this.
    for i in range(512):
        a = rng.getrandbits(128)
        b = rng.getrandbits(1 + i % 128)
        q, rem = divmod(a, b) if b else ((1 << 128) - 1, a)
        yield [value >> shift & ((1 << 64) - 1)
               for value in (a, b, q, rem) for shift in (0, 64)]


def main(arch, binary, obj):
    # The target needs no libc, compiler-provided I128 division or sysroot.
    source = Path(binary + ".c")
    with source.open("w") as out:
        out.write("""typedef unsigned long long Word;
extern void wide_divmod(Word *, const Word *, const Word *);
_Alignas(16) static const Word cases[][8] = {
""")
        for row in cases():
            out.write("    {" + ", ".join(f"{x:#x}ULL" for x in row) + "},\n")
        out.write("""};
int main(void) {
    _Alignas(16) Word result[4];
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const Word *row = cases[i];
        wide_divmod(result, row, row + 2);
        for (unsigned j = 0; j < 4; ++j)
            if (result[j] != row[4 + j]) return 1 + j;
    }
    return 0;
}
""")
    subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, source, obj],
                   check=True, timeout=60)


if __name__ == "__main__":
    main(*sys.argv[1:])
