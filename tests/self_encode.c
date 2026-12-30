// The second append must use the relocated result of the first one.
typedef unsigned long word;
extern word *encode_words(word *, word *);
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
extern word *shifted_flags(word *, word *, long, word);
static int flags;
static word ctx[5], input[] = {4660, ~0UL, 65536}, handles[7];
static word expected[] = {52, 18, 255, 255, 0, 0};
static word fail, count, reads, reports, queued, kept;

word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !kind && !data && !n && tag == 3);
    return handles;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && !action && v == handles && !kept++);
    return 0;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && kept && id == 113 && !layout && n == 2);
    CHECK(a[0] == (word)handles && a[1] == (flags ? 2UL : 3UL));
    return 0;
}
word coil_native_len(word *v) {
    CHECK(!*ctx && v == input);
    return 3;
}
word coil_native_index(word *c, word *v, word i) {
    CHECK(c == ctx && !*ctx && v == input && i < 3 && i == reads++ + flags);
    return input[i];
}
word *coil_native_array_push(word *c, word *v, word value) {
    CHECK(c == ctx && !*ctx && v == handles + count && count < 6);
    if (flags) {
        CHECK(reads == count + 1 && value == (input[reads] != 0));
    } else {
        CHECK(reads == count / 2 + 1 && value == expected[count]);
    }
    if (fail == count + 1) *ctx = 2;
    else ++count;
    return v + 1;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == count + 1 && !reports++);
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports && !queued++ && n == 1);
    CHECK(words[0] == (word)(handles + count));
    return 0;
}
static void exercise(word size) {
    for (fail = 0; fail <= size; ++fail) {
        *ctx = count = reads = reports = queued = kept = 0;
        word *v = flags ? shifted_flags(ctx, input, 1, 2) : encode_words(ctx, input);
        CHECK(kept && count == (fail ? fail - 1 : size));
        CHECK(v == (fail ? 0 : handles + size) && reports == !!fail && reports == queued);
    }
}

int main(void) {
    exercise(6);
    flags = 1;
    // A nonzero word must become exactly one before packing.
    exercise(2);
    input[1] = 0;
    input[2] = 2;
    exercise(2);
    return 0;
}
