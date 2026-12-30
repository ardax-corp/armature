// The helper owns the choice between packed and boxed vector storage.
// Its second result is valid only on success and until the next call.
typedef unsigned long word;
typedef struct { word lo, hi; } Pair;
extern word choice_or(word *, word *, word);
extern Pair choice(word *, word *, word);
extern word sum_pair(word *, word *, word);
extern double weighted(word *, word *, word);
extern double fraction(word *, word *, word);

static word ctx[5], data[2], calls, fail, reports, cause, retains, drops;
word coil_native_len(word *array) {
    if (*ctx || array != data) __builtin_trap();
    return 1;
}

word coil_native_lane_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != data || index) __builtin_trap();
    ++calls;
    ctx[4] = data[1];
    if (fail) *ctx = 2;
    return data[0];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    if (action == 1) {
        if (retains != 2 || value != data[1] || drops++) __builtin_trap();
    } else if (action || retains >= 2 || value != data[retains++]) __builtin_trap();
    ctx[4] = 123;
    return 0;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || reports++ || (!reason && !*ctx)) __builtin_trap();
    cause = reason;
    *ctx = 2;
    return 0;
}

int main(void) {
    data[0] = 42;
    data[1] = 1;
    Pair p = choice(ctx, data, 0);
    if (retains != 2 || p.lo != 42 || p.hi != 1 || sum_pair(ctx, data, 0) != 43) return 1;
    data[0] = 0xbfe0000000000000UL;
    data[1] = 3;
    if (fraction(ctx, data, 0) != 2.5) return 2;
    data[1] = 0x3fc0000000000000UL;
    data[0] = 257;
    if (weighted(ctx, data, 0) != 0.125) return 3;
    data[0] = 3;
    if (weighted(ctx, data, 0) != -1.0 || reports || calls != 5) return 4;
    if (sum_pair(ctx, data, ~0UL) || cause != 5 || reports != 1 || calls != 5) return 5;
    *ctx = reports = 0;
    fail = 1;
    p = choice(ctx, data, 0);
    if (p.lo || p.hi || cause || reports != 1 || calls != 6 || retains != 2) return 6;
    *ctx = fail = reports = retains = 0;
    data[0] = 123;
    data[1] = 1;
    if (choice_or(ctx, data, 0) != 123 || drops != 1) return 7;
    data[0] = data[1] = retains = drops = 0;
    if (choice_or(ctx, data, 0) != (word)-17 || drops != 1 || reports) return 8;
    return 0;
}
