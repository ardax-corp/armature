// has_float matches Width tags directly: scalar floats and records are 4 to
// 12, vectors are 19 to 24. Each indexed enum stays retained through the
// match, including the early return and malformed-object paths.
typedef unsigned long word;
enum { WIDTH_COUNT = 25 };
#if defined(__clang__)
extern _Bool scan(word *, word *) __asm__("armature::ir::has_float");
#else
extern _Bool scan(word *, word *) __asm__("\"armature::ir::has_float\"");
#endif

static word ctx[1], input[3], widths[3][3], size, reads, retains, releases, reports, queued;
static word *owner;
static word lengths, shrink;

word coil_native_len(word *array) {
    if (*ctx || array != input || owner) __builtin_trap();
    return ++lengths == shrink ? 0 : size;
}

word *coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != input || owner || index != reads || index >= size)
        __builtin_trap();
    return (word *)input[reads++];
}

word coil_native_rc(word *context, word *value, word action) {
    if (context != ctx || *ctx || !reads || value != widths[reads-1]) __builtin_trap();
    if (!action && !owner) {
        owner = value;
        ++retains;
    } else if (action == 1 && owner == value) {
        owner = 0;
        ++releases;
    } else __builtin_trap();
    return 0;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || *ctx || reports++ || reason != (shrink ? 5UL : 0UL)) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *context, word **words, word count) {
    if (context != ctx || !*ctx || !reports || queued++ || count != 1 ||
        !!shrink == !!owner || words[0] != owner) __builtin_trap();
    owner = 0;
    return 0;
}

static int check(int found, word expected_reads, word failed) {
    *ctx = reads = retains = releases = reports = queued = lengths = 0;
    return scan(ctx, input) != found || reads != expected_reads || retains != reads ||
           releases + (failed && !shrink) != reads || owner || reports != failed || queued != failed;
}

int main(void) {
    if (check(0, 0, 0)) return 1;
    size = 3;
    for (word i = 0; i < size; ++i) {
        input[i] = (word)widths[i];
        widths[i][0] = 3; // Enum header, then tag and empty payload.
    }
    for (word pos = 0; pos < size; ++pos) {
        for (word i = 0; i < WIDTH_COUNT; ++i) {
            widths[pos][1] = i;
            int found = (i >= 4 && i <= 12) || i >= 19;
            if (check(found, found ? pos + 1 : size, 0)) return 2;
        }
        widths[pos][1] = 0;
        // A non-enum object must queue its retained element exactly once.
        widths[pos][0] = 2;
        if (check(0, pos + 1, 1)) return 3;
        widths[pos][0] = 3;
        // A failed bounds check precedes acquisition of the next owner.
        shrink = pos + 2;
        if (check(0, pos, 1)) return 4;
        shrink = 0;
    }
    return 0;
}
