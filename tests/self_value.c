// Feed known and missing parameter facts to the real integer simplifier.
// The caller retains its Binary operator while resolving both operands.
typedef unsigned long word;
typedef struct { word value, present; } Option;
#if defined(__clang__)
extern Option simplify(word *, word *, word *, word) __asm__("armature::simplify::value");
#else
extern Option simplify(word *, word *, word *, word) __asm__("\"armature::simplify::value\"");
#endif

static word ctx[5], params = 2, nodes = 1, facts = 2;
static word block[] = {2, 0, 2 << 8, (word)&params, (word)&nodes};
static word op[] = {3, 0}, apply[] = {3, 6, 3 << 8, (word)op, 0, 1};
static word values[2], present[2], held, outer, reads, retains, drops, reports, queued, stop;

word coil_native_len(word *array) {
    if (*ctx || (array != &params && array != &nodes && array != &facts)) __builtin_trap();
    return *array;
}

word *coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &nodes || index || held || outer) __builtin_trap();
    return apply;
}

word coil_native_lane_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &facts || index != reads || !held || outer)
        __builtin_trap();
    if (++reads == stop) *ctx = 2;
    ctx[4] = present[index];
    return values[index];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    if (value == (word)apply) {
        if (outer != action) __builtin_trap();
        outer = !action;
    } else if (value == (word)op) {
        if (held != action || (!action && !outer)) __builtin_trap();
        held = !action;
    } else {
        if (!reads || !held || outer) __builtin_trap();
        word i = reads - 1;
        if (!action) {
            if (retains / 2 != i || value != (retains % 2 ? present[i] : values[i]))
                __builtin_trap();
            ++retains;
        } else if (action != 1 || drops++ != i || value != present[i]) __builtin_trap();
    }
    return 0;
}

// Only the literal helper's constant-node fallback allocates a width.
// No test input reaches that arm.
word coil_native_alloc(word a, word b, word c, word d, word e) {
    (void)a; (void)b; (void)c; (void)d; (void)e;
    __builtin_trap();
}
word coil_native_eq(word a, word b, word c) {
    (void)a; (void)b; (void)c;
    __builtin_trap();
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || !*ctx || reason || !held || reports != queued) __builtin_trap();
    ++reports;
    return 0;
}

word queue_cleanup(word *context, word *words, word count) {
    // The literal callee has two slots. The caller reserves a third
    // for its Select match, empty while resolving the Binary operands.
    if (context != ctx || !*ctx || reports != queued + 1 || count != 2 + queued || words[1] ||
        (queued && words[2]) ||
        words[0] != (queued ? (word)op : 0)) __builtin_trap();
    if (++queued == 2) held = 0;
    return 0;
}

// Declaration order of Binary::Eq through Binary::GeU.
static word compare(word tag, word a, word b) {
    long x = (long)a, y = (long)b;
    switch (tag) {
        case 6: return x == y;
        case 7: return x < y;
        case 8: return a < b;
        case 9: return x != y;
        case 10: return x <= y;
        case 11: return a <= b;
        case 12: return x > y;
        case 13: return a > b;
        case 14: return x >= y;
        default: return a >= b;
    }
}

static int check(word expect, word known, word lookups) {
    *ctx = reads = retains = drops = reports = queued = 0;
    Option result = simplify(ctx, block, &facts, 2);
    return result.value != expect || result.present != known || held || outer ||
           reads != lookups || drops != lookups - !!stop || retains != 2 * drops ||
           queued != (stop ? 2UL : 0UL) || reports != queued;
}

int main(void) {
    word cases[] = {0, 1, ~0UL, 1UL << 63, (1UL << 63) - 1};
    for (op[1] = 6; op[1] <= 15; ++op[1]) {
        apply[5] = 0;
        if (check(compare(op[1], 0, 0), 1, 0)) return 1;
        apply[5] = 1;
        present[0] = present[1] = 1;
        for (word i = 0; i < 5; ++i) {
            for (word j = 0; j < 5; ++j) {
                values[0] = cases[i];
                values[1] = cases[j];
                if (check(compare(op[1], values[0], values[1]), 1, 2)) return 2;
            }
        }
        present[1] = 0;
        if (check(0, 0, 2)) return 3;
        present[0] = 0;
        if (check(0, 0, 1)) return 4;
    }
    op[1] = 7;
    present[0] = present[1] = 1;
    for (stop = 1; stop <= 2; ++stop)
        if (check(0, 0, stop)) return 5;
    return 0;
}
