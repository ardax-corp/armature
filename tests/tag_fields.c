// The field read uses an untagged address, but the retained owner stays
// encoded until the normal release or the deferred panic cleanup.
typedef unsigned long word;
typedef word reader(word *, word, word, _Bool);
extern reader picked_x, failure_x, success_x;

static word context[1], selected, calls, fail_call, reports, location, queued;

word coil_native_rc(word *ctx, word value, word action) {
    if (ctx != context || *ctx || value != selected || calls >= 2 || action != calls)
        __builtin_trap();
    ++calls;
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
    // A failed call never produced an owner. A failed field read still owns it.
    if (ctx != context || *ctx != 2 || reports != 1 || queued++ ||
        count != 1 || words[0] != (fail_call ? 0 : selected)) __builtin_trap();
    return 0;
}

static int check(reader *read, word call_site, word hit, word miss, word value) {
    for (int first = 0; first < 2; ++first) {
        word a = first ? hit : miss, b = first ? miss : hit;
        *context = calls = fail_call = reports = queued = 0;
        selected = miss;
        if (read(context, a, b, !first) != ~0UL || calls != 2 || reports) return 1;
        selected = hit;
        calls = 0;
        if (read(context, a, b, first) != value || calls != 2 || reports) return 2;

        fail_call = 1;
        calls = 0;
        if (read(context, a, b, first) || calls != 1 || reports != 1 ||
            location != call_site || queued != 1 || *context != 2) return 3;
    }
    return 0;
}

static int check_fields(reader *read, word site, word tag, word miss) {
    word small[] = {2, 0, 1 << 8, 77};
    word slots[] = {99};
    word large[] = {2, 0, 1, (word)slots, 1};
    if (check(read, site, (word)small | tag, miss, 77)) return 1;
    if (check(read, site, (word)large | tag, miss, 99)) return 2;

    large[4] = 0;
    selected = (word)large | tag;
    *context = calls = fail_call = reports = queued = 0;
    if (read(context, miss, selected, 0) || calls != 1 || reports != 1 ||
        location != site + 1 || queued != 1 || *context != 2) return 3;
    return 0;
}

int main(void) {
    // Nonmatching variants have no readable field.
    word empty[] = {2, 0, 0};
    if (check_fields(picked_x, 0, 0, 0)) return 1;
    if (check_fields(failure_x, 2, 1, (word)empty)) return 2;
    if (check_fields(success_x, 4, 0, (word)empty | 1)) return 3;
    return 0;
}
