// Allocate rows directly inside the loop. Each one shares the input.
// Move the vector on every append so stale cleanup handles are visible.
typedef unsigned long word;
typedef struct { word header[3], owner, id, limit, active, refs; } Row;
extern word *build_rows(word *, word, word *);
extern word *owned(word *, word, word *) __asm__("build_rows$own");
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static Row rows[3];
static word ctx[5], handles[4], outer, refs, count, consuming, fail, step, reports, queues;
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
    CHECK(outer && count < 3 && kind == 3 && n == 4 && tag >> 32 == 86);
    failed();
    return rows + count;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 && a[1] == 3);
    CHECK(outer && a[0] == (word)handles);
    failed();
    return 0;
}
word coil_native_rc(word *c, void *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    if (v == handles) {
        CHECK(!action && !outer++);
    } else if (v == &refs) {
        if (action) {
            CHECK(consuming && count == 3 && refs == 5);
            --refs;
        } else {
            CHECK(refs == 1 + consuming + count);
            ++refs;
        }
    } else {
        Row *r = v;
        if (action) {
            CHECK(count && r == rows + count - 1 && r->refs == 2);
            --r->refs;
        } else CHECK(r == rows + count && !r->refs++);
    }
    return 0;
}
word *coil_native_array_push(word *c, word *v, Row *r) {
    CHECK(c == ctx && !*ctx && v == handles + count && count < 3);
    CHECK(r == rows + count && r->refs == 1 && r->owner == (word)&refs);
    CHECK(r->id == count && r->limit == 3 && r->active == !count);
    if (!failed()) {
        ++r->refs;
        ++count;
    }
    return v + 1;
}
static void release(Row *r) {
    CHECK(r->refs == 1 && r->owner == (word)&refs && refs > 1);
    --refs;
    --r->refs;
}
static void release_vector(word v) {
    CHECK(outer && v == (word)(handles + count));
    outer = 0;
    for (word i = 0; i < count; ++i) release(rows + i);
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == step && reports == queues);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues);
    if (fail <= 2 && queues == 1) {
        CHECK(n == 1);
        if (fail == 2) release_vector(words[0]);
        else CHECK(!words[0]);
        return 0;
    }
    CHECK(n == 2 + consuming);
    if (fail > 2) release_vector(words[0]);
    else CHECK(!words[0]);
    if (fail > 2 && !(fail & 1)) {
        CHECK(words[1] == (word)(rows + count));
        release(rows + count);
    } else CHECK(!words[1]);
    if (consuming) {
        CHECK(words[2] == (word)&refs && refs == 2);
        --refs;
    }
    return 0;
}
int main(void) {
    for (consuming = 0; consuming <= 1; ++consuming) {
        for (fail = 0; fail <= 8; ++fail) {
            *ctx = count = outer = step = reports = queues = 0;
            refs = 1 + consuming;
            word *v = (consuming ? owned : build_rows)(ctx, 3, &refs);
            if (fail) CHECK(!v && reports == (fail <= 2 ? 2 : 1) && queues == reports);
            else {
                CHECK(v && !reports && count == 3 && step == 8 && refs == 4);
                release_vector((word)v);
            }
            CHECK(!outer && refs == 1);
            for (word i = 0; i < 3; ++i) CHECK(!rows[i].refs);
        }
    }
    return 0;
}
