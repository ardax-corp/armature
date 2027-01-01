// The runtime copies a flat array of scalar words and returns one handle.
typedef unsigned long word;
extern word *make3(word *, word, _Bool, double);
extern word *make16(word *, word, _Bool, double);
extern word *empty3(word *);

static word ctx[5], result[32], fixture, fail, allocations, retains, reports;

word coil_native_alloc(word *context, word kind, const word *words, word count, word extra) {
    word width = fixture == 1 ? 16 : 3;
    word expected = fixture == 2 ? 0 : width * 2;
    if (context != ctx || *ctx || allocations++ || kind != 9 || extra != width ||
        count != expected || !!words != !!count || ((word)words & 7)) __builtin_trap();
    for (word i = 0; i < count; ++i) result[i] = words[i];
    // Even a non-null placeholder must not be retained after a failed allocation.
    if (fail) *ctx = 2;
    return (word)result;
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx || !allocations || action || value != (word)result || retains++)
        __builtin_trap();
    return 0;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || *ctx != 2 || reason || site != fixture || reports++) __builtin_trap();
    return 0;
}

int main(void) {
    union { word bits; double value; } nan = {0x7ff80000deadbeefUL};
    const word half = 0xbfe0000000000000UL;
    for (fail = 0; fail <= 1; ++fail) {
        for (fixture = 0; fixture < 3; ++fixture) {
            *ctx = allocations = retains = reports = 0;
            word *out;
            if (fixture == 0) {
                out = make3(ctx, (word)-23, 1, -0.0);
                if (result[0] != (word)-23 || result[1] != 1 || result[2] != (1UL << 63) ||
                    result[3] != (word)-23 || result[4] || result[5] != half) return 1;
            } else if (fixture == 1) {
                out = make16(ctx, (word)ctx, 0, nan.value);
                if (result[0] != (word)ctx || result[14] || result[15] != nan.bits ||
                    result[29] != (word)ctx || result[30] != 1 || result[31] != half) return 2;
                for (word i = 1; i <= 13; ++i)
                    if (result[i] != i + 1 || result[29 - i] != i + 1) return 3;
            } else {
                out = empty3(ctx);
            }
            if (out != (fail ? 0 : result) || allocations != 1 || retains != !fail ||
                reports != fail || *ctx != 2 * fail) return 4;
        }
    }
    return 0;
}
