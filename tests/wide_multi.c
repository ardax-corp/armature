// Each keep consumes an independent temporary. Even equal inputs can
// return distinct compact handles that must survive a failed mutation.
typedef unsigned long word;
extern word set_pair(word *, word *, word, word, word *, word *);
extern word set_twice(word *, word *, word, word, word *);

enum { OK, BAD_ROW, ROW_FAILURE, BAD_COLUMN, STORE_FAILURE,
       FIELD_FAILURE, BAD_FIELD, BAD_RELOAD, SHORT_LIST, FETCH_FAILURE };
static word ctx[5], table[4], before, unique, rows[2], shared[3], copy[3];
enum { LEFT, RIGHT, FIRST, SECOND, COMPACT_A, COMPACT_B, STRINGS };
static word refs[STRINGS], *source[2], *prepared[2], field, fail;
static word retained, keeps, fields, cows, lists, fetched, held, lengths, stores;
static word row_drop, text_drop, reports, cleaned;

word coil_native_rc(word *c, word *value, word action) {
    if (c != ctx || *ctx || action > 1) __builtin_trap();
    if (!action && retained < 2) {
        if (retained != keeps || value != source[retained] || !*value) __builtin_trap();
        ++retained;
        ++*value;
    } else if (!action) {
        if (value != copy || !cows || fetched != field || held++) __builtin_trap();
    } else if (value == copy) {
        if (!held || !stores || row_drop++) __builtin_trap();
    } else {
        if (!row_drop || text_drop >= 2 || value != prepared[text_drop] || !*value)
            __builtin_trap();
        ++text_drop;
        --*value;
    }
    return 0;
}

word coil_native_host(word *c, word id, word layout, const word *args, word n) {
    if (c != ctx || *ctx || id != 245 || layout || n != 1 || keeps >= 2 ||
        retained != keeps + 1 || args[0] != (word)source[keeps] || *source[keeps] < 2)
        __builtin_trap();
    word k = keeps++;
    if (prepared[k] != source[k]) {
        --*source[k];
        ++*prepared[k];
    }
    return (word)prepared[k];
}

word coil_native_cow_field(word *c, word *object, word slot) {
    if (c != ctx || *ctx || !field || keeps != 2 || object != table || slot ||
        table[3] != (word)&before || fields++) __builtin_trap();
    table[3] = (word)&unique;
    if (fail == FIELD_FAILURE) *ctx = 2;
    if (fail == BAD_FIELD) table[2] = 0;
    return (word)object;
}

word coil_native_cow_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || keeps != 2 || fields != field || cows++ ||
        array != (field ? &unique : rows)) __builtin_trap();
    if (i >= 2 || fail == ROW_FAILURE) {
        *ctx = 2;
        return (word)copy;
    }
    if (i != 1 || rows[i] != (word)shared) __builtin_trap();
    for (word k = 0; k < 3; ++k) copy[k] = shared[k];
    ++refs[LEFT];
    ++refs[RIGHT];
    rows[i] = (word)copy;
    if (field) {
        // Require a reload after detachment, even if the helper returns a handle.
        table[3] = (word)rows;
        if (fail == BAD_RELOAD) table[2] = 0;
        return (word)&unique;
    }
    return rows[i];
}

word coil_native_len(word *array) {
    if (*ctx) __builtin_trap();
    if (array == rows) {
        if (!field || !cows || lists++) __builtin_trap();
        return fail == SHORT_LIST ? 1 : 2;
    }
    if (array != copy || !held || lengths++) __builtin_trap();
    return 1;
}

word coil_native_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || array != rows || !lists || i != 1 || fetched++) __builtin_trap();
    if (fail == FETCH_FAILURE) *ctx = 2;
    return rows[i];
}

word coil_native_lane_store_wide(word *c, word *row, word j, const word *in, word width) {
    if (c != ctx || *ctx || row != copy || j || !lengths || stores++ || width != 0x103 ||
        !in || ((word)in & 7) || in[0] != (word)prepared[0] || in[1] != 1 ||
        in[2] != (word)prepared[1] || in[3] != 5 || in[4] || in[5] ||
        !*prepared[0] || !*prepared[1] || row[0] != (word)&refs[LEFT] ||
        row[2] != (word)&refs[RIGHT]) __builtin_trap();
    if (fail == STORE_FAILURE) {
        *ctx = 2;
        return 0;
    }
    ++*prepared[0];
    ++*prepared[1];
    --refs[LEFT];
    --refs[RIGHT];
    for (word k = 0; k < 3; ++k) row[k] = in[k];
    return 1;
}

word panic(word *c, word why, word where) {
    word bounds = fail == SHORT_LIST || fail == BAD_COLUMN;
    word local = bounds || fail == BAD_FIELD || fail == BAD_RELOAD;
    word inner = fail == BAD_COLUMN || fail == STORE_FAILURE;
    word site = !field ? inner : fail == FIELD_FAILURE ? 2 : fail == BAD_FIELD ? 3 :
                fail == BAD_ROW || fail == ROW_FAILURE ? 4 : fail == BAD_RELOAD ? 5 :
                inner ? 7 : 6;
    if (c != ctx || *ctx != (local ? 0UL : 2UL) || reports++ ||
        why != (bounds ? 5UL : 0UL) || where != site) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *c, const word *words, word n) {
    if (c != ctx || *ctx != 2 || !reports || cleaned++ || n != 3 ||
        row_drop || text_drop || words[0] != (held ? (word)copy : 0) ||
        words[1] != (word)prepared[0] || words[2] != (word)prepared[1]) __builtin_trap();
    --*prepared[0];
    --*prepared[1];
    return 0;
}

static int check(word alias, word shrink) {
    *ctx = retained = keeps = fields = cows = lists = fetched = held = lengths = stores = 0;
    row_drop = text_drop = reports = cleaned = 0;
    table[0] = 2;
    table[2] = 1 << 8;
    table[3] = (word)&before;
    rows[0] = rows[1] = (word)shared;
    shared[0] = (word)&refs[LEFT];
    shared[1] = 10;
    shared[2] = (word)&refs[RIGHT];
    // Separate inputs, swapped existing fields, or two loans of one string.
    source[0] = &refs[(alias & 1) ? RIGHT : FIRST];
    source[1] = (field || (alias & 2)) ? source[0] : &refs[(alias & 1) ? LEFT : SECOND];
    for (word k = 0; k < STRINGS; ++k) refs[k] = k == LEFT || k == RIGHT;
    ++*source[0];
    if (!field) ++*source[1];
    for (word k = 0; k < 2; ++k)
        prepared[k] = (shrink & (1UL << k)) ? &refs[COMPACT_A + k] : source[k];

    word i = fail == BAD_ROW ? 2 : 1, j = fail == BAD_COLUMN ? ~0UL : 0;
    word result = field ? set_twice(ctx, table, i, j, source[0]) :
                          set_pair(ctx, rows, i, j, source[0], source[1]);

    word cow = fail != FIELD_FAILURE && fail != BAD_FIELD;
    word copied = cow && fail != BAD_ROW && fail != ROW_FAILURE;
    word list = field && copied && fail != BAD_RELOAD;
    word indexed = !fail || fail == STORE_FAILURE || fail == BAD_COLUMN;
    if (result || retained != 2 || keeps != 2 || fields != field || cows != cow ||
        lists != list || fetched != (list && fail != SHORT_LIST) || held != indexed ||
        lengths != indexed || stores != (!fail || fail == STORE_FAILURE) ||
        row_drop != !fail || text_drop != (fail ? 0UL : 2UL) || reports != !!fail ||
        cleaned != !!fail || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (rows[0] != (word)shared || rows[1] != (word)(copied ? copy : shared) ||
        shared[0] != (word)&refs[LEFT] || shared[1] != 10 ||
        shared[2] != (word)&refs[RIGHT]) return 0;
    if (copied && (copy[0] != (fail ? shared[0] : (word)prepared[0]) ||
                   copy[1] != (fail ? 10UL : 1UL) ||
                   copy[2] != (fail ? shared[2] : (word)prepared[1]))) return 0;
    // Only caller loans and the final contents of distinct rows remain.
    for (word k = 0; k < STRINGS; ++k) {
        word *p = &refs[k];
        word expected = (source[0] == p) + (!field && source[1] == p);
        expected += (shared[0] == (word)p) + (shared[2] == (word)p);
        if (copied) expected += (copy[0] == (word)p) + (copy[2] == (word)p);
        if (*p != expected) return 0;
    }
    return 1;
}

int main(void) {
    for (field = 0; field <= 1; ++field)
        for (fail = OK; fail <= (field ? FETCH_FAILURE : STORE_FAILURE); ++fail)
            for (word alias = 0; alias < (field ? 2UL : 4UL); ++alias)
                for (word shrink = 0; shrink < 4; ++shrink)
                    if (!check(alias, shrink)) return 1 + fail + 10 * field + 20 * shrink;
    return 0;
}
