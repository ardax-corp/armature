// Exercise a retained element before, during and after a borrowed call.
typedef unsigned long word;
extern word active_total(word *, word *);
extern word sum_heads(word *, word *);

static word context[1], items[2], owner, reports, cause, queued, pending;
static word reads, shrink, checks, first_site;

word coil_native_len(word *array) {
    if (*context) __builtin_trap();
    if (array == items) return 2;
    if ((word)array != owner) __builtin_trap();
    return ++checks == shrink ? 0 : array[0];
}

word coil_native_index(word *ctx, word *array, word index) {
    if (ctx != context || *ctx) __builtin_trap();
    if (array == items) {
        if (owner || index != reads || index >= 2) __builtin_trap();
        return items[reads++];
    }
    if ((word)array != owner || index || !array[0]) __builtin_trap();
    return array[1];
}

word coil_native_rc(word *ctx, word value, word action) {
    if (ctx != context || *ctx || !value || !reads || items[reads-1] != value)
        __builtin_trap();
    if (action == 0 && !owner) owner = value;
    else if (action == 1 && value == owner) owner = 0;
    else __builtin_trap();
    return 0;
}

word panic(word *ctx, word reason, word site) {
    if (ctx != context || queued) __builtin_trap();
    if (reports++ == 0) {
        cause = reason;
        first_site = site;
        *ctx = 2;
    } else if (reason || first_site == site) __builtin_trap();
    return 0;
}

word queue_cleanup(word *ctx, word *words, word count) {
    if (ctx != context || !*ctx || !reports || queued++ || count != 1 || words[0] != owner)
        __builtin_trap();
    pending = owner;
    owner = 0;
    return 0;
}

static int check(word (*scan)(word *, word *), word result, word failures, word reason, word held) {
    *context = reads = reports = queued = cause = pending = checks = 0;
    return scan(context, items) != result || owner || reports != failures ||
           cause != reason || pending != held || queued != !!failures;
}

int main(void) {
    word small[] = {2, 0, 3 << 8, 7, 0, 1};
    word slots[] = {10, 0, 1};
    word large[] = {2, 0, 1, (word)slots, 3};
    items[0] = (word)small;
    items[1] = (word)large;
    if (check(active_total, 17, 0, 0, 0)) return 1;
    slots[2] = 0;
    if (check(active_total, 7, 0, 0, 0)) return 2;
    // The helper can read x but the caller cannot read active.
    large[4] = 1;
    if (check(active_total, 0, 1, 0, items[1])) return 3;
    // The helper itself fails. Both frames report and only one queues.
    large[4] = 0;
    if (check(active_total, 0, 2, 0, items[1])) return 4;
    // Addition occurs after the release, leaving an empty cleanup slot.
    large[4] = 3;
    slots[0] = (1UL << 63) - 1;
    slots[2] = 1;
    if (check(active_total, 0, 1, 1, 0)) return 5;

    word empty[] = {0}, row[] = {1, 19};
    items[0] = (word)empty;
    items[1] = (word)row;
    if (check(sum_heads, 19, 0, 0, 0)) return 6;
    // Observe an empty row after the helper has returned true.
    shrink = 3;
    if (check(sum_heads, 0, 1, 5, items[1])) return 7;
    return 0;
}
