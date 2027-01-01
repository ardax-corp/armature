// A shared row owns one Item. Detaching it creates another owner, and the
// lane helper acquires the borrowed input before dropping any displaced Item.
typedef unsigned long word;
extern word push_row(word *, word *, word, word *);
extern word set_row(word *, word *, word, word, word *);
extern word get_row(word *, word *, word, word);
extern word push_field(word *, word *, word, word *);
extern word set_field(word *, word *, word, word, word *);

enum { PUSH, SET, GET, PUSH_FIELD, SET_FIELD };
enum { OK, BAD_ROW, ROW_FAILURE, BAD_COLUMN, LANE_FAILURE,
       FIELD_FAILURE, BAD_FIELD, BAD_RELOAD, SHORT_LIST, FETCH_FAILURE };
static word ctx[5], table[4], before, unique, rows[2], shared[3], copy[6];
static word old, fresh, *item, op, fail, field, setting;
static word fields, cows, lists, fetched, lengths, lanes, kept, dropped, reports, cleaned;

word coil_native_cow_field(word *c, word *object, word slot) {
    if (c != ctx || *ctx || !field || object != table || slot || fields++ ||
        table[3] != (word)&before) __builtin_trap();
    table[3] = (word)&unique;
    if (fail == FIELD_FAILURE) *ctx = 2;
    if (fail == BAD_FIELD) table[2] = 0;
    return (word)object;
}

word coil_native_cow_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || op == GET || fields != field || cows++ ||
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
        // Require both the field and the selected row to be reloaded.
        table[3] = (word)rows;
        if (fail == BAD_RELOAD) table[2] = 0;
        return (word)&unique;
    }
    return rows[i];
}

word coil_native_len(word *array) {
    if (*ctx) __builtin_trap();
    if (array == rows) {
        if (!(op == GET || (field && cows)) || lists++) __builtin_trap();
        return fail == SHORT_LIST ? 1 : 2;
    }
    if (array != (setting ? copy : shared) || !(setting ? kept : op == GET && fetched) ||
        lengths++) __builtin_trap();
    return 1;
}

word coil_native_index(word *c, word *array, word i) {
    if (c != ctx || *ctx || array != rows || !lists || i != 1 || fetched++) __builtin_trap();
    if (fail == FETCH_FAILURE || fail == ROW_FAILURE) *ctx = 2;
    return rows[i];
}

word coil_native_rc(word *c, word value, word action) {
    if (c != ctx || *ctx) __builtin_trap();
    if (op == GET) {
        if (!lanes || action || value != (word)&old || kept++) __builtin_trap();
        ++old;
    } else {
        if (!setting || !cows || fetched != field || value != (word)copy ||
            action != kept || dropped) __builtin_trap();
        if (!action) ++kept;
        else if (lanes) ++dropped;
        else __builtin_trap();
    }
    return 0;
}

static void check_shape(word *c, word width, const word *shape) {
    if (c != ctx || *ctx || width != 0x103 || !shape || ((word)shape & 7) ||
        shape[0] != 2 || shape[1] || shape[2] || lanes++) __builtin_trap();
    if (fail == LANE_FAILURE) *ctx = 2;
}

word coil_native_lane_index_wide(word *c, word *row, word j, word width, word *out) {
    if (op != GET || !lengths || row != shared || j) __builtin_trap();
    check_shape(c, width, out);
    // Even on failure the result contains a real, borrowed pointer.
    for (word k = 0; k < 3; ++k) out[k] = row[k];
    return !*ctx;
}

static void write_lane(word *c, word *row, const word *in, word width, word push) {
    if (op == GET || push == setting || !cows || fetched != field || row != copy ||
        lengths != setting || kept != setting || dropped || !in || in[0] != 1 ||
        in[1] != (word)item || in[2] != push) __builtin_trap();
    check_shape(c, width, in + 3);
    if (*ctx) return;
    ++*item;
    if (!push) {
        if (row[1] != (word)&old) __builtin_trap();
        --old;
    }
    for (word k = 0; k < 3; ++k) row[3 * push + k] = in[k];
}

word coil_native_lane_push_wide(word *c, word *row, const word *in, word width) {
    write_lane(c, row, in, width, 1);
    return (word)row;
}

word coil_native_lane_store_wide(word *c, word *row, word j, const word *in, word width) {
    if (j) __builtin_trap();
    write_lane(c, row, in, width, 0);
    return !*ctx;
}

word panic(word *c, word why, word where) {
    static const word base[] = {0, 2, 4, 6, 12};
    word bounds = fail == SHORT_LIST || fail == BAD_COLUMN || (op == GET && fail == BAD_ROW);
    word local = bounds || fail == BAD_FIELD || fail == BAD_RELOAD;
    word inner = fail == BAD_COLUMN || fail == LANE_FAILURE;
    word offset = !field ? inner : fail == FIELD_FAILURE ? 0 : fail == BAD_FIELD ? 1 :
                  fail == BAD_ROW || fail == ROW_FAILURE ? 2 : fail == BAD_RELOAD ? 3 :
                  inner ? 5 : 4;
    if (c != ctx || *ctx != (local ? 0UL : 2UL) || reports++ ||
        why != (bounds ? 5UL : 0UL) || where != base[op] + offset) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *c, const word *words, word count) {
    if (c != ctx || *ctx != 2 || !setting || !reports || cleaned++ || count != 1 ||
        dropped || words[0] != (kept ? (word)copy : 0)) __builtin_trap();
    return 0;
}

static int check(word alias) {
    *ctx = fields = cows = lists = fetched = lengths = lanes = kept = dropped = reports = cleaned = 0;
    table[0] = 2;
    table[2] = 1 << 8;
    table[3] = (word)&before;
    rows[0] = rows[1] = (word)shared;
    shared[0] = 10;
    shared[1] = (word)&old;
    shared[2] = 1;
    for (word k = 0; k < 6; ++k) copy[k] = 0;
    old = 1 + alias;
    fresh = 1;
    item = alias ? &old : &fresh;
    word i = fail == BAD_ROW ? 2 : 1, j = fail == BAD_COLUMN ? ~0UL : 0;
    word result = op == GET ? get_row(ctx, rows, i, j) :
                  op == PUSH ? push_row(ctx, rows, i, item) :
                  op == SET ? set_row(ctx, rows, i, j, item) :
                  op == PUSH_FIELD ? push_field(ctx, table, i, item) :
                  set_field(ctx, table, i, j, item);
    if (result != (op == GET && !fail ? (word)&old : 0)) return 0;

    word cow = op != GET && fail != FIELD_FAILURE && fail != BAD_FIELD;
    word copied = cow && fail != BAD_ROW && fail != ROW_FAILURE;
    word list = op == GET || (field && copied && fail != BAD_RELOAD);
    word indexed = !fail || fail == LANE_FAILURE || fail == BAD_COLUMN;
    word read = op == GET && !fail;
    word wrote = op != GET && !fail;
    if (fields != field || cows != cow || lists != list ||
        fetched != (list && fail != SHORT_LIST && fail != BAD_ROW) ||
        lengths != (indexed && (setting || op == GET)) || lanes != (!fail || fail == LANE_FAILURE) ||
        kept != (read || (setting && indexed)) || dropped != (setting && !fail) ||
        reports != !!fail || cleaned != (setting && fail) || *ctx != (fail ? 2UL : 0UL)) return 0;
    if (rows[0] != (word)shared || rows[1] != (word)(copied ? copy : shared) ||
        shared[0] != 10 || shared[1] != (word)&old || shared[2] != 1 ||
        old != 1 + alias + copied + read + alias * wrote - setting * wrote ||
        fresh != 1UL + (!alias && wrote)) return 0;
    for (word k = 0; k < 6; ++k) {
        word expected = copied && k < 3 ? shared[k] : 0;
        if (wrote && (k < 3) == setting)
            expected = k % 3 == 0 ? 1 : k % 3 == 1 ? (word)item : !setting;
        if (copy[k] != expected) return 0;
    }
    return 1;
}

int main(void) {
    for (op = PUSH; op <= SET_FIELD; ++op) {
        field = op >= PUSH_FIELD;
        setting = op == SET || op == SET_FIELD;
        for (fail = OK; fail <= (field ? FETCH_FAILURE : LANE_FAILURE); ++fail) {
            if (fail == BAD_COLUMN && !setting && op != GET) continue;
            if (!check(0)) return 1 + 10 * op + fail;
            if (!fail && op != GET && !check(1)) return 51 + op;
        }
    }
    return 0;
}
