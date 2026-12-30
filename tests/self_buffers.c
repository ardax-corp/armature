// Three child objects, each with two owned vectors, then a spilled parent.
typedef unsigned long word;
typedef struct { word header[3], fields[3], refs, keeps, drops; } Object;
extern Object *select_batch(word *, _Bool, _Bool, word, word);
extern Object *last_batch(word *, _Bool, word, word);
extern Object *choose_batch(word *, _Bool, word, word);
extern Object *batch(word *, word, word);
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static Object objects[10];
static word ctx[5], spill[5], step, fail, allocated, reports, queues, seen;

static word mode;
static word size_for(word i) {
    if (mode >= 7) {
        if (i < 3) return 3;
        if (i < 6) return 5;
        return mode == 8 ? 3 : 5;
    }
    if (mode >= 3) {
        word choices = mode - 3;
        if (i < 3) return (choices & 1) ? 3 : 5;
        if (i < 6) return (choices & 2) ? 5 : 3;
        return 5;
    }
    return mode && (i >= 6 || (i >= 3 && mode == 2)) ? 5 : 3;
}

static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
Object *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !data && allocated < 10);
    word i = allocated++;
    Object *o = &objects[i];
    if (i == 9) {
        CHECK(kind == 3 && n == 5 && tag >> 32 == 614);
        o->fields[0] = (word)spill;
    } else if (i % 3 == 2) {
        CHECK(kind == 3 && n == 3 && tag >> 32 == 41);
    } else CHECK(!kind && !n && tag == (i % 3 ? 3 : 1));
    failed();
    return o;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 && a[1] == size_for(allocated - 1));
    CHECK(allocated && a[0] == (word)&objects[allocated - 1] && objects[allocated - 1].refs == 1);
    failed();
    return 0;
}
static word index_of(Object *o) {
    for (word i = 0; i < allocated; ++i) if (o == &objects[i]) return i;
    __builtin_trap();
}
word coil_native_rc(word *c, Object *o, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    word i = index_of(o);
    CHECK(o->refs == (action ? 2 : o->keeps));
    if (action) {
        ++o->drops;
        --o->refs;
    } else {
        CHECK(!o->keeps || (i < 9 && (i % 3 == 0 || i == 2 || i == 5)));
        ++o->keeps;
        ++o->refs;
    }
    return 0;
}
static void release(Object *o) {
    word i = index_of(o);
    CHECK(o->refs == 1 && !(seen & (1UL << i)));
    seen |= 1UL << i;
    o->refs = 0;
    if (i == 9) {
        CHECK(spill[1] == 3 && spill[3] == 5);
        for (word j = 0; j < 3; ++j) {
            CHECK(spill[2 * j] == (word)&objects[3 * j + 2]);
            release((Object *)spill[2 * j]);
        }
    } else if (i % 3 == 2) {
        CHECK(o->fields[0] == size_for(i) && o->fields[1] == (word)&objects[i - 2]);
        CHECK(o->fields[2] == (word)&objects[i - 1]);
        release(&objects[i - 2]);
        release(&objects[i - 1]);
    }
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == step && reports == queues);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues && n && n <= 3);
    word group = (fail - 1) / 5, stage = (fail - 1) % 5;
    for (word j = 0; j < n; ++j) {
        word expected = 0;
        if (n == 3 && j < group) expected = (word)&objects[3 * j + 2];
        if (n == 2 && j < stage / 2) expected = (word)&objects[3 * group + j];
        if (n == 1 && stage % 2) expected = (word)&objects[3 * group + stage / 2];
        CHECK(words[j] == expected);
        if (expected) release((Object *)expected);
    }
    return 0;
}
static void run(void) {
    for (fail = 0; fail <= 16; ++fail) {
        *ctx = step = allocated = reports = queues = seen = 0;
        for (word i = 0; i < 10; ++i) {
            objects[i].keeps = objects[i].drops = 0;
            for (word j = 0; j < 3; ++j) objects[i].fields[j] = 0;
        }
        for (word j = 0; j < 5; ++j) spill[j] = 0;
        Object *result;
        if (mode >= 7) result = last_batch(ctx, mode == 8, 3, 5);
        else if (mode >= 3) result = select_batch(ctx, (mode - 3) & 1, (mode - 3) & 2, 3, 5);
        else result = mode ? choose_batch(ctx, mode == 2, 3, 5) : batch(ctx, 3, 5);
        if (!fail) {
            CHECK(result == &objects[9] && step == 16 && !reports && !queues);
            release(result);
            CHECK(seen == 1023);
        } else {
            CHECK(!result && step == fail && reports == queues);
            CHECK(reports == (fail == 16 ? 1 : fail % 5 ? 3 : 2));
        }
        for (word i = 0; i < allocated; ++i) {
            CHECK(!objects[i].refs);
            CHECK(objects[i].keeps == objects[i].drops + ((seen >> i) & 1));
        }
    }
}
int main(void) {
    for (mode = 0; mode < 9; ++mode) run();
    return 0;
}
