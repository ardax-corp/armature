// The constructor returns its one retained handle, never the host result.
typedef unsigned long word;
#if defined(__clang__)
#define SYMBOL(s) __asm__(s)
#else
#define SYMBOL(s) __asm__("\"" s "\"")
#endif
#define DECLARE(s) \
    extern word *empty_##s(word *) SYMBOL("Vec::new$" #s); \
    extern word *reserve_##s(word *, word) SYMBOL("Vec::with_capacity$" #s)
DECLARE(scalar);
DECLARE(ptr);
DECLARE(bytes);
extern word *begin(word *, word *) SYMBOL("string::formatting::begin");
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], vector, storage, capacity, fail, allocated, kept, reserved, reported, queued;

static word text;
word coil_native_len(word *input) {
    CHECK(input == &text && !*ctx);
    return text;
}
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !kind && !data && !n && tag == storage && !allocated++);
    if (fail == 1) *ctx = 2;
    return &vector;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && allocated && v == &vector && !action && !kept++);
    return 0;
}
word coil_native_host(word *c, word id, word layout, word *args, word n) {
    CHECK(c == ctx && !*ctx && kept && id == 113 && !layout && n == 2 && !reserved++);
    CHECK(args[0] == (word)&vector && args[1] == capacity);
    if (fail == 2) *ctx = 2;
    return 42;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail && reported == queued);
    ++reported;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reported && !queued++ && n == 1);
    CHECK(words[0] == (kept ? (word)&vector : 0));
    return 0;
}
static void run(word *(*empty)(word *), word *(*reserve)(word *, word)) {
    for (word sized = 0; sized <= 1; ++sized) {
        for (fail = 0; fail <= 1 + sized; ++fail) {
            *ctx = allocated = kept = reserved = reported = queued = 0;
            word *result = sized ? reserve(ctx, capacity) : empty(ctx);
            CHECK(result == (fail ? 0 : &vector) && allocated && kept == (fail != 1));
            CHECK(reserved == (sized && kept) && reported == !!fail && queued == (sized && fail));
        }
    }
}
int main(void) {
    storage = 1;
    capacity = 0;
    run(empty_scalar, reserve_scalar);
    storage = 2;
    capacity = 37;
    run(empty_ptr, reserve_ptr);
    storage = 3;
    capacity = (1UL << 33) + 1;
    run(empty_bytes, reserve_bytes);
    // begin borrows text and returns Vec::with_capacity(text.len() + 16).
    // Only the callee owns a cleanup slot. Both frames report failures.
    text = 19;
    capacity = text + 16;
    for (fail = 0; fail <= 2; ++fail) {
        *ctx = allocated = kept = reserved = reported = queued = 0;
        CHECK(begin(ctx, &text) == (fail ? 0 : &vector));
        CHECK(allocated && kept == (fail != 1) && reserved == kept);
        CHECK(reported == (fail ? 2 : 0) && queued == !!fail);
    }
    return 0;
}
