typedef unsigned long word;
typedef word consumer(word *, word, word, _Bool, word);
extern consumer picked_value __asm__("picked_value$own");
extern consumer picked_failure __asm__("picked_failure$own");
extern consumer picked_success __asm__("picked_success$own");

static word context[1], drops[2], calls, fail_call, call_site, reports, queued, pending;

word coil_native_rc(word *ctx, word object, word action) {
    // All three inputs transfer owners. No path should need a retain.
    if (ctx != context || *ctx || action != 1 || calls >= 2 || object != drops[calls])
        __builtin_trap();
    ++calls;
    if (fail_call) *ctx = 2;
    return 0;
}

word panic(word *ctx, word reason, word site) {
    if (ctx != context || *ctx != 2 || reason || calls != 1 || site != call_site ||
        reports++ || queued) __builtin_trap();
    return 0;
}

word queue_cleanup(word *ctx, word *words, word count) {
    // Both options or results were consumed by the producer. Only the
    // fallback is still owned by this frame when the call fails.
    if (ctx != context || *ctx != 2 || reports != 1 || queued++ ||
        count != 1 || words[0] != pending) __builtin_trap();
    return 0;
}

static int check(consumer *read, word site, word hit, word miss, word fallback) {
    call_site = site;
    pending = fallback;
    for (int first = 0; first < 2; ++first) {
        word a = first ? hit : miss, b = first ? miss : hit;
        // The producer first drops the rejected input. On a hit the
        // consumer drops the fallback and transfers the untagged payload.
        drops[0] = miss;
        drops[1] = fallback;
        *context = calls = fail_call = reports = queued = 0;
        if (read(context, a, b, first, fallback) != (hit & ~1UL) ||
            calls != 2 || reports) return 1;

        // On a miss, release the selected word with its encoding intact.
        drops[0] = hit;
        drops[1] = miss;
        calls = 0;
        if (read(context, a, b, !first, fallback) != fallback ||
            calls != 2 || reports) return 2;

        fail_call = 1;
        for (int take = 0; take < 2; ++take) {
            drops[0] = take ? b : a;
            *context = calls = reports = queued = 0;
            if (read(context, a, b, take, fallback) || calls != 1 ||
                *context != 2 || reports != 1 || queued != 1) return 3;
        }
    }
    return 0;
}

int main(void) {
    word tokens[3];
    word a = (word)&tokens[0], b = (word)&tokens[1], c = (word)&tokens[2];
    if (check(picked_value, 0, a, 0, c)) return 1;
    if (check(picked_failure, 1, a | 1, b, c)) return 2;
    if (check(picked_success, 2, a, b | 1, c)) return 3;
    // Aliases still contribute separate owners, even across tag changes.
    if (check(picked_value, 0, a, 0, a)) return 4;
    if (check(picked_failure, 1, a | 1, a, a)) return 5;
    if (check(picked_success, 2, b, b | 1, b)) return 6;
    return 0;
}
