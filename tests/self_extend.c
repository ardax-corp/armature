// Exercise Coil's actual integer prepend specialization. The bulk helper
// can stop at any index. Every path must produce exactly one copy.
typedef unsigned long word;
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
#if defined(__clang__)
#define SYMBOL(s) __asm__(s)
#else
#define SYMBOL(s) __asm__("\"" s "\"")
#endif
extern word *prepend(word *, word, word *) SYMBOL("coil::words::prepend$inst$int");
static word ctx[5], handles[20], input[17], result[18];
static word pushes, n, used, held, calls, quota, step, fail, reports, queues, reads;
static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
word *coil_native_alloc(word *c, word kind, word data, word len, word tag) {
    CHECK(c == ctx && !*ctx && !step && !kind && !data && !len && tag == 1);
    failed();
    return handles;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && v == handles && !action && !held);
    held = 1;
    return 0;
}
word coil_native_len(word *src) {
    CHECK(!*ctx && src == input);
    return n;
}
word coil_native_index(word *c, word *src, word i) {
    CHECK(c == ctx && !*ctx && src == input && i < n && i + 1 == used);
    ++reads;
    return input[i];
}
word *coil_native_array_push(word *c, word *v, word item) {
    CHECK(c == ctx && !*ctx && held && used <= n);
    CHECK(v == handles + pushes && item == (used ? input[used - 1] : 42));
    if (!failed()) {
        result[used++] = item;
        ++pushes;
    }
    return v + 1;
}
word coil_native_host(word *c, word id, word layout, word *args, word count) {
    CHECK(c == ctx && !*ctx && held && !layout);
    if (id == 113) {
        CHECK(count == 2 && args[0] == (word)handles && args[1] == n + 1);
        failed();
        return 0;
    }
    CHECK(id == 174 && count == 4 && ++calls <= 2 && args[0] == (word)(handles + 1));
    CHECK(args[1] == (word)input && args[2] == used - 1 && args[3] == n && used <= n);
    if (failed()) return n;
    word i = args[2];
    while (i < n && i - args[2] < quota) result[used++] = input[i++];
    return i;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == step && reports == queues);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word count) {
    CHECK(c == ctx && *ctx && reports == ++queues && count == 1);
    CHECK(words[0] == (held ? (word)(handles + pushes) : 0));
    held = 0;
    return 0;
}
static word run(void) {
    *ctx = pushes = used = held = step = calls = reports = queues = reads = 0;
    word *v = prepend(ctx, 42, input);
    if (fail) CHECK(!v && !held && reports == (fail <= 2 ? 2 : 1) && reports == queues);
    else {
        CHECK(held && !reports && used == n + 1 && v == handles + 1 + reads);
        CHECK(calls == (n == 0 ? 0 : quota >= n ? 1 : 2));
        CHECK(reads == (n > 2 * quota ? n - 2 * quota : 0));
    }
    if (used) CHECK(result[0] == 42);
    for (word i = 1; i < used; ++i) CHECK(result[i] == input[i - 1]);
    return step;
}
int main(void) {
    for (word i = 0; i < 17; ++i) input[i] = i * 987654321UL - 7;
    for (n = 0; n <= 17; ++n) {
        for (quota = 0; quota <= n; ++quota) {
            fail = 0;
            word steps = run();
            for (fail = 1; fail <= steps; ++fail) run();
        }
    }
    return 0;
}
