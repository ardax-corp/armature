// Force each keep of the same input to return a different compact string.
typedef unsigned long word;
extern word fill(word *, word *, word, word, word *);
enum { OK, DETACH, BOUNDS, STORE };
static word ctx[5], rows, row, input, refs[16], fail;
static word kept, detached, lengths, stores, drops, reports, queued;

word coil_native_rc(word *c, word *p, word action) {
    if (c != ctx || *ctx || action > 1) __builtin_trap();
    if (!action && p == &input) {
        if (input != 1 || kept >= 16) __builtin_trap();
        ++input;
    } else if (!action) {
        if (p != &row || !detached || row++) __builtin_trap();
    } else {
        if (!stores || drops > 16 || p != (drops ? &refs[drops - 1] : &row))
            __builtin_trap();
        --*p;
        ++drops;
    }
    return 0;
}

word coil_native_host(word *c, word id, word layout, const word *args, word n) {
    if (c != ctx || *ctx || id != 245 || layout || n != 1 || args[0] != (word)&input ||
        input != 2 || kept >= 16 || refs[kept]++) __builtin_trap();
    --input;
    return (word)&refs[kept++];
}

word coil_native_cow_index(word *c, word *outer, word i) {
    if (c != ctx || *ctx || outer != &rows || i != 1 || kept != 16 || detached++)
        __builtin_trap();
    if (fail == DETACH) *ctx = 2;
    return (word)&row;
}

word coil_native_len(word *p) {
    if (*ctx || p != &row || row != 1 || lengths++) __builtin_trap();
    return 1;
}

word coil_native_lane_store_wide(word *c, word *p, word j, const word *in, word width) {
    if (c != ctx || *ctx || p != &row || row != 1 || j || !lengths || stores++ ||
        width != 0x110 || in[16] != 0xffff || in[17] || in[18]) __builtin_trap();
    for (word k = 0; k < 16; ++k) {
        if (in[k] != (word)&refs[k] || refs[k] != 1) __builtin_trap();
        if (!fail) ++refs[k];
    }
    if (fail == STORE) *ctx = 2;
    return !fail;
}

word panic(word *c, word why, word site) {
    if (c != ctx || *ctx != (fail == BOUNDS ? 0UL : 2UL) || reports++ ||
        why != (fail == BOUNDS ? 5UL : 0UL) || site != (fail != DETACH)) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *c, const word *words, word n) {
    if (c != ctx || *ctx != 2 || !reports || queued++ || n != 17 || drops ||
        words[0] != (fail == DETACH ? 0 : (word)&row)) __builtin_trap();
    if (words[0]) --row;
    for (word k = 0; k < 16; ++k)
        if (words[k + 1] != (word)&refs[k] || refs[k]-- != 1) __builtin_trap();
    return 0;
}

int main(void) {
    for (fail = OK; fail <= STORE; ++fail) {
        *ctx = kept = detached = lengths = stores = drops = reports = queued = 0;
        input = 1;
        if (fill(ctx, &rows, 1, fail == BOUNDS, &input) || input != 1 || row ||
            kept != 16 || !detached || lengths != (fail != DETACH) ||
            stores != (!fail || fail == STORE) || drops != (fail ? 0UL : 17UL) ||
            reports != !!fail || queued != !!fail || *ctx != (fail ? 2UL : 0UL))
            return 1 + fail;
        for (word k = 0; k < 16; ++k) {
            if (refs[k] != !fail) return 10 + k;
            refs[k] = 0;
        }
    }
    return 0;
}
