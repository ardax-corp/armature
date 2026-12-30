// The same bits come from a retained lane and a raw scalar parameter.
typedef unsigned long word;
typedef struct { word payload, present; } Pair;
extern Pair mixed_choice(word *, word *, word);
extern Pair forward_mixed(word *, word *, word);
extern word *gather_mixed(word *, word *, word *);
extern _Bool matches_mixed(word *, word *, word, word);

static word ctx[5], values[2], xs[4], result[5];
static word built, fail, retains, releases, owners, reports, queued, comparing;
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)

word coil_native_len(word *array) {
    CHECK(!*ctx && (array == values || array == xs));
    return array == xs ? 4 : 2;
}
word coil_native_index(word *c, word *array, word i) {
    CHECK(c == ctx && !*ctx && array == xs && i == built && i < 4);
    return xs[i];
}
word coil_native_lane_index(word *c, word *array, word i) {
    CHECK(c == ctx && !*ctx && array == values && i < 2);
    if (fail == 5) *ctx = 2;
    ctx[4] = !i;
    return i ? 0 : (word)values;
}
word coil_native_alloc(word *c, word kind, word *items, word count, word extra) {
    CHECK(c == ctx && !*ctx && kind == 8 && !items && !count && !extra);
    return (word)result;
}
word coil_native_host(word *c, word id, word layout, word *args, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 &&
          args[0] == (word)result && args[1] == 4);
    return 0;
}
word coil_native_rc(word *c, word value, word action) {
    CHECK(c == ctx && !*ctx);
    if (!action && value == (word)result) {
        ++owners;
    } else if (!action) {
        CHECK(value == (retains % 2 ? 1 : (word)values));
        ++retains;
    } else {
        CHECK(action == 1 && releases < retains);
        CHECK(value == ((releases % 2) ^ comparing ? 1 : (word)values));
        ++releases;
    }
    ctx[4] = 77;
    return 0;
}
word coil_native_lane_push(word *c, word *array, word x, word y, word t, word p, word u) {
    CHECK(c == ctx && !*ctx && built < 4 && array == result + built && !t && p == 2 && !u);
    CHECK(x == (built == 2 ? 0 : (word)values) && y == (built != 2));
    CHECK(retains == releases + (xs[built] == 0 ? 2 : 0));
    if (fail == built + 1) {
        *ctx = 2;
        return 0;
    }
    return (word)(result + ++built);
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports && !queued++ && n == 3);
    word held = fail == 1 || fail == 4;
    CHECK(words[0] == (word)(result + built));
    CHECK(words[1] == (held ? (word)values : 0) && words[2] == held);
    return 0;
}

int main(void) {
    xs[1] = (word)values;
    xs[2] = ~0UL;
    for (fail = 0; fail <= 5; ++fail) {
        *ctx = built = reports = queued = retains = releases = owners = 0;
        word *out = gather_mixed(ctx, xs, values);
        if (out != (fail ? 0 : result + 4) || owners != 1 || queued != !!fail ||
            reports != (fail == 5 ? 3UL : !!fail)) return 1;
        if (built != (!fail ? 4 : fail == 5 ? 0 : fail - 1) ||
            retains != (fail == 5 ? 0 : !fail || fail == 4 ? 4 : 2) ||
            releases != (fail == 1 || fail == 5 ? 0 : fail ? 2 : 4)) return 2;
    }
    *ctx = fail = reports = queued = 0;
    comparing = 1;
    for (word i = 0; i < 2; ++i) {
        for (word j = 0; j < 4; ++j) {
            retains = releases = 0;
            word x = j == 3 ? 17 : xs[j];
            if (matches_mixed(ctx, values, i, x) != (j == 3 ? 0 : (i == (j == 2))) ||
                retains != (x ? 0UL : 2UL) || releases != retains || queued || reports) return 3;
        }
    }
    // Both public C signatures remain unchanged.
    retains = releases = 0;
    Pair a = mixed_choice(ctx, values, (word)values);
    if (a.payload != (word)values || a.present != 1 || retains) return 4;
    Pair b = forward_mixed(ctx, values, 0);
    if (b.payload != a.payload || b.present != 1 || retains != 2 || releases) return 5;
    return 0;
}
