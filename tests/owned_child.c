typedef unsigned long word;
typedef word producer(word *, word, word, _Bool);
typedef word consumer(word *, word, word, _Bool, word);
extern producer optional __asm__("optional$own");
extern producer outcome __asm__("outcome$own");
extern consumer maybe_child __asm__("maybe_child$own");
extern consumer success_child __asm__("success_child$own");
extern consumer error_child __asm__("error_child$own");

static word call_site;
static word context[1], expected[4], calls, fail_call, reports, queued, pending;

static void begin(word discarded, word selected, word fallback, word leaf, word fail) {
    // Both arguments transfer owners, even if they alias. The producer
    // drops one. On a hit, drop the fallback and retain the child before
    // dropping the encoded parent. On a miss, transfer the fallback.
    expected[0] = discarded;
    expected[1] = leaf ? fallback : selected;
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
    if (ctx != context || reason || reports++ || queued ||
        site != call_site + !fail_call || calls != (fail_call ? 1UL : 2UL) ||
        *ctx != (fail_call ? 2UL : 0UL)) __builtin_trap();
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

static int check(producer *pick, consumer *read, word a, word b, _Bool first,
                 word leaf, word fallback) {
    word selected = first ? a : b, discarded = first ? b : a;
    begin(discarded, selected, fallback, leaf, 0);
    if (pick(context, a, b, first) != selected || calls != 1 || reports) return 1;

    begin(discarded, selected, fallback, leaf, 0);
    if (read(context, a, b, first, fallback) != (leaf ? leaf : fallback) ||
        calls != (leaf ? 4UL : 2UL) || reports) return 2;
    return 0;
}

static int failures(consumer *read, word site, word discarded, word invalid, word fallback) {
    call_site = site;
    for (word fail = 0; fail < 2; ++fail) {
        // The parent has no readable field. On a failed producer call
        // the guard must never run and only the fallback may be queued.
        begin(discarded, invalid, fallback, fallback, fail);
        if (read(context, invalid, discarded, 1, fallback) || *context != 2 ||
            calls != (fail ? 1UL : 2UL) ||
            reports != 1 || queued != 1) return 1;
    }
    return 0;
}

int main(void) {
    word one[] = {2, 0, 1 << 8, 41}, two[] = {2, 0, 1 << 8, 93};
    word x = (word)one, y = (word)two;
    word left[] = {2, 0, 1 << 8, x}, right[] = {2, 0, 1, (word)&y, 1};
    word a = (word)left, b = (word)right;
    if (check(optional, maybe_child, a, b, 1, x, y)) return 1;
    if (check(optional, maybe_child, a, b, 0, y, x)) return 2;
    if (check(optional, maybe_child, a, a, 0, x, x)) return 3;
    if (check(optional, maybe_child, a, 0, 0, 0, x)) return 4;
    if (check(optional, maybe_child, 0, b, 1, 0, y)) return 5;
    if (check(optional, maybe_child, 0, 0, 1, 0, x)) return 6;
    if (check(optional, maybe_child, 0, b, 0, y, x)) return 7;

    if (check(outcome, success_child, a, b | 1, 1, x, y)) return 8;
    if (check(outcome, success_child, a, b | 1, 0, 0, x)) return 9;
    if (check(outcome, error_child, a, b | 1, 0, y, x)) return 10;
    if (check(outcome, error_child, a, b | 1, 1, 0, y)) return 11;
    if (check(outcome, error_child, a | 1, a, 1, x, x)) return 12;
    if (check(outcome, success_child, a | 1, a, 0, x, x)) return 13;
    if (check(outcome, error_child, b | 1, b | 1, 1, y, y)) return 14;

    right[4] = 0;
    if (failures(maybe_child, 0, a, b, x)) return 15;
    if (failures(success_child, 2, a | 1, b, x)) return 16;
    if (failures(error_child, 4, a, b | 1, x)) return 17;
    return 0;
}
