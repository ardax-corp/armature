// Exercise both release homes in a nested search. Equal handles in two
// slots are two independent owners, even if the input vectors alias.
typedef unsigned long word;
extern _Bool overlap(word *, word *, word *);

static word ctx[1], left[2], right[2], owners[2];
static word depth, lengths, shrink, comparisons, fail, reports, queued;

word coil_native_len(word *array) {
    if (*ctx || (array != left && array != right)) __builtin_trap();
    return ++lengths == shrink ? 0 : 2;
}

word coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || index >= 2 || depth >= 2) __builtin_trap();
    return array[index];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx || !value) __builtin_trap();
    if (!action && depth < 2) owners[depth++] = value;
    else if (action == 1 && depth && owners[depth-1] == value) owners[--depth] = 0;
    else __builtin_trap();
    return 0;
}

word coil_native_str_eq(word *context, word a, word b) {
    if (context != ctx || *ctx || depth != 2 || owners[0] != a || owners[1] != b)
        __builtin_trap();
    if (++comparisons == fail) *ctx = 2;
    return a == b;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || reports++ || queued || reason != (shrink ? 5UL : 0UL))
        __builtin_trap();
    if (shrink ? (*ctx || depth >= 2) : (!*ctx || depth != 2)) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *context, word *words, word count) {
    if (context != ctx || !*ctx || !reports || queued++ || count != 2 ||
        words[0] != owners[0] || words[1] != owners[1]) __builtin_trap();
    while (depth) owners[--depth] = 0;
    return 0;
}

static int check(word *other, int found, word checks) {
    *ctx = lengths = comparisons = reports = queued = 0;
    int result = overlap(ctx, left, other);
    int failed = shrink || fail;
    return result != found || depth || reports != (word)failed ||
           queued != (word)failed || comparisons != checks;
}

int main(void) {
    left[0] = 11;
    left[1] = 22;
    right[0] = 33;
    right[1] = 44;
    if (check(right, 0, 4) || check(left, 1, 1)) return 1;
    // Fail an outer read, then an inner read with only the outer owner.
    shrink = 3;
    if (check(right, 0, 0)) return 2;
    shrink = 4;
    if (check(right, 0, 0)) return 3;
    shrink = 0;
    right[1] = 22;
    if (check(right, 1, 4)) return 4;
    for (fail = 1; fail <= 4; ++fail)
        if (check(right, 0, fail)) return 5;
    fail = 1;
    return check(left, 0, 1);
}
