// A borrowed return retains the chosen word. An owning return transfers
// that argument and drops the other, even when both refer to one object.
typedef unsigned long word;
typedef word picker(word *, word, word, _Bool);
typedef word unwrap(word *, word, word, _Bool, word);
extern unwrap picked_value, picked_failure, picked_success;
extern picker relay_option, relay_result;
extern picker choose_option, choose_result;
extern _Bool relay_empty(word *, word);
extern _Bool picked_empty(word *, word, word, _Bool);
extern _Bool picked_error(word *, word, word, _Bool);
extern picker own_option __asm__("pick_option$own");
extern picker own_result __asm__("pick_result$own");

static word context[1], samples[2], calls, observed, action, selected;

static word fail, failures, site, prior;

word coil_native_rc(word *ctx, word object, word operation) {
    if (ctx != context || *ctx || ++calls > 3) __builtin_trap();
    if (calls == 1) selected = object;
    // A discarded call result must release the exact retained word, tag included.
    if (calls == 2 && (action || operation != 1 || object != observed)) __builtin_trap();
    observed = object;
    action = operation;
    // Simulate an unwinding callee before its result becomes available.
    if (fail) *ctx = 2;
    return 0;
}

word relay_bail(word *ctx, word reason, word location) {
    if (ctx != context || *ctx != 2 || !fail || reason) __builtin_trap();
    failures++;
    prior = site;
    site = location;
    return 0;
}

static int check(picker *borrow, picker *consume, word a, word b) {
    for (int first = 0; first < 2; ++first) {
        word keep = first ? a : b, drop = first ? b : a;
        calls = 0;
        // The relay returns the callee's retained word without retaining it again.
        if (borrow(context, a, b, first) != keep ||
            calls != 1 || action != 0 || observed != keep) return 1;
        calls = 0;
        if (consume(context, a, b, first) != keep ||
            calls != 1 || action != 1 || observed != drop) return 2;
    }
    return 0;
}

static int check_payload(unwrap *fn, word hit, word miss, word fallback) {
    for (int first = 0; first < 2; ++first) {
        word a = first ? hit : miss, b = first ? miss : hit;
        // Transfer the retained owner and return its untagged address.
        calls = 0;
        if (fn(context, a, b, first, fallback) != (hit & ~1UL) ||
            calls != 1 || action || selected != hit) return 1;
        // The second callback releases the exact selected word. Only
        // then may the caller retain its borrowed fallback.
        calls = 0;
        if (fn(context, a, b, !first, fallback) != fallback ||
            calls != 3 || selected != miss || action || observed != fallback) return 2;
    }
    return 0;
}

int main(void) {
    word a = (word)&samples[0], b = (word)&samples[1];
    if (check(relay_option, own_option, a, b)) return 1;
    if (check(relay_option, own_option, a, 0)) return 2;
    if (check(relay_option, own_option, a, a)) return 3;
    if (check(relay_result, own_result, a, b | 1)) return 4;
    if (check(relay_result, own_result, a | 1, a)) return 5;
    if (check(relay_result, own_result, b | 1, b | 1)) return 6;
    calls = 0;
    if (!relay_empty(context, 0) || relay_empty(context, a) || calls) return 9;
    if (check(choose_option, own_option, a, 0)) return 10;
    if (check(choose_result, own_result, a | 1, b | 1)) return 11;
    calls = 0;
    if (choose_option(context, 0, b, 1) != b || calls != 1 ||
        action || observed != b) return 12;
    for (int first = 0; first < 2; ++first) {
        calls = 0;
        if (picked_empty(context, a, 0, first) != !first ||
            calls != 2 || observed != (first ? a : 0)) return 17;
        calls = 0;
        if (picked_error(context, a | 1, a, first) != first ||
            calls != 2 || observed != (first ? a | 1 : a)) return 18;
    }
    if (check_payload(picked_value, a, 0, b)) return 21;
    if (check_payload(picked_failure, a | 1, a, b)) return 22;
    if (check_payload(picked_success, a, a | 1, b)) return 23;
    if (check_payload(picked_failure, a | 1, b, b)) return 27;
    if (check_payload(picked_success, a, b | 1, b)) return 28;
    fail = 1;
    calls = 0;
    if (relay_option(context, a, 0, 1) || calls != 1 || failures != 1 ||
        site != 0 || observed != a || action) return 7;
    *context = calls = 0;
    if (relay_result(context, a, b | 1, 0) || calls != 1 || failures != 2 ||
        site != 1 || observed != (b | 1) || action) return 8;
    // A pending panic must stop the caller immediately after token_empty,
    // before taking either branch or retaining either argument.
    calls = 0;
    if (relay_empty(context, 0) || calls || failures != 3 || site != 2) return 13;
    if (choose_option(context, 0, b, 1) || calls || failures != 4 || site != 3) return 14;
    // A failure in pick_* propagates through the relay and then the chooser.
    *context = calls = 0;
    if (choose_option(context, a, b, 0) || calls != 1 || failures != 6 ||
        prior != 0 || site != 4 || observed != b || action) return 15;
    *context = calls = 0;
    if (choose_result(context, a, b | 1, 0) || calls != 1 || failures != 8 ||
        prior != 1 || site != 5 || observed != (b | 1) || action) return 16;
    // Neither predicate may inspect or release a failed call's result.
    *context = calls = 0;
    if (picked_empty(context, a, 0, 0) || calls != 1 || failures != 9 ||
        site != 6 || observed || action) return 19;
    *context = calls = 0;
    if (picked_error(context, a | 1, a, 1) || calls != 1 || failures != 10 ||
        site != 7 || observed != (a | 1) || action) return 20;
    // Failed calls transfer no owner and must not retain the fallback.
    *context = calls = 0;
    if (picked_value(context, a, 0, 0, b) || calls != 1 || failures != 11 ||
        site != 8 || observed || action) return 24;
    *context = calls = 0;
    if (picked_failure(context, a | 1, a, 1, b) || calls != 1 || failures != 12 ||
        site != 9 || observed != (a | 1) || action) return 25;
    *context = calls = 0;
    if (picked_success(context, a, a | 1, 0, b) || calls != 1 || failures != 13 ||
        site != 10 || observed != (a | 1) || action) return 26;
    return *context != 2;
}
