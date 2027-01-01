// The caller owns the outer vector. Only the detached row gets a temporary owner.
typedef unsigned long word;
extern double weight_at(word *, word *, word, word);
extern word change_at(word *, word *, word, word, double);
extern _Bool flag_at(word *, word *, word, word);
extern word mark_at(word *, word *, word, word, _Bool);

extern word change_field(word *, word *, word, word, double);

static word ctx[5], rows[2], shared[16], copy[16];
static word width, writing, fail, outer, inner, kept, dropped, reports, cleaned;
static word reason, site;
static word table[4], before, unique, field, fetched;
enum { OK, BAD_ROW, ROW_FAILURE, BAD_COLUMN, LANE_FAILURE, FIELD_FAILURE, SHORT_ROW_LIST, FETCH_FAILURE };

word coil_native_len(word *array) {
    if (*ctx) __builtin_trap();
    if (array == rows && field && outer && !fetched) return fail == SHORT_ROW_LIST ? 1 : 2;
    if (array == rows && !writing && !outer) return 2;
    if (array != (writing ? copy : shared) || !outer || kept != writing || dropped)
        __builtin_trap();
    return 1;
}

word coil_native_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || array != rows || i != 1) __builtin_trap();
    if (field) {
        if (!unique || !outer || fetched++) __builtin_trap();
        if (fail == FETCH_FAILURE) *ctx = 2;
        return rows[i];
    }
    if (writing || outer++) __builtin_trap();
    if (fail == ROW_FAILURE) *ctx = 2;
    return rows[i];
}

// Both COW operations can replace the backing array. The write must
// reload slot zero and the row after the second change.
word coil_native_cow_field(word *c, word *object, word slot) {
    if (c != ctx || *ctx || !field || object != table || slot || unique++ ||
        table[3] != (word)&before) __builtin_trap();
    table[3] = (word)&unique;
    if (fail == FIELD_FAILURE) *ctx = 2;
    return (word)object;
}

word coil_native_cow_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || array != (field ? &unique : rows) || !writing || outer++)
        __builtin_trap();
    if (i >= 2 || fail == ROW_FAILURE) {
        *ctx = 2;
        return (word)copy; // A failed helper's non-null result must never be retained.
    }
    if (i != 1 || rows[i] != (word)shared) __builtin_trap();
    for (word k = 0; k < width; ++k) copy[k] = shared[k];
    rows[i] = (word)copy;
    if (field) {
        table[3] = (word)rows;
        return (word)&unique;
    }
    return rows[i];
}

word coil_native_rc(word *c, word value, word action) {
    if (c != ctx || *ctx || !writing || !outer || value != (word)copy ||
        rows[1] != value || action != kept || dropped) __builtin_trap();
    if (field && fetched != 1) __builtin_trap();
    if (!action) ++kept;
    else if (inner) ++dropped;
    else __builtin_trap();
    return 0;
}

word coil_native_lane_index_wide(word *c, word *row, word j, word columns, word *out) {
    if (c != ctx || *ctx || writing || !outer || row != shared || j || columns != width ||
        !out || ((word)out & 7) || inner++) __builtin_trap();
    for (word k = 0; k < width; ++k) out[k] = row[k];
    if (fail == LANE_FAILURE) *ctx = 2;
    return !*ctx;
}

word coil_native_lane_store_wide(word *c, word *row, word j, const word *in, word columns) {
    if (c != ctx || *ctx || !writing || kept != 1 || dropped || row != copy || j ||
        columns != width || !in || ((word)in & 7) || inner++) __builtin_trap();
    if (fail == LANE_FAILURE) {
        *ctx = 2;
        return 0;
    }
    for (word k = 0; k < width; ++k) row[k] = in[k];
    return 1;
}

word panic(word *c, word why, word where) {
    if (c != ctx || *ctx != (why ? 0UL : 2UL) || reports++) __builtin_trap();
    reason = why;
    site = where;
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *c, word *words, word count) {
    if (c != ctx || *ctx != 2 || !writing || reports != 1 || cleaned++ || count != 1 ||
        dropped || words[0] != (kept ? (word)copy : 0)) __builtin_trap();
    return 0;
}

static int check(void) {
    union { word bits; double value; } nan = {0x7ff80000deadbeefUL};
    rows[0] = rows[1] = (word)shared;
    shared[width - 1] = width == 3 ? 1UL << 63 : 1;
    *ctx = outer = inner = kept = dropped = reports = cleaned = reason = site = 0;
    word i = fail == BAD_ROW ? 2 : 1, j = fail == BAD_COLUMN ? ~0UL : 0;
    if (writing) {
        if (width == 3 ? change_at(ctx, rows, i, j, nan.value) : mark_at(ctx, rows, i, j, 0))
            return 0;
    } else if (width == 3) {
        union { double value; word bits; } weight = {weight_at(ctx, rows, i, j)};
        if (weight.bits != (fail ? 0 : shared[2])) return 0;
    } else if (flag_at(ctx, rows, i, j) != !fail) return 0;

    word reached_row = fail != BAD_ROW && fail != ROW_FAILURE;
    word detached = writing && reached_row;
    if (outer != (writing || fail != BAD_ROW) || inner != (!fail || fail == LANE_FAILURE) ||
        kept != detached || dropped != (writing && !fail) ||
        rows[0] != (word)shared || rows[1] != (word)(detached ? copy : shared)) return 0;
    if (reports != !!fail || cleaned != (writing && fail) || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (fail) {
        word bounds = fail == BAD_COLUMN || (!writing && fail == BAD_ROW);
        word expected = (width == 16 ? 4 : 0) + 2 * writing + reached_row;
        if (reason != (bounds ? 5UL : 0UL) || site != expected) return 0;
    }
    if (writing && !fail) {
        if (copy[0] != 1) return 0;
        if (width == 3) return copy[1] == 1 && copy[2] == nan.bits && shared[2] == 1UL << 63;
        for (word k = 1; k < 14; ++k)
            if (copy[k] != k + 1) return 0;
        if (copy[14] || copy[15] || shared[15] != 1) return 0;
    }
    return 1;
}

static int check_field(void) {
    writing = field = 1;
    width = 3;
    table[0] = 2;
    table[2] = 1 << 8;
    table[3] = (word)&before;
    rows[0] = rows[1] = (word)shared;
    *ctx = unique = fetched = outer = inner = kept = dropped = reports = cleaned = reason = site = 0;
    word i = fail == BAD_ROW ? 2 : 1, j = fail == BAD_COLUMN ? ~0UL : 0;
    if (change_field(ctx, table, i, j, -0.5)) return 0;
    word pinned = !fail || fail == BAD_COLUMN || fail == LANE_FAILURE;
    if (unique != 1 || outer != (fail != FIELD_FAILURE) ||
        fetched != (pinned || fail == FETCH_FAILURE) || kept != pinned ||
        inner != (!fail || fail == LANE_FAILURE) || dropped != !fail ||
        reports != !!fail || cleaned != !!fail || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (fail) {
        word expected = fail == FIELD_FAILURE ? 8 : fail == ROW_FAILURE || fail == BAD_ROW ? 10 :
                        pinned ? 13 : 12;
        return reason == (fail == SHORT_ROW_LIST || fail == BAD_COLUMN ? 5UL : 0UL) &&
               site == expected;
    }
    return rows[0] == (word)shared && rows[1] == (word)copy && copy[0] == 1 && copy[1] == 1 &&
           copy[2] == 0xbfe0000000000000UL;
}

int main(void) {
    for (width = 3; width <= 16; width += 13)
        for (writing = 0; writing <= 1; ++writing)
            for (fail = OK; fail <= LANE_FAILURE; ++fail)
                if (!check()) return 1 + (width == 16 ? 10 : 0) + 5 * writing + fail;
    for (fail = OK; fail <= FETCH_FAILURE; ++fail)
        if (!check_field()) return 21 + fail;
    return 0;
}
