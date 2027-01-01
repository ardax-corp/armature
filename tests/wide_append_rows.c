// A detached row stays borrowed until the append. No temporary owner,
// release or deferred cleanup is required on any path.
typedef unsigned long word;
extern word append_at(word *, word *, word, double);
extern word append_field(word *, word *, word, double);
extern word append_pair_at(word *, word *, word, word);

enum { DIRECT, FIELD, PAIR };
enum { OK, NEGATIVE, TOO_LARGE, ROW_FAILURE, PUSH_FAILURE,
       FIELD_FAILURE, BAD_FIELD, BAD_RELOAD, SHORT_LIST, FETCH_FAILURE };

static word ctx[5], table[4], before, unique, rows[2], shared[3], copy[6];
static word mode, fail, fields, detached, lengths, fetched, pushes, reports;
static word reason, site;
static const word payload = 0x7ff80000deadbeefUL;

word coil_native_cow_field(word *c, word *object, word slot) {
    if (c != ctx || *ctx || mode != FIELD || object != table || slot || fields++ ||
        table[3] != (word)&before) __builtin_trap();
    table[3] = (word)&unique;
    if (fail == FIELD_FAILURE) *ctx = 2;
    if (fail == BAD_FIELD) table[2] = 0;
    return (word)object;
}

word coil_native_cow_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || detached++ || fields != (mode == FIELD) ||
        array != (mode == FIELD ? &unique : rows)) __builtin_trap();
    if (i >= 2 || fail == ROW_FAILURE) {
        *ctx = 2;
        return (word)copy; // Even a plausible result must not reach push.
    }
    if (i != 1 || rows[1] != (word)shared) __builtin_trap();
    for (word k = 0; k < 3; ++k) copy[k] = shared[k];
    rows[1] = (word)copy;
    if (mode == FIELD) {
        // Force the caller to reload both the outer vector and its element.
        table[3] = (word)rows;
        if (fail == BAD_RELOAD) table[2] = 0;
        return (word)&unique;
    }
    return rows[1];
}

word coil_native_len(word *array) {
    if (*ctx || mode != FIELD || array != rows || !detached || lengths++) __builtin_trap();
    return fail == SHORT_LIST ? 1 : 2;
}

word coil_native_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || array != rows || !lengths || i != 1 || fetched++) __builtin_trap();
    if (fail == FETCH_FAILURE) *ctx = 2;
    return rows[i];
}

static word push(word *c, word *row, word x, word y, word z) {
    if (c != ctx || *ctx || !detached || fetched != (mode == FIELD) ||
        row != copy || rows[1] != (word)row || pushes++) __builtin_trap();
    if (fail == PUSH_FAILURE) *ctx = 2;
    else {
        word n = mode == PAIR ? 2 : 3;
        row[n] = x;
        row[n + 1] = y;
        if (n == 3) row[n + 2] = z;
    }
    return (word)row;
}

word coil_native_lane_push_wide(word *c, word *row, const word *in, word width) {
    if (mode == PAIR || width != 3 || !in || ((word)in & 7)) __builtin_trap();
    return push(c, row, in[0], in[1], in[2]);
}

word coil_native_lane_push(word *c, word *row, word x, word y, word tag, word data, word unit) {
    if (mode != PAIR || tag || data || unit) __builtin_trap();
    return push(c, row, x, y, 0);
}

word panic(word *c, word why, word where) {
    word local = fail == BAD_FIELD || fail == BAD_RELOAD || fail == SHORT_LIST;
    if (c != ctx || *ctx != (local ? 0UL : 2UL) || reports++) __builtin_trap();
    reason = why;
    site = where;
    *ctx = 2;
    return 0;
}

static int check(void) {
    *ctx = fields = detached = lengths = fetched = pushes = reports = reason = site = 0;
    table[0] = 2;
    table[2] = 1 << 8;
    table[3] = (word)&before;
    rows[0] = rows[1] = (word)shared;
    shared[0] = 12;
    shared[1] = shared[2] = 0;
    for (word k = 0; k < 6; ++k) copy[k] = 0;
    word i = fail == NEGATIVE ? ~0UL : fail == TOO_LARGE ? 2 : 1;
    union { word bits; double value; } nan = {payload};
    if (mode == FIELD ? append_field(ctx, table, i, nan.value) :
        mode == PAIR ? append_pair_at(ctx, rows, i, payload) :
                       append_at(ctx, rows, i, nan.value)) return 0;

    word outer = fail != FIELD_FAILURE && fail != BAD_FIELD;
    word copied = outer && fail != NEGATIVE && fail != TOO_LARGE && fail != ROW_FAILURE;
    word reload = mode == FIELD && copied && fail != BAD_RELOAD;
    if (fields != (mode == FIELD) || detached != outer || lengths != reload ||
        fetched != (reload && fail != SHORT_LIST) || pushes != (!fail || fail == PUSH_FAILURE) ||
        reports != !!fail || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (rows[0] != (word)shared || rows[1] != (word)(copied ? copy : shared) ||
        shared[0] != 12 || shared[1] || shared[2] || copy[0] != (copied ? 12UL : 0UL) || copy[1])
        return 0;
    if (fail) {
        word expected = mode == FIELD ?
            (fail == FIELD_FAILURE ? 2 : fail == BAD_FIELD ? 3 : !copied ? 4 :
             fail == BAD_RELOAD ? 5 : fail == PUSH_FAILURE ? 7 : 6) :
            (mode == PAIR ? 8 : 0) + pushes;
        return reason == (fail == SHORT_LIST ? 5UL : 0UL) && site == expected &&
               !copy[2] && !copy[3] && !copy[4] && !copy[5];
    }
    if (mode == PAIR) return copy[2] == 1 && copy[3] == payload;
    return !copy[2] && copy[3] == 1 && copy[4] == 1 && copy[5] == payload;
}

int main(void) {
    for (mode = DIRECT; mode <= PAIR; ++mode)
        for (fail = OK; fail <= (mode == FIELD ? FETCH_FAILURE : PUSH_FAILURE); ++fail)
            if (!check()) return 1 + 10 * mode + fail;
    return 0;
}
