// Runtime ABI edge cases that well-typed Coil programs cannot construct.
typedef unsigned long word;
extern word coordinate(word, const word *);
extern double ordinate(word, const word *);
extern _Bool enabled(word, const word *);

extern word set_x(word, word *, word);
extern double set_y(word, word *, double);
extern _Bool set_active(word, word *, _Bool);
extern word set_origin_x(word, word *, word);
extern double pick(word *, const word *, word);

typedef struct { word x; double y; } IF;
typedef struct { double y; word x; } FI;
typedef struct { double a, b; } FF;
typedef struct { word value, active; } IB;
extern IF point_words(word *, const word *);
extern FI flipped_words(word *, const word *);
extern FF both_scaled(word *, const word *);
extern double point_sum(word *, const word *);
extern IB active_words(word *, const word *);
extern word active_or(word *, const word *, word);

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

    // Write full slot words, preserving F64 bits and canonicalizing Bool.
    point[2] = 2 << 8;
    if (set_x(42, point, ~0UL) != 77 || point[3] != ~0UL) return 10;
    if (set_y(42, point, -0.0) != 0.125 || point[4] != 1UL << 63) return 11;
    slots[8] = 257;
    if (!set_active(42, series, 0) || slots[8] != 0) return 12;
    if (set_active(42, series, 1) || slots[8] != 1) return 13;
    if (set_origin_x(42, series, 80) || point[3] != 80 || failures != 8) return 14;
    // Enums can be read but must never take an instance store.
    point[0] = 3;
    if (coordinate(42, point) != 80 || set_x(42, point, 0) ||
        point[3] != 80 || failures != 9 || last != 10) return 15;
    if (set_origin_x(42, series, 0) || point[3] != 80 ||
        failures != 10 || last != 16) return 16;
    point[0] = 2;
    point[2] = 0;
    if (set_origin_x(42, series, 1) || point[3] != 80 ||
        failures != 11 || last != 16) return 17;
    slots[0] = 0;
    if (set_origin_x(42, series, 1) || failures != 12 || last != 16) return 18;
    *context = 0;
    point[2] = 2 << 8;
    point[3] = (word)-7;
    point[4] = 0x3fc0000000000000UL;
    IF pair = point_words(context, point);
    FI reverse = flipped_words(context, point);
    FF scaled = both_scaled(context, point);
    if (pair.x != (word)-7 || pair.y != 0.125 || reverse.x != pair.x ||
        reverse.y != pair.y || scaled.a != pair.y || scaled.b != -7.0 ||
        point_sum(context, point) != -6.875) return 19;
    slots[2] = 37;
    slots[8] = 257;
    IB flags = active_words(context, series);
    if (flags.value != 37 || flags.active != 1 || active_or(context, series, 91) != 37) return 20;
    slots[8] = 3;
    if (active_words(context, series).active || active_or(context, series, 91) != 91) return 21;

    // A short object fails before either field escapes. Every caller
    // must recheck the context before it consumes a placeholder.
    point[2] = 1 << 8;
    pair = point_words(context, point);
    if (pair.x || pair.y != 0 || failures != 13 || !*context) return 22;
    *context = 0;
    reverse = flipped_words(context, point);
    if (reverse.x || reverse.y != 0 || failures != 15 || inner == last) return 23;
    *context = 0;
    scaled = both_scaled(context, point);
    if (scaled.a != 0 || scaled.b != 0 || failures != 18 || inner == last) return 24;
    *context = 0;
    series[4] = 8;
    if (active_or(context, series, 91) || failures != 20 || inner == last) return 25;
    return 0;
}
