// Re-emit RV64 control flow on any host and decode the patched instructions.
// Code offsets are signed. Use a small buffer even for distant destinations.
#include "self_code.h"

extern _Bool patch(word *, word *, word, word) RV("patch");
extern _Bool resolve(word *, word *, word, word) RV("resolve");

enum { SITE = 4, BNE = 0x01f51063 }; // bne a0, t6, +0

static void prepare(void) {
    reset();
    length = 12;
    for (word i = 0; i < length; ++i) bytes[i] = 0xaa;
    for (word i = 0; i < 4; ++i) bytes[SITE + i] = (BNE >> (i * 8)) & 255;
}

static int check(long delta, int branch) {
    prepare();
    word dest = SITE + delta;
    if (branch ? !resolve(context, code, SITE, dest) : !patch(context, code, SITE, dest))
        return 0;
    if (*context || panics || stores != 4 || reads != (branch ? 4UL : 0UL) ||
        instruction(0) != 0xaaaaaaaa || instruction(8) != 0xaaaaaaaa)
        return 0;
    word insn = instruction(SITE);
    if (branch) {
        if ((insn & 0x01fff07f) != BNE) return 0;
        long displacement = ((insn >> 8 & 15) << 1) | ((insn >> 25 & 63) << 5) |
                            ((insn >> 7 & 1) << 11);
        return displacement - (insn >> 31 ? 4096 : 0) == delta;
    }
    if ((insn & 0xfff) != 0x6f) return 0; // jal zero
    long displacement = ((insn >> 21 & 1023) << 1) | ((insn >> 20 & 1) << 11) |
                        ((insn >> 12 & 255) << 12);
    return displacement - (insn >> 31 ? 1048576 : 0) == delta;
}

int main(void) {
    for (long d = -4096; d < 4096; d += 4)
        if (!check(d, 1)) return 1;
    // Sweep every high part, then every low part across the sign boundary.
    for (long d = -1048576; d < 1048576; d += 4096)
        if (!check(d, 0) || !check(d + 4092, 0)) return 2;
    for (long d = -4096; d < 4096; d += 4)
        if (!check(d, 0)) return 3;

    for (int branch = 0; branch <= 1; ++branch) {
        _Bool (*apply)(word *, word *, word, word) = branch ? resolve : patch;
        long limit = branch ? 4096 : 1048576;
        prepare();
        if (apply(context, code, SITE, SITE - limit - 4) ||
            apply(context, code, SITE, SITE + limit) ||
            apply(context, code, SITE + 2, SITE + 6) ||
            apply(context, code, SITE, SITE + 2) ||
            apply(context, code, SITE + 1, SITE) ||
            unique || reads || stores || panics || *context) return 4;
    }

    // A second layout can shorten a backward branch to a forward one.
    prepare();
    if (!resolve(context, code, SITE, SITE - 4) ||
        !resolve(context, code, SITE, SITE + 4) ||
        instruction(SITE) != (BNE | 0x200)) return 7;

    // A truncated JAL writes its available prefix. A conditional patch
    // must finish reading the existing instruction before mutating it.
    for (word available = 0; available < 4; ++available) {
        prepare();
        length = SITE + available;
        if (patch(context, code, SITE, SITE) || stores != available || reads ||
            cause != 5 || panics != 2 || !*context) return 5;
        for (word i = 0; i < available; ++i)
            if (bytes[SITE + i] != (i ? 0UL : 0x6fUL)) return 5;
        prepare();
        length = SITE + available;
        if (resolve(context, code, SITE, SITE) || stores || reads != available ||
            cause != 5 || !panics || !*context) return 6;
    }
    return 0;
}
