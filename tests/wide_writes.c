// Test the packed-word interface independently of the runtime's vector layout.
typedef unsigned long word;
extern word append3(word *, word *, word, _Bool, double);
extern word replace3(word *, word *, word, word, _Bool, double);
extern word append16(word *, word *, word, _Bool);
extern word replace16(word *, word *, word, word, _Bool);
extern word expand(word *, word *, word *);
extern word copy4(word *, word *, word, word);

static word ctx[5], triple[3], wide[16], quads[8] = {23, 45, 67, 89};
static word scratch;
static word reads, pushes, stores, reports, cause, location, fail;

word coil_native_len(word *array) {
    if (*ctx || (array != triple && array != wide && array != quads)) __builtin_trap();
    return array == quads ? 2 : 1;
}

word coil_native_lane_index_wide(word *context, word *array, word index, word width, word *out) {
    word expected = array == triple ? 3 : array == quads ? 4 : 0;
    if (context != ctx || *ctx || !expected || index || width != expected ||
        !out || ((word)out & 7)) __builtin_trap();
    scratch = (word)out;
    ++reads;
    if (fail == 1) {
        *ctx = 2;
        return 0;
    }
    for (word i = 0; i < width; ++i) out[i] = array[i];
    return 1;
}

static word write_tuple(word *context, word *array, word index, const word *words, word width) {
    word expected = array == triple ? 3 : array == wide ? 16 : array == quads ? 4 : 0;
    if (context != ctx || *ctx || !expected || width != expected ||
        index != (array == quads) || !words || ((word)words & 7)) __builtin_trap();
    if (reads && (array == quads || array == wide) && scratch != (word)words)
        __builtin_trap();
    if (fail == 2) {
        *ctx = 2;
        return 0;
    }
    for (word i = 0; i < width; ++i) array[index * width + i] = words[i];
    return 1;
}

word coil_native_lane_push_wide(word *context, word *array, const word *words, word width) {
    ++pushes;
    return write_tuple(context, array, 0, words, width) ? (word)array : 0;
}

word coil_native_lane_store_wide(word *context, word *array, word index, const word *words, word width) {
    ++stores;
    return write_tuple(context, array, index, words, width);
}

word panic(word *context, word reason, word site) {
    if (context != ctx || ++reports != 1 || *ctx != (reason ? 0UL : 2UL)) __builtin_trap();
    *ctx = 2;
    cause = reason;
    location = site;
    return 0;
}

static int failed(word reason, word site, word read, word push, word store) {
    int ok = *ctx == 2 && reports == 1 && cause == reason && location == site &&
             reads == read && pushes == push && stores == store;
    *ctx = reports = reads = pushes = stores = 0;
    return ok;
}

static int matches(word x, word flag) {
    if (wide[0] != x || wide[14] != x || wide[15] != flag) return 0;
    for (word i = 1; i < 14; ++i)
        if (wide[i] != i + 1) return 0;
    return 1;
}

int main(void) {
    union { word bits; double value; } nan = {0x7ff80000deadbeefUL};
    if (append3(ctx, triple, (word)-23, 1, -0.0) ||
        triple[0] != (word)-23 || triple[1] != 1 || triple[2] != (1UL << 63)) return 1;
    if (replace3(ctx, triple, 0, 42, 0, nan.value) ||
        triple[0] != 42 || triple[1] || triple[2] != nan.bits) return 2;
    if (append16(ctx, wide, 99, 1) || !matches(99, 1)) return 3;
    if (replace16(ctx, wide, 0, ~0UL, 0) || !matches(~0UL, 0)) return 4;
    // Store a permutation of the preceding read through the same vector.
    if (copy4(ctx, quads, 0, 1) || quads[4] != 89 || quads[5] != 45 ||
        quads[6] != 23 || quads[7] != 67) return 5;
    if (*ctx || reports || pushes != 2 || stores != 3 || reads != 1) return 6;
    reads = pushes = stores = 0;
    // A three-word read and a sixteen-word push share the larger slot.
    triple[0] = 123;
    triple[1] = 1;
    if (expand(ctx, triple, wide) || !matches(123, 1) || reads != 1 || pushes != 1 ||
        stores || reports || *ctx) return 17;
    reads = pushes = 0;
    if (replace3(ctx, triple, ~0UL, 1, 0, 0) || !failed(5, 1, 0, 0, 0)) return 7;
    if (replace16(ctx, wide, 1, 1, 0) || !failed(5, 3, 0, 0, 0)) return 8;
    if (copy4(ctx, quads, 2, 1) || !failed(5, 4, 0, 0, 0)) return 9;
    if (copy4(ctx, quads, 0, 2) || !failed(5, 5, 1, 0, 0)) return 10;
    fail = 1;
    if (copy4(ctx, quads, 0, 1) || !failed(0, 4, 1, 0, 0)) return 11;
    if (expand(ctx, triple, wide) || !failed(0, 6, 1, 0, 0)) return 18;
    fail = 2;
    if (append3(ctx, triple, 1, 0, 0) || !failed(0, 0, 0, 1, 0)) return 12;
    if (replace3(ctx, triple, 0, 1, 0, 0) || !failed(0, 1, 0, 0, 1)) return 13;
    if (append16(ctx, wide, 1, 0) || !failed(0, 2, 0, 1, 0)) return 14;
    if (replace16(ctx, wide, 0, 1, 0) || !failed(0, 3, 0, 0, 1)) return 15;
    if (copy4(ctx, quads, 0, 1) || !failed(0, 5, 1, 0, 1)) return 16;
    if (expand(ctx, triple, wide) || !failed(0, 7, 1, 1, 0)) return 19;
    return 0;
}
