// Alternate between two objects while changing the result register classes.
typedef unsigned long word;
extern double point_sum(word *, const word *);
extern word active_or(word *, const word *, word);

static word context[1], frames, sites[4];

static word record(word *ctx, word reason, word site) {
    if (ctx != context || reason || frames >= 4 || *ctx != (frames ? 2UL : 0UL))
        __builtin_trap();
    *ctx = 2;
    sites[frames++] = site;
    return 0;
}

// Keep the two independent site tables distinguishable, even at site zero.
word provider_bail(word *ctx, word reason, word site) {
    if (site >= 4) __builtin_trap();
    return record(ctx, reason, site);
}

word product_bail(word *ctx, word reason, word site) {
    if (site >= 3) __builtin_trap();
    return record(ctx, reason, site + 4);
}

// Both Boolean fields occupy full words when returned together. A single
// Boolean result uses the scalar calling convention.
typedef struct { double value; word flag; } flagged;
extern flagged number_flag(word *, double, _Bool);
extern _Bool check_flags(word *, _Bool, _Bool);
extern word distance(word *, word, word);

static int check_scalars(void) {
    for (word x = 0; x < 2; x++) {
        flagged pair = number_flag(context, -3.125, x);
        if (pair.value != -3.125 || pair.flag != x) return 6;
        for (word y = 0; y < 2; y++)
            if (check_flags(context, x, y) != (y && !x)) return 7;
    }
    word a = 0x8000000000000001UL, b = 0x7ffffffffffffff0UL;
    if (distance(context, a, b) != (a ^ b) || frames || *context) return 8;
    return 0;
}

int main(void) {
    int failure = check_scalars();
    if (failure) return failure;
    word point[] = {2, 0, 2 << 8, (word)-7, 0x3fc0000000000000UL};
    word slots[] = {(word)point, 0, 37, 0, 0, 0, 0, 0, 257};
    word series[] = {2, 0, 1, (word)slots, 9};
    // (int, float) -> (float, int) -> (float, float) -> float
    if (point_sum(context, point) != -6.875) return 1;
    if (active_or(context, series, 91) != 37) return 2;
    slots[8] = 3;
    if (active_or(context, series, 91) != 91 || frames || *context) return 3;

    // A truncated point unwinds through point_words, flipped_words,
    // both_scaled and point_sum, in that order.
    point[2] = 1 << 8;
    if (point_sum(context, point) != 0.0 || *context != 2 || frames != 4 ||
        sites[0] != 0 || sites[1] != 4 || sites[2] != 1 || sites[3] != 5) return 4;
    *context = frames = 0;
    series[4] = 8;
    // The failed Boolean read must not let active_or return its fallback.
    if (active_or(context, series, 91) || *context != 2 || frames != 2 ||
        sites[0] != 3 || sites[1] != 6) return 5;
    return 0;
}
