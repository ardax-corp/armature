// Runtime ABI edge cases that well-typed Coil programs cannot construct.
typedef unsigned long word;
extern word coordinate(word, const word *);
extern double ordinate(word, const word *);
extern _Bool enabled(word, const word *);

extern double pick(word *, const word *, word);

static word failures, last, context[1], cause, inner;
word coil_native_len(word array) {
    if (array != 123) __builtin_trap();
    return 0;
}
word coil_native_index(word ctx, word array, word index) {
    (void)ctx;
    (void)array;
    (void)index;
    __builtin_trap();
}
word product_bail(word ctx, word reason, word site) {
    if (ctx == (word)context) {
        if (!*context) {
            cause = reason;
            inner = site;
            *context = 2;
        } else if (reason != 0) __builtin_trap();
    } else if (ctx != 42 || reason != 0) __builtin_trap();
    failures++;
    last = site;
    return 0;
}

int main(void) {
    // Two inline words, then an instance with nine out-of-line slots.
    word point[] = {2, 0, 2 << 8, 77, 0x3fc0000000000000UL};
    word slots[] = {(word)point, 0, 0, 0, 0, 0, 0, 0, 257};
    word series[] = {2, 0, 1, (word)slots, 9};
    if (coordinate(42, point) != 77 || ordinate(42, series) != 0.125 ||
        !enabled(42, series)) return 1;
    slots[8] = 3;
    if (enabled(42, series) || failures) return 2;
    if (coordinate(42, 0) || failures != 1 || last != 0) return 3;
    word wrong[] = {1};
    if (coordinate(42, wrong) || failures != 2 || last != 0) return 4;
    point[2] = 2;
    if (coordinate(42, point) || failures != 3 || last != 0) return 5;
    point[2] = 1 << 8;
    if (ordinate(42, series) != 0.0 || failures != 4 || last != 2) return 6;
    series[4] = 8;
    if (enabled(42, series) || failures != 5 || last != 3) return 7;
    series[4] = 0;
    series[3] = 0;
    if (ordinate(42, series) != 0.0 || failures != 6 || last != 1) return 8;
    // A bounds panic in element unwinds through pick. Keep its reason
    // and append the caller site, even when the caller returns a double.
    series[3] = (word)slots;
    series[4] = 9;
    slots[1] = 123;
    if (pick(context, series, 0) != 0.0 || failures != 8 || cause != 5 ||
        inner != 5 || last != 7) return 9;
    return 0;
}
