// The helper writes full words to its caller's buffer, not the pair return slot.
typedef unsigned long word;
extern double weight3(word *, word *, word);
extern word mix4(word *, word *, word, word);
extern _Bool flag16(word *, word *, word);

static word ctx[5], triples[6], quads[8], flags[32];
static word reads, fail_at, reports, cause, location;

word coil_native_len(word *array) {
    if (*ctx || (array != triples && array != quads && array != flags))
        __builtin_trap();
    return 2;
}

word coil_native_lane_index_wide(word *context, word *array, word index, word width, word *out) {
    word expected = array == triples ? 3 : array == quads ? 4 : array == flags ? 16 : 0;
    if (context != ctx || *ctx || index >= 2 || !expected || width != expected ||
        !out || ((word)out & 7)) __builtin_trap();
    ctx[4] = 123;
    if (++reads == fail_at) {
        *ctx = 2;
        return 0;
    }
    for (word i = 0; i < width; ++i) out[i] = array[index * width + i];
    return 1;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || ++reports != 1 || *ctx != (reason ? 0UL : 2UL)) __builtin_trap();
    *ctx = 2;
    cause = reason;
    location = site;
    return 0;
}

static int failed(word reason, word site, word count) {
    int ok = *ctx == 2 && reports == 1 && cause == reason && location == site && reads == count;
    *ctx = reports = reads = fail_at = 0;
    return ok;
}

int main(void) {
    triples[0] = (word)-23;
    triples[1] = 3;
    triples[4] = 257;
    triples[5] = 1UL << 63;
    if (weight3(ctx, triples, 0) != -23.0) return 1;
    union { double x; word bits; } value = {weight3(ctx, triples, 1)};
    if (value.bits != 1UL << 63) return 2;
    flags[15] = 255;
    flags[31] = 257;
    if (flag16(ctx, flags, 0) || !flag16(ctx, flags, 1)) return 3;
    if (*ctx || reports || reads != 4) return 4;

    // Exercise every word separately. The second read must leave all four
    // earlier words intact even if both reads reuse the same stack buffer.
    for (word i = 0; i < 8; ++i) {
        word bit = 1UL << (i * 9);
        quads[i] = bit;
        if (mix4(ctx, quads, 0, 1) != bit) return 5;
        quads[i] = 0;
    }
    if (*ctx || reports || reads != 20) return 6;
    reads = 0;
    if (weight3(ctx, triples, ~0UL) != 0.0 || !failed(5, 0, 0)) return 7;
    if (mix4(ctx, quads, 2, 0) || !failed(5, 1, 0)) return 8;
    if (mix4(ctx, quads, 1, 2) || !failed(5, 2, 1)) return 9;
    if (flag16(ctx, flags, 2) || !failed(5, 3, 0)) return 10;
    fail_at = 1;
    if (mix4(ctx, quads, 0, 1) || !failed(0, 1, 1)) return 11;
    fail_at = 2;
    if (mix4(ctx, quads, 0, 1) || !failed(0, 2, 2)) return 12;
    fail_at = 1;
    if (flag16(ctx, flags, 1) || !failed(0, 3, 1)) return 13;
    return 0;
}
