// Both inputs transfer an owner to optional$own, even when they alias.
// maybe_child$own keeps the fallback until it knows the selected variant.
typedef unsigned long word;
extern word optional(word *, word, word, _Bool) __asm__("optional$own");
extern word maybe_child(word *, word, word, _Bool, word) __asm__("maybe_child$own");

static word context[1], expected[4], calls, fail_call, reports, queued, pending;

static void begin(word discarded, word selected, word fallback, word leaf, word fail) {
    // Drop the unselected argument in optional$own. Some drops the
    // fallback, retains the child, then drops the parent. None drops
    // the empty word and returns the original fallback owner.
    expected[0] = discarded;
    expected[1] = selected ? fallback : 0;
    expected[2] = leaf;
    expected[3] = selected;
    pending = fail ? fallback : selected;
    fail_call = fail;
    *context = calls = reports = queued = 0;
}

word coil_native_rc(word *ctx, word object, word action) {
    if (ctx != context || *ctx || calls >= 4 || object != expected[calls] ||
        action != (calls != 2)) __builtin_trap();
    ++calls;
    if (fail_call) *ctx = 2;
    return 0;
}

word panic(word *ctx, word reason, word site) {
    if (ctx != context || reason || reports++ || queued || site != (fail_call ? 0UL : 1UL) ||
        calls != site + 1 || *ctx != (fail_call ? 2UL : 0UL)) __builtin_trap();
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *ctx, word *words, word count) {
    // Call failure leaves only the fallback. Field failure leaves only
    // the returned parent after the fallback has been released.
    if (ctx != context || *ctx != 2 || reports != 1 || queued++ ||
        count != 1 || words[0] != pending)
        __builtin_trap();
    return 0;
}

static int check(word a, word b, _Bool first, word leaf, word fallback) {
    word selected = first ? a : b, discarded = first ? b : a;
    begin(discarded, selected, fallback, leaf, 0);
    if (optional(context, a, b, first) != selected || calls != 1 || reports) return 1;

    begin(discarded, selected, fallback, leaf, 0);
    if (maybe_child(context, a, b, first, fallback) != (selected ? leaf : fallback) ||
        calls != (selected ? 4UL : 2UL) || reports) return 2;
    return 0;
}

int main(void) {
    word one[] = {2, 0, 1 << 8, 41}, two[] = {2, 0, 1 << 8, 93};
    word x = (word)one, y = (word)two;
    word left[] = {2, 0, 1 << 8, x}, right[] = {2, 0, 1, (word)&y, 1};
    word a = (word)left, b = (word)right;
    if (check(a, b, 1, x, y)) return 1;
    if (check(a, b, 0, y, x)) return 2;
    if (check(a, a, 0, x, x)) return 3;
    if (check(a, 0, 0, 0, x)) return 4;
    if (check(0, b, 1, 0, y)) return 5;
    if (check(0, 0, 1, 0, x)) return 6;
    if (check(0, b, 0, y, x)) return 7;

    begin(a, b, x, y, 1);
    if (maybe_child(context, a, b, 0, x) || calls != 1 || *context != 2 ||
        reports != 1 || queued != 1) return 8;
    right[4] = 0;
    begin(a, b, x, y, 0);
    if (maybe_child(context, b, a, 1, x) || calls != 2 || *context != 2 ||
        reports != 1 || queued != 1) return 9;
    return 0;
}
