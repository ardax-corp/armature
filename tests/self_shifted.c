// The host reports an absolute source position. The scalar continuation
// must use a relative index, even when no part of the range was copied.
typedef unsigned long word;
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
extern word *shifted(word *, word *, long, word);
extern word *shifted_bytes(word *, word *, long, word);
extern word *shifted_doubles(word *, word *, long, word);
extern word *shifted_singles(word *, word *, long, word);
static word *(*copy_range)(word *, word *, long, word);
static int packed;
static word views, input[19];

static word rounded(word bits) {
    union { double f; word u; } v = {.u = bits};
    v.f = (float)v.f;
    return v.u;
}

static word expected(word i) {
    return copy_range == shifted_singles ? rounded(input[i]) : input[i];
}

static word ctx[5], result[19], handles[20];
static long offset;
static word count, quota, copied, reads, pushes, calls, fail, reports, queued;
static word bad, held;

word *coil_native_alloc(word *c, word kind, word data, word len, word tag) {
    CHECK(c == ctx && !*ctx && !held && !kind && !data && !len &&
          tag == (copy_range == shifted_singles ? 5UL : copy_range == shifted_bytes ? 3UL : 1UL));
    return handles;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && v == handles && !action && !held);
    held = 1;
    return 0;
}
long coil_native_view(word *src, word store, word *out) {
    CHECK(copy_range == shifted_singles && !store && !*ctx && src == input && !views++);
    // The guard must never dereference the view or keep it across a call.
    out[0] = 0;
    out[1] = 19;
    return packed ? -3 : 1;
}
word coil_native_len(word *src) {
    CHECK(!*ctx && src == input);
    return 19;
}
word coil_native_index(word *c, word *src, word i) {
    CHECK(c == ctx && !*ctx && src == input && i < 19);
    CHECK(i == (word)offset + copied + reads);
    ++reads;
    if (fail == 4 && reads == 2) {
        *ctx = 2;
        return ~0UL;
    }
    return input[i];
}
word *coil_native_array_push(word *c, word *v, word item) {
    CHECK(c == ctx && !*ctx && held && v == handles + pushes && reads == pushes + 1);
    CHECK(copied + pushes < count && item == expected(offset + copied + pushes));
    if (fail == 2 && pushes == 1) {
        *ctx = 2;
        return v + 1;
    }
    result[copied + pushes++] = item;
    return v + 1;
}
word coil_native_host(word *c, word id, word layout, word *args, word n) {
    CHECK(c == ctx && !*ctx && held && !layout && args[0] == (word)handles);
    if (id == 113) {
        CHECK(n == 2 && args[1] == count);
        return 0;
    }
    CHECK(copy_range != shifted_singles || (packed && views));
    CHECK(id == 174 && n == 4 && !calls++ && !bad && count);
    CHECK(args[1] == (word)input && args[2] == (word)offset);
    CHECK(args[3] == (word)offset + count && args[3] <= 19);
    if (fail == 1) {
        *ctx = 2;
        // A failed host's return word must never reach index arithmetic.
        return 1UL << 63;
    }
    // A broken host with no pending panic must still hit the checked
    // subtraction, rather than wrapping the resume index.
    if (fail == 3) return 1UL << 63;
    for (; copied < quota; ++copied) result[copied] = input[offset + copied];
    return offset + copied;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && !reports++);
    if (fail == 3) {
        CHECK(!*ctx && reason == 1 && calls == 1);
        *ctx = 2;
    } else if (bad) {
        CHECK(!*ctx && reason == 5 && !calls);
        *ctx = 2;
    } else CHECK(fail && *ctx && !reason);
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == 1 && !queued++ && n == 1);
    CHECK(held && words[0] == (word)(handles + pushes));
    held = 0;
    return 0;
}
static void run(void) {
    views = *ctx = copied = reads = pushes = calls = reports = queued = held = 0;
    word *v = copy_range(ctx, input, offset, count);
    if (fail || bad) {
        CHECK(!v && !held && reports == 1 && queued == 1);
        if (fail == 1 || fail == 3) CHECK(calls == 1 && !reads && !pushes);
        if (fail == 2 || fail == 4) CHECK(reads == 2 && pushes == 1);
        if (bad) CHECK(pushes == (offset < 0 || offset > 19 ? 0 : (word)(19 - offset)));
    } else {
        CHECK(v == handles + pushes && held && !reports && !queued);
        CHECK(views == (copy_range == shifted_singles && count != 0));
        CHECK(calls == (count != 0 && (copy_range != shifted_singles || packed)) &&
              copied == quota && reads == count - quota);
        CHECK(pushes == reads);
    }
    for (word i = 0; i < copied + pushes; ++i) CHECK(result[i] == expected(offset + i));
}
static void exercise(void) {
    bad = 0;
    for (offset = 0; offset <= 19; ++offset) {
        for (count = 0; count <= (word)(19 - offset); ++count) {
            for (quota = 0; quota <= count; ++quota) {
                fail = 0;
                run();
                if (count - quota >= 2) {
                    fail = 2;
                    run();
                    fail = 4;
                    run();
                }
            }
            if (count) {
                fail = 1;
                run();
            }
        }
    }
    offset = 1;
    count = 2;
    fail = 3;
    run();
    fail = quota = 0;
    bad = 1;
    count = 4;
    for (offset = 16; offset <= 20; ++offset) run();
    offset = -1;
    run();
    offset = 0x7fffffffffffffffL;
    run();
}

int main(void) {
    copy_range = shifted;
    for (word i = 0; i < 19; ++i) input[i] = 37 * i - 480;
    exercise();
    copy_range = shifted_bytes;
    for (word i = 0; i < 19; ++i) input[i] = (i * 51) & 255;
    exercise();
    // If the runtime widened the source, forward each entire word.
    // Neither a partial copy nor the scalar tail may truncate it.
    input[1] = 256;
    input[2] = ~0UL;
    exercise();
    static const word values[] = {
        0, 1UL << 63, 0x7ff0000000000000UL, 0xfff0000000000000UL,
        0x3ff0000010000000UL, 0x3ff0000010000001UL, 0x3fb999999999999aUL,
        0xb6a0000000000000UL, 0x3690000000000000UL, 0x7fefffffffffffffUL,
    };
    for (word i = 0; i < 19; ++i) input[i] = values[i % 10];
    copy_range = shifted_doubles;
    exercise();
    copy_range = shifted_singles;
    // The host must be skipped for a word view. Each double
    // must pass through the original fround32 before the scalar append.
    bad = fail = quota = offset = 0;
    count = 19;
    run();
    fail = 2;
    run();
    packed = 1;
    for (word i = 0; i < 19; ++i) input[i] = rounded(input[i]);
    exercise();
    return 0;
}
