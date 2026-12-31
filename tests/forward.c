// A borrowed return retains the chosen word. An owning return transfers
// that argument and drops the other, even when both refer to one object.
typedef unsigned long word;
typedef word picker(word *, word, word, _Bool);
extern picker pick_option, pick_result;
extern picker own_option __asm__("pick_option$own");
extern picker own_result __asm__("pick_result$own");

static word context[1], samples[2], calls, observed, action;

word coil_native_rc(word *ctx, word object, word operation) {
    if (ctx != context || *ctx || ++calls != 1) __builtin_trap();
    observed = object;
    action = operation;
    return 0;
}

static int check(picker *borrow, picker *consume, word a, word b) {
    for (int first = 0; first < 2; ++first) {
        word keep = first ? a : b, drop = first ? b : a;
        calls = 0;
        if (borrow(context, a, b, first) != keep ||
            calls != 1 || action != 0 || observed != keep) return 1;
        calls = 0;
        if (consume(context, a, b, first) != keep ||
            calls != 1 || action != 1 || observed != drop) return 2;
    }
    return 0;
}

int main(void) {
    word a = (word)&samples[0], b = (word)&samples[1];
    if (check(pick_option, own_option, a, b)) return 1;
    if (check(pick_option, own_option, a, 0)) return 2;
    if (check(pick_option, own_option, a, a)) return 3;
    if (check(pick_result, own_result, a, b | 1)) return 4;
    if (check(pick_result, own_result, a | 1, a)) return 5;
    if (check(pick_result, own_result, b | 1, b | 1)) return 6;
    return context[0] != 0;
}
