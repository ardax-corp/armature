// Move the vector on every successful push so stale handles are observable.
typedef unsigned long word;
#if defined(__clang__)
#define SYMBOL(s) __asm__(s)
#else
#define SYMBOL(s) __asm__("\"" s "\"")
#endif
extern word *filled(word *, word, word) SYMBOL("armature::flow::filled");
extern word *remap(word *, word *, word *) SYMBOL("armature::passes::remap_args");
extern word *scratch(word *) SYMBOL("armature::cse::scratch");
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], handles[65], args[] = {3, 2, 0, 1}, mapping[] = {3, 8, 5, 6};
static word capacity, count, allocated, kept, reserved, fail, reports, queues, mapped;
static word object[4], wrapped, object_allocated, object_kept;
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    if (kind == 3) {
        CHECK(c == ctx && !*ctx && wrapped && count == 64 && kept && !object_allocated++);
        CHECK(!data && n == 1 && (tag >> 32) == 2 && !object[3]);
        if (fail == 5) *ctx = 2;
        return object;
    }
    CHECK(c == ctx && !*ctx && !kind && !data && !n && tag == 1 && !allocated++);
    if (fail == 1) *ctx = 2;
    return handles;
}
word coil_native_rc(word *c, word *v, word action) {
    if (v == object) {
        CHECK(c == ctx && !*ctx && object_allocated && !action && !object_kept++ && !object[3]);
        return 0;
    }
    CHECK(c == ctx && !*ctx && allocated && v == handles && !action && !kept++);
    return 0;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && kept && id == 113 && !layout && n == 2 && !reserved++);
    CHECK(a[0] == (word)handles && a[1] == capacity);
    if (fail == 2) *ctx = 2;
    return 0;
}
word coil_native_len(word *v) {
    CHECK(!*ctx);
    if (mapped && (v == args || v == mapping)) return *v;
    CHECK(v == handles + count);
    return count;
}
word coil_native_index(word *c, word *v, word i) {
    CHECK(c == ctx && !*ctx && mapped && (v == args || v == mapping) && i < *v);
    return v[i + 1];
}
word *coil_native_array_push(word *c, word *v, word value) {
    CHECK(c == ctx && !*ctx && reserved && v == handles + count && count < capacity);
    CHECK(value == (mapped ? mapping[args[count + 1] + 1] : ~0UL));
    if (fail == 3 && count == 2) {
        *ctx = 2;
        return handles + count + 1;
    }
    return handles + ++count;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && fail && reports == queues);
    if (fail == 4) {
        CHECK(reason == 5 && !*ctx);
        *ctx = 2;
    } else CHECK(!reason && *ctx);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == queues + 1 && n == 1);
    // Failed construction never transfers a handle to the caller.
    CHECK(words[0] == (kept && !queues ? (word)(handles + count) : 0));
    ++queues;
    return 0;
}
static void run(void) {
    *ctx = count = allocated = kept = reserved = reports = queues = 0;
    object[3] = object_allocated = object_kept = 0;
    word *v = wrapped ? scratch(ctx) : mapped ? remap(ctx, args, mapping) : filled(ctx, capacity, ~0UL);
    CHECK(allocated && kept == (fail != 1) && reserved == kept);
    CHECK(v == (fail ? 0 : wrapped ? object : handles + capacity));
    CHECK(count == (!fail || fail == 5 ? capacity : fail >= 3 ? 2 : 0));
    CHECK(object_allocated == (wrapped && (!fail || fail == 5)));
    CHECK(object_kept == (wrapped && !fail));
    CHECK(object[3] == (object_kept ? (word)(handles + capacity) : 0));
    CHECK(reports == (!fail ? 0 : fail <= 2 ? 2 : 1) && queues == reports);
}
int main(void) {
    run();
    for (mapped = 0; mapped <= 1; ++mapped) {
        capacity = mapped ? 3 : 4;
        for (fail = 0; fail <= 3; ++fail) run();
    }
    mapped = 1;
    fail = 4;
    args[3] = 3;
    run();
    mapped = 0;
    wrapped = 1;
    capacity = 64;
    for (fail = 0; fail <= 3; ++fail) run();
    fail = 5;
    run();
    return 0;
}
