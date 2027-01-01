// Every push moves the vector. A failed push must queue the old handle.
typedef unsigned long word;
typedef word *(*builder)(word *, word, _Bool, double);
extern word *build3(word *, word, _Bool, double);
extern word *build16(word *, word, _Bool, double);
extern word *build_twice(word *, word, _Bool, double);

static word ctx[5], handles[7], width, twice, n, fail, calls, owners, pushes, reports, cleanups;
extern word *collect3(word *, word *, word);
static word input[] = {1, (word)-2, 3};
static word collecting, reserves, reads, scratch;
static const word nan_bits = 0x7ff80000deadbeefUL;

word coil_native_alloc(word *context, word kind, word *words, word count, word extra) {
    if (context != ctx || *ctx || kind != 9 || words || count || extra != width || calls++)
        __builtin_trap();
    if (fail == 1) *ctx = 2;
    return (word)handles;
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx || action || value != (word)handles || calls != 1 || owners++)
        __builtin_trap();
    return 0;
}

word coil_native_lane_push_wide(word *context, word *array, const word *row, word columns) {
    if (context != ctx || *ctx || owners != 1 || pushes >= n * (1 + twice) ||
        array != handles + pushes || !row || ((word)row & 7) || columns != width)
        __builtin_trap();
    if (pushes && scratch != (word)row) __builtin_trap();
    scratch = (word)row;
    if (collecting) {
        union { double value; word bits; } weight = {(double)(long)input[pushes]};
        if (reads != pushes + 1 || row[0] != input[pushes] || row[1] != (pushes == 1) ||
            row[2] != weight.bits) __builtin_trap();
    } else if (twice && (pushes & 1)) {
        if (row[0] != n || row[1] || row[2] != 0xbfe0000000000000UL) __builtin_trap();
    } else {
        if (row[0] != (pushes >> twice) || row[width - 2] != 1 || row[width - 1] != nan_bits)
            __builtin_trap();
        if (width == 16) {
            for (word i = 1; i <= 12; ++i)
                if (row[i] != i + 1) __builtin_trap();
            if (row[13] != n) __builtin_trap();
        }
    }
    ++pushes;
    if (fail == pushes + 1) *ctx = 2;
    return (word)(handles + pushes);
}

word coil_native_len(word *array) {
    if (*ctx || array != input || !collecting) __builtin_trap();
    // After one element the next bounds check sees a shorter input.
    return fail == 12 && reads == 1 ? 1 : n;
}

word coil_native_host(word *context, word id, word layout, word *args, word count) {
    if (context != ctx || *ctx || id != 113 || layout || count != 2 || !collecting ||
        owners != 1 || args[0] != (word)handles || args[1] != n || reserves++) __builtin_trap();
    if (fail == 10) *ctx = 2;
    return 0;
}

word coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != input || !reserves || index != reads ||
        index >= n || reads != pushes) __builtin_trap();
    if (fail == 11 && index == 1) *ctx = 2;
    return input[reads++];
}

word panic(word *context, word reason, word site) {
    word expected;
    if (collecting) {
        expected = fail == 10 ? 11 : 12;
    } else {
        expected = twice ? 6 : width == 16 ? 3 : 0;
        if (pushes) expected += 1 + (twice && !(pushes & 1));
    }
    if (context != ctx || *ctx != (fail == 12 ? 0UL : 2UL) || reason != (fail == 12 ? 5UL : 0UL) ||
        site != expected || reports++) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *context, word *words, word count) {
    word live = fail == 1 ? 0 : (word)(handles + (fail >= 10 ? pushes : pushes - 1));
    if (context != ctx || *ctx != 2 || reports != 1 || count != 1 || cleanups++ ||
        words[0] != live) __builtin_trap();
    return 0;
}

static int check(builder run) {
    union { word bits; double value; } nan = {nan_bits};
    width = run == build16 ? 16 : 3;
    twice = run == build_twice;
    for (n = 0; n <= 3; n += 3) {
        word total = n * (1 + twice);
        // Success, allocation failure, then failure at each possible push.
        for (fail = 0; fail <= total + 1; ++fail) {
            *ctx = calls = owners = pushes = reports = cleanups = 0;
            word *out = run(ctx, n, 1, nan.value);
            if (out != (fail ? 0 : handles + total) || calls != 1 || owners != (fail != 1) ||
                pushes != (fail ? fail - 1 : total) || reports != !!fail ||
                cleanups != !!fail || *ctx != (fail ? 2UL : 0UL)) return 0;
        }
    }
    return 1;
}

static int collect(word enabled, word failure, word expected_reads, word expected_pushes) {
    collecting = 1;
    n = width = 3;
    fail = failure;
    *ctx = calls = owners = pushes = reports = cleanups = reads = reserves = twice = 0;
    word *out = collect3(ctx, input, enabled);
    return out == (fail ? 0 : handles + expected_pushes) && calls == 1 && owners == 1 &&
           reserves == enabled && reads == expected_reads && pushes == expected_pushes &&
           reports == !!fail && cleanups == !!fail && *ctx == (fail ? 2UL : 0UL);
}

int main(void) {
    if (!check(build3)) return 1;
    if (!check(build16)) return 2;
    if (!check(build_twice)) return 3;
    if (!collect(0, 0, 0, 0) || !collect(1, 0, 3, 3)) return 4;
    if (!collect(1, 10, 0, 0) || !collect(1, 11, 2, 1)) return 5;
    if (!collect(1, 12, 1, 1)) return 6;
    return 0;
}
