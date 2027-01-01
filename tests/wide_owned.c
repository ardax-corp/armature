// Model one vector owner and one reference per committed heap column.
// Every successful push moves the vector. A failed push returns a non-null
// placeholder so the cleanup path must use its pre-call owner.
typedef unsigned long word;
extern word *build_text(word *, word, word *);
extern word *build_alias(word *, word, word *, word *);
extern word *build16(word *, word, word *);
extern word *empty_text(word *);
extern word *make_objects(word *, word *, word *, word);

enum { TEXT, ALIAS, WIDE, EMPTY, OBJECTS };
static const word number = 0xa123456789abcdefUL;
static word ctx[5], handles[7], left, right;
static word fixture, width, mask, total, fail, allocs, owners, pushes, reports, cleanups;
static word *queued, *fields[12], held;
static const word *scratch;

static void acquire(const word *row) {
    for (word i = 0; i < width; ++i) {
        if (mask & (1UL << i)) {
            word *field = (word *)row[i];
            ++*field;
            fields[held++] = field;
        }
    }
}

word coil_native_alloc(word *context, word kind, const word *words, word count, word extra) {
    if (context != ctx || *ctx || allocs++ || kind != 9 ||
        extra != (width | (mask << 8))) __builtin_trap();
    if (fixture == OBJECTS) {
        if (!words || ((word)words & 7) || count != 6 || words[0] != (word)&left ||
            words[1] != number || words[2] != (word)&right || words[3] != (word)&right ||
            words[4] != number || words[5] != (word)&left) __builtin_trap();
        if (!fail) {
            acquire(words);
            acquire(words + width);
        }
    } else if (words || count) __builtin_trap();
    if (fail == 1) *ctx = 2;
    return (word)handles;
}

word coil_native_rc(word *context, word value, word action) {
    // The caller lends the managed fields. Only the vector needs a generated retain.
    if (context != ctx || *ctx || allocs != 1 || owners++ || action ||
        value != (word)handles) __builtin_trap();
    return 0;
}

word coil_native_lane_push_wide(word *context, word *array, const word *row, word columns) {
    if (context != ctx || *ctx || owners != 1 || pushes >= total ||
        array != handles + pushes || !row || ((word)row & 7) ||
        columns != (width | 0x100) || row[width] != mask ||
        row[width + 1] || row[width + 2]) __builtin_trap();
    if (pushes && row != scratch) __builtin_trap();
    scratch = row;
    if (fixture == TEXT) {
        if (row[0] != pushes || row[1] != (word)&left || row[2] != 1) __builtin_trap();
    } else if (fixture == ALIAS) {
        word *first = (pushes & 1) ? &right : &left;
        if (row[0] != (word)first || row[1] != pushes / 2 || row[2] != (word)&right)
            __builtin_trap();
    } else {
        if (row[0] != (word)&left || row[15] != row[0]) __builtin_trap();
        for (word i = 1; i < 15; ++i)
            if (row[i] != pushes) __builtin_trap();
    }
    ++pushes;
    if (fail == pushes + 1) {
        *ctx = 2;
    } else {
        acquire(row);
    }
    return (word)(handles + pushes);
}

word panic(word *context, word reason, word site) {
    static const word base[] = {0, 3, 7, 10, 11};
    word expected = base[fixture];
    if (pushes) expected += 1 + (fixture == ALIAS && !(pushes & 1));
    if (context != ctx || *ctx != 2 || !fail || reason || site != expected || reports++)
        __builtin_trap();
    return 0;
}

word queue_cleanup(word *context, const word *words, word count) {
    if (context != ctx || *ctx != 2 || reports != 1 || cleanups++ || !words || count != 1)
        __builtin_trap();
    queued = (word *)words[0];
    return 0;
}

static int check(word n) {
    width = fixture == WIDE ? 16 : 3;
    mask = fixture == WIDE ? 0x8001 : (fixture == ALIAS || fixture == OBJECTS) ? 5 : 2;
    total = n * (1 + (fixture == ALIAS));
    // Exercise allocation failure and every push, including both sites
    // within an iteration when the first push has already moved the owner.
    for (fail = 0; fail <= total + 1; ++fail) {
        left = right = 1;
        *ctx = allocs = owners = pushes = reports = cleanups = held = 0;
        queued = 0;
        word *out;
        if (fixture == TEXT) out = build_text(ctx, n, &left);
        else if (fixture == ALIAS) out = build_alias(ctx, n, &left, &right);
        else if (fixture == WIDE) out = build16(ctx, n, &left);
        else if (fixture == EMPTY) out = empty_text(ctx);
        else out = make_objects(ctx, &left, &right, number);

        if (*ctx != (fail ? 2UL : 0UL) || reports != !!fail || allocs != 1 ||
            pushes != (fail ? fail - 1 : total) || owners != (fail != 1) ||
            cleanups != (fail && fixture < EMPTY) || (fail && out)) return 0;
        word committed = fail > 1 ? fail - 2 : fail ? 0 : total;
        word *owner = fail ? queued : out;
        if (owner != (fail == 1 ? 0 : handles + committed)) return 0;
        word a = fixture == ALIAS ? (committed + 1) / 2 :
                 fixture == WIDE ? committed * 2 : committed;
        word b = fixture == ALIAS ? 2 * committed - a : 0;
        if (fixture == OBJECTS && !fail) a = b = 2;
        if (left != 1 + a || right != 1 + b || held != a + b) return 0;
        // Drop the returned or queued vector after the call. Repeated
        // fields release independently, leaving only the caller's loans.
        if (owner)
            while (held) --*fields[--held];
        if (left != 1 || right != 1) return 0;
    }
    return 1;
}

int main(void) {
    for (fixture = TEXT; fixture <= OBJECTS; ++fixture) {
        if (!check(0)) return 1 + 2 * fixture;
        if (fixture < EMPTY && !check(3)) return 2 + 2 * fixture;
    }
    return 0;
}
