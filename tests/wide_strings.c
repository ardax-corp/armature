// The caller keeps its string. A temporary reference may become a compact
// copy before any destination access. A detached row gets its own home.
typedef unsigned long word;
extern word set_row(word *, word *, word, word, word *);
extern word set_field(word *, word *, word, word, word *);

enum { OK, BAD_ROW, ROW_FAILURE, BAD_COLUMN, STORE_FAILURE,
       FIELD_FAILURE, BAD_FIELD, BAD_RELOAD, SHORT_LIST, FETCH_FAILURE };
static word ctx[5], table[4], before, unique, rows[2], shared[3], copy[3];
static word old, fresh, compact, *source, *prepared, field, fail;
static word retained, keeps, fields, cows, lists, fetched, held, lengths, stores;
static word row_drop, text_drop, reports, cleaned;

word coil_native_rc(word *c, word *value, word action) {
    if (c != ctx || *ctx || action > 1) __builtin_trap();
    if (!action && value == source) {
        if (retained++ || keeps) __builtin_trap();
        ++*source;
    } else if (!action) {
        if (value != copy || !cows || fetched != field || held++) __builtin_trap();
    } else if (value == copy) {
        if (!held || !stores || row_drop++) __builtin_trap();
    } else {
        if (!row_drop || value != prepared || text_drop++) __builtin_trap();
        --*prepared;
    }
    return 0;
}

word coil_native_host(word *c, word id, word layout, const word *args, word n) {
    if (c != ctx || *ctx || id != 245 || layout || n != 1 || args[0] != (word)source ||
        !retained || *source != 2UL + (source == &old) || keeps++) __builtin_trap();
    if (prepared != source) {
        --*source;
        ++*prepared;
    }
    return (word)prepared;
}

word coil_native_cow_field(word *c, word *object, word slot) {
    if (c != ctx || *ctx || !field || !keeps || object != table || slot ||
        table[3] != (word)&before || fields++) __builtin_trap();
    table[3] = (word)&unique;
    if (fail == FIELD_FAILURE) *ctx = 2;
    if (fail == BAD_FIELD) table[2] = 0;
    return (word)object;
}

word coil_native_cow_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || !keeps || fields != field || cows++ ||
        array != (field ? &unique : rows)) __builtin_trap();
    if (i >= 2 || fail == ROW_FAILURE) {
        *ctx = 2;
        return (word)copy;
    }
    if (i != 1 || rows[i] != (word)shared) __builtin_trap();
    for (word k = 0; k < 3; ++k) copy[k] = shared[k];
    ++old;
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
        !in || ((word)in & 7) || in[0] != 1 || in[1] != (word)prepared || in[2] ||
        in[3] != 2 || in[4] || in[5] || !*prepared || row[1] != (word)&old) __builtin_trap();
    if (fail == STORE_FAILURE) {
        *ctx = 2;
        return 0;
    }
    ++*prepared;
    --old;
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
    if (c != ctx || *ctx != 2 || !reports || cleaned++ || n != 2 ||
        row_drop || text_drop || words[0] != (held ? (word)copy : 0) ||
        words[1] != (word)prepared) __builtin_trap();
    --*prepared;
    return 0;
}

static int check(word alias, word shrink) {
    *ctx = retained = keeps = fields = cows = lists = fetched = held = lengths = stores = 0;
    row_drop = text_drop = reports = cleaned = 0;
    table[0] = 2;
    table[2] = 1 << 8;
    table[3] = (word)&before;
    rows[0] = rows[1] = (word)shared;
    shared[0] = 10;
    shared[1] = (word)&old;
    shared[2] = 1;
    old = 1 + alias;
    fresh = 1;
    compact = 0;
    source = alias ? &old : &fresh;
    prepared = shrink ? &compact : source;
    word i = fail == BAD_ROW ? 2 : 1, j = fail == BAD_COLUMN ? ~0UL : 0;
    word result = field ? set_field(ctx, table, i, j, source) : set_row(ctx, rows, i, j, source);

    word cow = fail != FIELD_FAILURE && fail != BAD_FIELD;
    word copied = cow && fail != BAD_ROW && fail != ROW_FAILURE;
    word list = field && copied && fail != BAD_RELOAD;
    word indexed = !fail || fail == STORE_FAILURE || fail == BAD_COLUMN;
    if (result || retained != 1 || keeps != 1 || fields != field || cows != cow ||
        lists != list || fetched != (list && fail != SHORT_LIST) || held != indexed ||
        lengths != indexed || stores != (!fail || fail == STORE_FAILURE) ||
        row_drop != !fail || text_drop != !fail || reports != !!fail ||
        cleaned != !!fail || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (rows[0] != (word)shared || rows[1] != (word)(copied ? copy : shared) ||
        shared[0] != 10 || shared[1] != (word)&old || shared[2] != 1 ||
        old != 1 + alias + copied - !fail + (!fail && prepared == &old) ||
        fresh != 1UL + (!fail && prepared == &fresh) || compact != (!fail && shrink)) return 0;
    if (!copied) return 1;
    if (fail) return copy[0] == 10 && copy[1] == (word)&old && copy[2] == 1;
    return copy[0] == 1 && copy[1] == (word)prepared && !copy[2];
}

int main(void) {
    for (field = 0; field <= 1; ++field)
        for (fail = OK; fail <= (field ? FETCH_FAILURE : STORE_FAILURE); ++fail)
            for (word mode = 0; mode < 4; ++mode)
                if (!check(mode & 1, mode >> 1)) return 1 + fail + 10 * field + 20 * mode;
    return 0;
}
