// A borrowed vector, an owned vector and a frozen unit variant.
typedef unsigned long word;
#if defined(__clang__)
extern word *make(word *, word *) __asm__("armature::graph::Block::new");
extern word *consume(word *, word *) __asm__("armature::graph::Block::new$own");
#else
extern word *make(word *, word *) __asm__("\"armature::graph::Block::new\"");
extern word *consume(word *, word *) __asm__("\"armature::graph::Block::new$own\"");
#endif
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], input, copy, child, unit, object[6];
static word *shared;
static word owning, step, fail, reports, queued, parent_refs;

static void attempt(word *c, word expected) {
    CHECK(c == ctx && !*ctx && ++step == expected);
    if (step == fail) *ctx = 2;
}

word *coil_native_cow(word *c, word *v, word unique) {
    CHECK(v == &input && !unique && input == 1);
    attempt(c, 1);
    return shared;
}

word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(!data && *shared == (shared == &input ? 2UL - owning : 1UL));
    if (kind == 0) {
        CHECK(!n && tag == 2);
        attempt(c, 2);
        return &child;
    }
    CHECK(child == 1);
    if (kind == 2) {
        CHECK(!n && !tag);
        attempt(c, 3);
        return &unit;
    }
    CHECK(kind == 3 && n == 3 && tag >> 32 == 42);
    attempt(c, 4);
    return object;
}

word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    if (v == &unit) return 0;
    if (action && step == 1) {
        CHECK(owning && v == &input && *shared == (shared == &input ? 2UL : 1UL));
        --input;
        return 0;
    }
    if (v == object) v = &parent_refs;
    CHECK(v == shared || v == &child || v == &parent_refs);
    if (action) {
        CHECK(*v >= 2 && object[5] == (word)&unit);
        --*v;
    } else ++*v;
    return 0;
}

word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == step && !queued);
    ++reports;
    return 0;
}

word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports && !queued++ && n == 2);
    word initial = owning ? (word)&input : 0;
    CHECK(words[0] == (fail > 1 ? (word)shared : initial));
    CHECK(words[1] == (fail > 2 ? (word)&child : 0));
    for (word i = 0; i < n; ++i) if (words[i]) {
        word *v = (word *)words[i];
        CHECK(*v);
        --*v;
    }
    return 0;
}

static void run(void) {
    for (word pinned = 0; pinned < 2; ++pinned) {
        shared = pinned ? &copy : &input;
        for (fail = 0; fail <= 4; ++fail) {
            input = 1;
            *ctx = child = copy = parent_refs = reports = queued = step = 0;
            object[3] = object[4] = object[5] = 0;
            word *result = owning ? consume(ctx, &input) : make(ctx, &input);
            if (fail) {
                CHECK(!result && *ctx && step == fail && !parent_refs && queued == 1);
                CHECK(reports == (fail == 2 ? 2UL : 1UL));
                CHECK(!object[3] && !object[4] && !object[5]);
            } else {
                CHECK(result == object && !*ctx && step == 4 && parent_refs == 1);
                CHECK(!reports && !queued && object[3] == (word)shared);
                CHECK(object[4] == (word)&child && object[5] == (word)&unit);
                // Simulate releasing the parent and its two counted fields.
                --*shared;
                --child;
            }
            CHECK(input == 1 - owning && !copy && !child);
        }
    }
}

int main(void) {
    for (owning = 0; owning < 2; ++owning) run();
    return 0;
}
