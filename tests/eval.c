// Recursive Expr evaluator from Coil's examples/perf/enum_payload_walk.coil.
typedef unsigned long word;
extern long eval(long *ctx, word *expr, long x, long y);

enum {
    tag, num_payload = tag, var_payload, bin_payload, if_payload,
    condition_call, then_call, else_call, left_call, right_call, add, sub, mul
};
static long context, frames, cause, sites[3];

long report_panic(long *ctx, long reason, long site) {
    if (ctx != &context || frames >= 3) __builtin_trap();
    if (!frames) {
        if (*ctx) __builtin_trap();
        cause = reason;
        *ctx = 2;
    } else if (*ctx != 2 || reason) __builtin_trap();
    sites[frames++] = site;
    return 0;
}

// Binding or passing an Expr never transfers ownership.
long coil_native_rc(long *ctx, word *expr, long action) {
    (void)ctx;
    (void)expr;
    (void)action;
    __builtin_trap();
}

static int failed(word *expr, long x, long y, long inner, long caller, long outer) {
    context = frames = 0;
    if (eval(&context, expr, x, y) || context != 2 || cause != (inner >= add) ||
        frames != 1 + (caller >= 0) + (outer >= 0) || sites[0] != inner) return 0;
    return (caller < 0 || sites[1] == caller) && (outer < 0 || sites[2] == outer);
}

int main(void) {
    static word num[] = {3, 0, 1 << 8, (word)-7};
    static word x[] = {3, 1, 1 << 8, 0};
    static word y[] = {3, 1, 1 << 8, 1};
    static word bin[] = {3, 2, 3 << 8, 0, (word)x, (word)y};
    static word arms[] = {(word)x, (word)bin, (word)num};
    static word branch[] = {3, 3, 1, (word)arms, 3};
    if (eval(&context, num, 4, 9) != -7 || eval(&context, x, 4, 9) != 4 ||
        eval(&context, y, 4, 9) != 9) return 1;
    // Remainder follows the dividend's sign and happens after arithmetic.
    const long a = -1000008, b = 11;
    for (long op = 0; op < 4; ++op) {
        bin[3] = op;
        long value = op == 0 ? a + b : op == 1 ? a - b : a * b;
        if (eval(&context, bin, a, b) != value % 1000003) return 2;
    }
    // Use an inaccessible handle in the untaken arm. Change the
    // condition to a shared subtree so it must also receive x and y.
    bin[3] = 0;
    arms[2] = 1;
    if (eval(&context, branch, -4, 11) != 7) return 3;
    arms[0] = (word)bin;
    arms[1] = 1;
    arms[2] = (word)num;
    if (eval(&context, branch, 4, -9) != -7) return 4;
    arms[1] = (word)bin;
    if (eval(&context, branch, 4, -8) != -4 || frames || context) return 5;

    // A bad condition must stop before either recursive arm. A failed
    // left operand must stop before the right operand as well.
    arms[1] = arms[2] = 1;
    bin[4] = 0;
    bin[5] = 1;
    if (!failed(branch, 0, 1, tag, left_call, condition_call)) return 6;
    bin[4] = (word)x;
    bin[5] = (word)num;
    num[2] = 0;
    if (!failed(branch, 0, 1, num_payload, right_call, condition_call)) return 7;
    num[2] = 1 << 8;
    bin[5] = (word)y;
    branch[4] = 2;
    if (!failed(branch, 0, 1, if_payload, -1, -1)) return 8;
    branch[4] = 3;

    // The chosen branch may overflow before taking the modulus.
    const long max = 0x7fffffffffffffffL, min = -max - 1;
    arms[0] = (word)x;
    arms[2] = (word)bin;
    if (!failed(branch, max, 1, add, else_call, -1)) return 9;
    bin[3] = 1;
    arms[1] = (word)bin;
    arms[2] = 1;
    if (!failed(branch, min, 1, sub, then_call, -1)) return 10;
    bin[3] = 2;
    if (!failed(branch, min, -1, mul, then_call, -1)) return 11;
    context = frames = 0;
    if (eval(&context, branch, 6, 9) != 54 || context || frames) return 12;
    // A validated tag does not prove that the payload storage is valid.
    num[2] = 5 << 8;
    if (!failed(num, 0, 0, num_payload, -1, -1)) return 13;
    num[2] = 2;
    if (!failed(num, 0, 0, num_payload, -1, -1)) return 14;
    branch[3] = 0;
    if (!failed(branch, 0, 0, if_payload, -1, -1)) return 15;
    bin[2] = 2 << 8;
    if (!failed(bin, 0, 0, bin_payload, -1, -1)) return 16;
    return 0;
}
