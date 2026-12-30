// Each append relocates just one vector. On failure the helper returns
// a bogus new handle and leaves the previous owner intact.
typedef unsigned long word;
extern word *fill_buffers(word *, word);
extern word *pack_buffers(word *, word);
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], handles[2][8], object[6], count[2], refs[3];
static word packed, size, allocated, fail, step, reports, queues;

static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !data && allocated < 3);
    word i = allocated++;
    failed();
    if (i < 2) {
        CHECK(!kind && !n && tag == (packed && i ? 3 : 1));
        return handles[i];
    }
    CHECK(kind == 3 && n == 3 && (tag >> 32) == 41);
    CHECK(count[0] == size && count[1] == size);
    return object;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    word i = v == object ? 2 : v == handles[0] + count[0] ? 0 : 1;
    CHECK(i < allocated && (i == 2 || v == handles[i] + count[i]));
    if (action) {
        CHECK(i == 0 && refs[i] == 2 && object[5] == (word)(handles[1] + size));
        --refs[i];
    } else {
        CHECK(!refs[i] || (i == 0 && allocated == 3 && refs[2] == 1 && refs[i] == 1));
        ++refs[i];
    }
    return 0;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 && a[1] == size);
    CHECK(allocated && a[0] == (word)handles[allocated - 1] && refs[allocated - 1] == 1);
    failed();
    return 0;
}
word *coil_native_array_push(word *c, word *v, word value) {
    word i = count[0] != count[1], j = count[i];
    CHECK(c == ctx && !*ctx && allocated == 2 && j < size && refs[i] == 1);
    word expected = packed ? (j + 254) & 255 : j * j;
    CHECK(v == handles[i] + j && value == (i ? expected : j));
    if (!failed()) ++count[i];
    return v + 1;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && step == fail && reports == queues);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues);
    if (fail <= 4 && queues == 1) {
        word i = allocated - 1;
        CHECK(n == 1 && words[0] == (fail % 2 ? 0 : (word)handles[i]));
        refs[i] = 0;
    } else {
        CHECK(n == 2);
        for (word i = 0; i < 2; ++i) {
            CHECK(words[i] == (fail > 2 * i + 2 ? (word)(handles[i] + count[i]) : 0));
            refs[i] = 0;
        }
    }
    return 0;
}
static void run(void) {
    for (size = 0; size <= 7; ++size) {
        for (fail = 0; fail <= 5 + 2 * size; ++fail) {
            *ctx = allocated = step = reports = queues = count[0] = count[1] = 0;
            refs[0] = refs[1] = refs[2] = object[3] = object[4] = object[5] = 0;
            word *v = packed ? pack_buffers(ctx, size) : fill_buffers(ctx, size);
            if (fail) {
                CHECK(!v && reports == (fail <= 4 ? 2 : 1) && reports == queues);
                CHECK(!refs[0] && !refs[1] && !refs[2] && !object[4] && !object[5]);
            } else {
                CHECK(v == object && v[3] == size && !reports && !queues);
                CHECK(v[4] == (word)(handles[0] + size) && v[5] == (word)(handles[1] + size));
                CHECK(refs[0] == 1 && refs[1] == 1 && refs[2] == 1);
            }
        }
    }
}

int main(void) {
    for (packed = 0; packed <= 1; ++packed) run();
    return 0;
}
