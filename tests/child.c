// The selected parent owns the leaf until a returned leaf has been
// retained, or until a scalar read has finished.
typedef unsigned long word;
extern word child(word *, word, word, _Bool);
extern word value(word *, word, word, _Bool);
extern word maybe_child(word *, word, word, _Bool, word);

extern word success_child(word *, word, word, _Bool, word);
extern word error_child(word *, word, word, _Bool, word);

static word miss;
static word context[1], owner, result, calls, fail_call, reports, location, queued;

word coil_native_rc(word *ctx, word object, word action) {
    if (ctx != context || *ctx || ++calls > 3) __builtin_trap();
    // Release on step two for scalar reads and misses, on step three
    // when the leaf must first acquire an independent owner.
    word release = !miss && result ? 3 : 2;
    word expected = calls == 1 || calls == release ? owner : result;
    if (object != expected || action != (calls == release)) __builtin_trap();
    if (fail_call) *ctx = 2;
    return 0;
}

word panic(word *ctx, word reason, word site) {
    if (ctx != context || reason || calls != 1 || reports++ || queued ||
        *ctx != (fail_call ? 2UL : 0UL)) __builtin_trap();
    location = site;
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *ctx, word *words, word count) {
    if (ctx != context || *ctx != 2 || reports != 1 || queued++ ||
        count != 1 || words[0] != (fail_call ? 0 : owner)) __builtin_trap();
    return 0;
}

static void begin(word parent, word leaf, word fail) {
    miss = !parent;
    owner = parent;
    result = leaf;
    fail_call = fail;
    *context = calls = reports = queued = 0;
}

static int failed(word returned, word site) {
    return returned || *context != 2 || reports != 1 || queued != 1 ||
           calls != 1 || location != site;
}

static int check(word a, word b, _Bool first, word leaf, word x, word fallback) {
    word parent = first ? a : b;
    begin(parent, leaf, 0);
    if (child(context, a, b, first) != leaf || calls != 3 || reports) return 1;
    begin(parent, 0, 0);
    if (value(context, a, b, first) != x || calls != 2 || reports) return 2;
    begin(parent, leaf, 0);
    if (maybe_child(context, a, b, first, fallback) != leaf || calls != 3 || reports) return 3;
    begin(0, fallback, 0);
    if (maybe_child(context, parent, 0, 0, fallback) != fallback || calls != 3 || reports)
        return 4;
    return 0;
}

int main(void) {
    word small[] = {2, 0, 1 << 8, 41};
    word slots[] = {93};
    word large[] = {2, 0, 1, (word)slots, 1};
    word x = (word)small, y = (word)large;
    word left[] = {2, 0, 1 << 8, x};
    word right[] = {2, 0, 1, (word)&y, 1};
    word a = (word)left, b = (word)right;
    if (check(a, b, 1, x, 41, y)) return 1;
    if (check(a, b, 0, y, 93, x)) return 2;
    if (check(a, a, 0, x, 41, x)) return 3;

    begin(a, x, 0);
    if (success_child(context, a, b | 1, 1, y) != x || calls != 3 || reports) return 11;
    begin(b | 1, y, 0);
    if (error_child(context, a, b | 1, 0, x) != y || calls != 3 || reports) return 12;
    begin(b | 1, x, 0);
    miss = 1;
    if (success_child(context, a, b | 1, 0, x) != x || calls != 3 || reports) return 13;
    begin(a, y, 0);
    miss = 1;
    if (error_child(context, a, b | 1, 1, y) != y || calls != 3 || reports) return 14;

    // A failed producer has no owner to queue.
    begin(a, x, 1);
    if (failed(child(context, a, b, 1), 0)) return 4;
    begin(b, 0, 1);
    if (failed(value(context, a, b, 0), 2)) return 5;
    begin(a, x, 1);
    if (failed(maybe_child(context, a, 0, 1, y), 5)) return 6;

    // Both failed reads must queue the parent, including when its
    // borrowed leaf has already been loaded.
    right[4] = 0;
    begin(b, y, 0);
    if (failed(child(context, a, b, 0), 1)) return 7;
    begin(b, 0, 0);
    if (failed(value(context, a, b, 0), 3)) return 8;
    begin(b, y, 0);
    if (failed(maybe_child(context, 0, b, 0, x), 6)) return 9;
    begin(b, y, 0);
    if (failed(success_child(context, b, a | 1, 1, x), 8)) return 15;
    begin(b | 1, y, 0);
    if (failed(error_child(context, a, b | 1, 0, x), 10)) return 16;
    right[4] = 1;
    large[4] = 0;
    begin(b, 0, 0);
    if (failed(value(context, a, b, 0), 4)) return 10;
    return 0;
}
