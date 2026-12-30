// The child is owned by the frame between its checked call and push.
// Relocate the outer vector at each successful push to expose stale roots.
typedef unsigned long word;
typedef struct { word header[3], fields[3], refs; } Object;
extern word *build_buffers(word *, word);
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static Object objects[9];
static word ctx[5], handles[4], count, outer, allocated, fail, step, reports, queues;
static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
void *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !data);
    if (!step) {
        CHECK(!kind && !n && tag == 2);
        failed();
        return handles;
    }
    word i = allocated++;
    CHECK(i < 9 && count == i / 3 && outer);
    if (i % 3 == 2) CHECK(kind == 3 && n == 3 && tag >> 32 == 41);
    else CHECK(!kind && !n && tag == (i % 3 ? 3 : 1));
    failed();
    return objects + i;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 && a[1] == 3);
    CHECK(outer && a[0] == (allocated ? (word)&objects[allocated - 1] : (word)handles));
    failed();
    return 0;
}
word coil_native_rc(word *c, void *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    if (v == handles) {
        CHECK(!action && !outer++);
        return 0;
    }
    Object *o = v;
    if (action) {
        CHECK(o->refs == 2);
        --o->refs;
    } else {
        CHECK(o->refs <= 1);
        ++o->refs;
    }
    return 0;
}
word *coil_native_array_push(word *c, word *v, Object *o) {
    CHECK(c == ctx && !*ctx && v == handles + count && count < 3);
    CHECK(o == &objects[3 * count + 2] && o->refs == 1);
    if (!failed()) {
        ++o->refs;
        ++count;
    }
    return v + 1;
}
static void release(Object *o) {
    CHECK(o->refs == 1);
    o->refs = 0;
    if ((o - objects) % 3 == 2) {
        CHECK(o->fields[0] == 3 && o->fields[1] == (word)(o - 2) && o->fields[2] == (word)(o - 1));
        release(o - 2);
        release(o - 1);
    }
}
static void release_vector(word v) {
    CHECK(outer && v == (word)(handles + count));
    outer = 0;
    for (word i = 0; i < count; ++i) release(&objects[3 * i + 2]);
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && reports == queues);
    if (!fail) {
        CHECK(!*ctx && reason == 1 && count == 2 && step == 14);
        *ctx = 2;
    } else CHECK(*ctx && !reason && fail == step);
    ++reports;
    return 0;
}
static word frames(void) {
    if (!fail) return 1; // Synthetic checked increment failure.
    if (fail <= 2) return 2;
    word stage = (fail - 3) % 6;
    return stage == 5 ? 1 : stage == 4 ? 2 : 3;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues);
    if (queues == frames()) {
        CHECK(n == 2);
        if (!fail || fail > 2) release_vector(words[0]);
        else CHECK(!words[0]);
        // Only a failed append leaves a complete, untransferred child.
        if (fail && frames() == 1) {
            CHECK(words[1] == (word)&objects[3 * count + 2]);
            release((Object *)words[1]);
        } else CHECK(!words[1]);
    } else if (fail <= 2) {
        CHECK(n == 1);
        if (fail == 2) release_vector(words[0]);
        else CHECK(!words[0]);
    } else {
        word stage = (fail - 3) % 6;
        CHECK(n == (stage < 4 && queues == 1 ? 1 : 2));
        for (word i = 0; i < n; ++i) {
            word slot = n == 1 ? stage / 2 : i;
            word held = n == 1 ? stage % 2 : i < stage / 2;
            Object *o = &objects[3 * count + slot];
            CHECK(words[i] == (held ? (word)o : 0));
            if (held) release(o);
        }
    }
    return 0;
}
int main(void) {
#ifdef MOVE_OVERFLOW
    CHECK(!build_buffers(ctx, 3) && reports == 1 && queues == 1 && !outer);
    for (word i = 0; i < allocated; ++i) CHECK(!objects[i].refs);
#else
    for (fail = 0; fail <= 20; ++fail) {
        *ctx = count = outer = allocated = step = reports = queues = 0;
        word *v = build_buffers(ctx, 3);
        if (fail) CHECK(!v && reports == frames() && queues == reports);
        else {
            CHECK(v && !reports && count == 3 && step == 20);
            release_vector((word)v);
        }
        CHECK(!outer);
        for (word i = 0; i < allocated; ++i) CHECK(!objects[i].refs);
    }
#endif
    return 0;
}
