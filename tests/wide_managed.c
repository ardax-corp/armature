// Model the runtime's ownership of flat tuple fields independently of the
// vector layout. The first row initially owns the only reference to old.
typedef unsigned long word;
extern word text_at(word *, word *, word);
extern word number_at(word *, word *, word);
extern word append_text(word *, word *, word);
extern word replace_text(word *, word *, word, word);
extern word append_alias(word *, word *, word, word);
extern word first_of_two(word *, word *, word);
extern word last_of_two(word *, word *, word);
extern word value_of_two(word *, word *, word);

extern word push16(word *, word *, word, word);
extern word tail16(word *, word *, word);

enum { TEXT, NUMBER, APPEND, REPLACE, ALIAS, FIRST, LAST, VALUE, PUSH16, TAIL16 };
enum { OK, BOUNDS, FAILURE };
static word ctx[5], rows[6], aliases[3], length = 1;
static word old = 1, fresh = 1, repeated = 1;
static word wide[16], shared = 1;
static word pair[3], left = 1, right = 1;
static const word bits = 0x87654321deadbeefUL;
static word op, fail, lengths, helpers, refs, reports;

static void start(word operation, word error) {
    op = operation;
    fail = error;
    *ctx = lengths = helpers = refs = reports = 0;
}

static int done(void) {
    static const word counts[] = {1, 2, 0, 0, 0, 3, 1, 2, 0, 1};
    word checks = op != APPEND && op != ALIAS && op != PUSH16;
    word expected = fail ? 0 : counts[op];
    return *ctx == (fail ? 2UL : 0UL) && reports == !!fail && lengths == checks &&
           helpers == (fail != BOUNDS) && refs == expected;
}

word coil_native_len(word *array) {
    if (*ctx || array != (op == TAIL16 ? wide : op >= FIRST ? pair : rows) || helpers || lengths++) __builtin_trap();
    return array == rows ? length : 1;
}

static void check(word *context, word *array, word width, const word *shape) {
    word *expected = op >= PUSH16 ? wide : op >= FIRST ? pair : op == ALIAS ? aliases : rows;
    if (context != ctx || *ctx || array != expected ||
        width != (op >= PUSH16 ? 0x110 : 0x103) || !shape || ((word)shape & 7) ||
        shape[0] != (op >= PUSH16 ? 0x8001UL : op >= ALIAS ? 5UL : 2UL) || shape[1] || shape[2] ||
        fail == BOUNDS || helpers++) __builtin_trap();
    if (fail == FAILURE) *ctx = 2;
}

word coil_native_lane_index_wide(word *context, word *array, word i, word width, word *out) {
    if ((op > NUMBER && op < FIRST) || !lengths || i >= (array == pair ? 1 : length))
        __builtin_trap();
    check(context, array, width, out);
    // Even a failed read can leave nonzero words behind. None are owned.
    word n = width & 255;
    for (word j = 0; j < n; ++j) out[j] = fail ? ~0UL : array[n * i + j];
    return !fail;
}

word coil_native_rc(word *context, word value, word action) {
    // FIRST retains left, then retains and releases right. LAST and
    // VALUE touch only right. Check identity even when the net count is zero.
    word *target = op == TAIL16 ? &shared : op < FIRST ? &old : op == FIRST && !refs ? &left : &right;
    word release = op == FIRST ? refs == 2 : refs == 1;
    if (context != ctx || *ctx || (op > NUMBER && op < FIRST) || helpers != 1 ||
        value != (word)target || action != release || !*target) __builtin_trap();
    ++refs;
    if (!action) ++*target;
    else --*target;
    return 0;
}

word coil_native_lane_push_wide(word *context, word *array, const word *in, word width) {
    if (op == PUSH16) {
        check(context, array, width, in + 16);
        if (in[0] != (word)&shared || in[15] != in[0]) __builtin_trap();
        for (word i = 1; i < 15; ++i)
            if (in[i] != bits) __builtin_trap();
        if (!fail) {
            for (word i = 0; i < 16; ++i) wide[i] = in[i];
            shared += 2;
        }
        return (word)array;
    }
    if (!in || (op != APPEND && op != ALIAS)) __builtin_trap();
    check(context, array, width, in + 3);
    if (op == ALIAS) {
        if (in[0] != (word)&repeated || in[1] != bits || in[2] != in[0]) __builtin_trap();
    } else if (in[0] != 1 || in[1] != (word)&fresh || in[2]) __builtin_trap();
    if (!fail) {
        if (op == APPEND && length != 1) __builtin_trap();
        word at = op == ALIAS ? 0 : 3 * length++;
        for (word j = 0; j < 3; ++j) array[at + j] = in[j];
        if (op == ALIAS) repeated += 2;
        else ++fresh;
    }
    return (word)array;
}

word coil_native_lane_store_wide(word *context, word *array, word i, const word *in, word width) {
    if (!in || op != REPLACE || !lengths || i >= length) __builtin_trap();
    check(context, array, width, in + 3);
    if (in[0] != i || in[1] != (word)&fresh || in[2] != 1) __builtin_trap();
    if (fail) return 0;
    word *prior = (word *)rows[3 * i + 1];
    ++fresh;
    for (word j = 0; j < 3; ++j) rows[3 * i + j] = in[j];
    --*prior;
    return 1;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || !fail || reports++ || site != op ||
        reason != (fail == BOUNDS ? 5UL : 0UL) ||
        *ctx != (fail == BOUNDS ? 0UL : 2UL)) __builtin_trap();
    *ctx = 2;
    return 0;
}

int main(void) {
    rows[0] = bits;
    rows[1] = (word)&old;
    rows[2] = 1;
    for (word error = BOUNDS; error <= FAILURE; ++error) {
        start(TEXT, error);
        if (text_at(ctx, rows, error == BOUNDS ? ~0UL : 0) || !done()) return 1;
        start(NUMBER, error);
        if (number_at(ctx, rows, error == BOUNDS ? length : 0) || !done()) return 2;
        start(REPLACE, error);
        if (replace_text(ctx, rows, error == BOUNDS ? length : 0, (word)&fresh) || !done())
            return 3;
    }
    start(APPEND, FAILURE);
    if (append_text(ctx, rows, (word)&fresh) || !done()) return 4;
    start(ALIAS, FAILURE);
    if (append_alias(ctx, aliases, (word)&repeated, bits) || !done()) return 5;
    if (length != 1 || old != 1 || fresh != 1 || repeated != 1 || aliases[0]) return 6;

    start(NUMBER, OK);
    if (number_at(ctx, rows, 0) != bits || !done() || old != 1) return 7;
    start(TEXT, OK);
    word held = text_at(ctx, rows, 0);
    if (held != (word)&old || !done() || old != 2) return 8;
    start(APPEND, OK);
    if (append_text(ctx, rows, (word)&fresh) || !done() || length != 2 || fresh != 2) return 9;
    start(REPLACE, OK);
    if (replace_text(ctx, rows, 0, (word)&fresh) || !done() || fresh != 3 ||
        rows[1] != (word)&fresh || *(word *)held != 1) return 10;
    --*(word *)held;
    start(REPLACE, OK);
    if (replace_text(ctx, rows, 1, (word)&fresh) || !done() || fresh != 3 || old) return 11;
    start(ALIAS, OK);
    if (append_alias(ctx, aliases, (word)&repeated, bits) || !done() || repeated != 3 ||
        aliases[0] != aliases[2] || aliases[1] != bits) return 12;

    pair[0] = (word)&left;
    pair[1] = bits;
    pair[2] = (word)&right;
    for (word error = BOUNDS; error <= FAILURE; ++error) {
        word i = error == BOUNDS ? 1 : 0;
        start(FIRST, error);
        if (first_of_two(ctx, pair, i) || !done()) return 13;
        start(LAST, error);
        if (last_of_two(ctx, pair, i) || !done()) return 14;
        start(VALUE, error);
        if (value_of_two(ctx, pair, i) || !done()) return 15;
    }
    start(FIRST, OK);
    if (first_of_two(ctx, pair, 0) != (word)&left || !done() || left != 2 || right != 1) return 16;
    --left;
    start(LAST, OK);
    if (last_of_two(ctx, pair, 0) != (word)&right || !done() || left != 1 || right != 2) return 17;
    --right;
    start(VALUE, OK);
    if (value_of_two(ctx, pair, 0) != bits || !done() || left != 1 || right != 1) return 18;

    start(PUSH16, OK);
    if (push16(ctx, wide, (word)&shared, bits) || !done() || shared != 3) return 19;
    start(TAIL16, OK);
    if (tail16(ctx, wide, 0) != (word)&shared || !done() || shared != 4) return 20;
    return 0;
}
