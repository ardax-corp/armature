#include <stdint.h>

typedef int64_t H;
#define ROWS INT64_MIN
#define ROW INT64_MAX
#define COPY (INT64_MIN + 17)
extern H guard_add(H, H, H);
extern H guard_sub(H, H, H);
extern H guard_mul(H, H, H);
extern H guard_div(H, H, H);
extern H guard_rem(H, H, H);
extern H guard_left(H, H, H);
extern H guard_right(H, H, H);
extern H guard_sum_mul(H, H, H);
extern H guard_div_rem(H, H, H);
extern H guard_rem_add(H, H, H);
extern H guard_shifts(H, H, H);
extern H guard_early(H, H, H);
extern H guard_nested(H, H, H);
extern H guard_pipeline(H, H, H);
extern H guard_route(H, H, H);
extern H guard_predicate(H, H, H);
extern H guard_pow(H, H, H);
extern H guard_pow_add(H, H, H);
extern void write_report(const H *);

// A synthetic row can accept any nonnegative index below INT64_MAX.
// Each hook checks its predecessor, including release before the reporter.
static H events, shared, owners;

H test_length(H h) {
    if (h == ROWS && events == 0 && !owners) {
        events = 1;
        return 1;
    }
    if (h != shared || events != 12345 || owners != 1) __builtin_trap();
    events = 123456;
    return INT64_MAX;
}

H test_borrow(H h, H i) {
    if (h != ROWS || i || events != 1) __builtin_trap();
    events = 12;
    return ROW;
}

H test_retain(H h) {
    if (h != ROW || events != 12 || owners) __builtin_trap();
    events = 123;
    owners = 1;
    return h;
}

H test_share(H h) {
    if (h != ROW || events != 123 || owners != 1) __builtin_trap();
    events = 1234;
    owners = 2;
    return shared;
}

H test_read(H h, H i) {
    if (h != shared || events != 123456 || owners != 1 || i < 0 || i == INT64_MAX)
        __builtin_trap();
    events = 1234567;
    return i;
}

void test_release(H h) {
    if (h == ROW && events == 1234 && owners == 2) events = 12345;
    else if (h == shared && owners == 1 &&
             (events == 12345 || events == 123456 || events == 1234567))
        events = events * 10 + 8;
    else __builtin_trap();
    --owners;
}

H report(H reason, H site) {
    if (owners) __builtin_trap();
    H record[] = {events, reason, site};
    write_report(record);
    return 0;
}

static int success(H actual, H expected) {
    int ok = actual == expected && !owners && events == 12345678;
    events = 0;
    return ok;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        shared = argv[1][1] == '1' ? COPY : ROW;
        switch (argv[1][0]) {
        case 'a': guard_add(ROWS, INT64_MAX, 1); break;
        case 'b': guard_add(ROWS, INT64_MIN, -1); break;
        case 'c': guard_sub(ROWS, INT64_MIN, 1); break;
        case 'd': guard_sub(ROWS, INT64_MAX, -1); break;
        case 'e': guard_mul(ROWS, INT64_MIN, -1); break;
        case 'f': guard_mul(ROWS, INT64_MAX, 2); break;
        case 'g': guard_mul(ROWS, INT64_MIN, 2); break;
        case 'h': guard_mul(ROWS, -3037000500LL, -3037000500LL); break;
        case 'i': guard_div(ROWS, INT64_MIN, -1); break;
        case 'j': guard_div(ROWS, INT64_MIN, 0); break;
        case 'k': guard_rem(ROWS, 0, 0); break;
        case 'l': guard_left(ROWS, 0, -1); break;
        case 'm': guard_left(ROWS, 1, 64); break;
        case 'n': guard_right(ROWS, 1, INT64_MIN); break;
        case 'o': guard_right(ROWS, 0, INT64_MAX); break;
        // Valid arithmetic whose result must reach the bounds check.
        case 'p': guard_mul(ROWS, INT64_MIN, 1); break;
        case 'q': guard_left(ROWS, 1, 63); break;
        case 'r': guard_right(ROWS, INT64_MIN, 63); break;
        case 's': guard_sub(ROWS, -1, INT64_MIN); break;
        case 't': guard_add(ROWS, INT64_MIN, INT64_MAX); break;
        case 'u': guard_div(ROWS, INT64_MIN, 1); break;
        case 'v': guard_rem(ROWS, -5, 2); break;
        // Both addition and multiplication would overflow in A if the
        // second guard were to consume a wrapped intermediate.
        case 'A': guard_sum_mul(ROWS, INT64_MAX, 3); break;
        case 'B': guard_sum_mul(ROWS, INT64_MAX - 2, 2); break;
        case 'C': guard_sum_mul(ROWS, -3, 1); break;
        case 'D': guard_div_rem(ROWS, 4, 0); break;
        case 'E': guard_div_rem(ROWS, INT64_MIN, -1); break;
        case 'F': guard_div_rem(ROWS, 4, -2); break;
        case 'G': guard_div_rem(ROWS, -15, 2); break;
        case 'H': guard_rem_add(ROWS, INT64_MIN, 0); break;
        case 'I': guard_rem_add(ROWS, 1, INT64_MAX); break;
        case 'J': guard_rem_add(ROWS, INT64_MIN, -1); break;
        // K and L fail at different shifts. M must report the first.
        case 'K': guard_shifts(ROWS, 1, 64); break;
        case 'L': guard_shifts(ROWS, -1, 1); break;
        case 'M': guard_shifts(ROWS, 64, -1); break;
        // Early returns select addition for b == 0 and division otherwise.
        case 'N': guard_early(ROWS, INT64_MAX, 0); break;
        case 'O': guard_early(ROWS, INT64_MIN, -1); break;
        case 'P': guard_early(ROWS, -2, 0); break;
        // Trap in each of the three arms of the nested expression.
        case 'Q': guard_nested(ROWS, -1, 0); break;
        case 'R': guard_nested(ROWS, INT64_MIN, -1); break;
        case 'S': guard_nested(ROWS, INT64_MIN, 1); break;
        case 'T': guard_nested(ROWS, INT64_MAX, 1); break;
        // Each phi input can also overflow when doubled after the join.
        case 'U': guard_nested(ROWS, INT64_MIN, -2); break;
        case 'V': guard_nested(ROWS, -(INT64_C(1) << 62), 1); break;
        case 'W': guard_nested(ROWS, INT64_C(1) << 62, 0); break;
        case 'X': guard_nested(ROWS, -2, 1); break;
        case 'Y': guard_nested(ROWS, 0, -1); break;
        // The division or checked_sum_mul can fail before subtraction.
        // In 3 the wrapped product would also overflow the subtraction.
        case '0': guard_pipeline(ROWS, INT64_MIN, 0); break;
        case '1': guard_pipeline(ROWS, INT64_MIN, -1); break;
        case '2': guard_pipeline(ROWS, INT64_MAX, 1); break;
        case '3': guard_pipeline(ROWS, INT64_MAX, 2); break;
        case '4': guard_pipeline(ROWS, INT64_MIN, 3037000500LL); break;
        // Reaching a deeper callee must preserve its site and reason.
        case '5': guard_route(ROWS, INT64_MAX, 0); break;
        case '6': guard_route(ROWS, INT64_MAX, 2); break;
        case '7': guard_route(ROWS, INT64_MIN, 3037000500LL); break;
        case '8': guard_route(ROWS, -2, 0); break;
        case '9': guard_route(ROWS, INT64_MIN, -1); break;
        // The Bool helper may trap before the branch, or select a
        // division or subtraction that traps at a different MIR site.
        case 'w': guard_predicate(ROWS, INT64_MAX, 0); break;
        case 'x': guard_predicate(ROWS, -2, 0); break;
        case 'y': guard_predicate(ROWS, INT64_MIN, -1); break;
        case 'z': guard_predicate(ROWS, 1, INT64_MIN); break;
        // Equality after increment must take the subtraction arm.
        case 'Z': guard_predicate(ROWS, 1, 2); break;
        // A negative exponent fails even for bases with trivial powers.
        case '-': guard_pow(ROWS, 0, -1); break;
        case '_': guard_pow(ROWS, 1, INT64_MIN); break;
        case '^': guard_pow(ROWS, 2, 63); break;
        case '*': guard_pow(ROWS, -2, 64); break;
        case '/': guard_pow(ROWS, INT64_MIN, 2); break;
        case '=': guard_pow(ROWS, 2, INT64_MAX); break;
        // Signed powers that fit but are outside [0, INT64_MAX).
        case '<': guard_pow(ROWS, -2, 63); break;
        case '>': guard_pow(ROWS, INT64_MAX, 1); break;
        case '%': guard_pow(ROWS, -1, INT64_MAX); break;
        // The fallback arm has distinct power and addition sites.
        case '!': guard_pow_add(ROWS, -1, -1); break;
        case '?': guard_pow_add(ROWS, INT64_MAX, 2); break;
        case '+': guard_pow_add(ROWS, INT64_MAX, 1); break;
        case ':': guard_pow_add(ROWS, -2, 63); break;
        }
        return 1;
    }
    for (int copy = 0; copy < 2; ++copy) {
        shared = copy ? COPY : ROW;
        if (!success(guard_add(ROWS, INT64_MAX, -1), INT64_MAX - 1)) return 1;
        if (!success(guard_add(ROWS, -1, 1), 0)) return 2;
        if (!success(guard_sub(ROWS, INT64_MIN, INT64_MIN), 0)) return 3;
        if (!success(guard_sub(ROWS, -2, INT64_MIN), INT64_MAX - 1)) return 4;
        if (!success(guard_mul(ROWS, INT64_MIN, 0), 0)) return 5;
        if (!success(guard_mul(ROWS, -3037000499LL, -3037000499LL), 9223372030926249001LL)) return 6;
        if (!success(guard_div(ROWS, INT64_MIN, -2), INT64_C(1) << 62)) return 7;
        if (!success(guard_div(ROWS, -5, -2), 2)) return 8;
        if (!success(guard_rem(ROWS, INT64_MIN, -1), 0)) return 9;
        if (!success(guard_rem(ROWS, 5, -2), 1)) return 10;
        if (!success(guard_left(ROWS, 2, 63), 0)) return 11;
        if (!success(guard_left(ROWS, 1, 62), INT64_C(1) << 62)) return 12;
        if (!success(guard_right(ROWS, INT64_MAX, 63), 0)) return 13;
        if (!success(guard_right(ROWS, 5, 0), 5)) return 14;
        if (!success(guard_sum_mul(ROWS, -5, -1), 6)) return 15;
        if (!success(guard_sum_mul(ROWS, INT64_MAX, 0), 0)) return 16;
        if (!success(guard_div_rem(ROWS, 21, 3), 1)) return 17;
        // The intermediate quotient is MIN. Remainder by -1 is defined.
        if (!success(guard_div_rem(ROWS, INT64_MIN, 1), 0)) return 18;
        if (!success(guard_rem_add(ROWS, 11, 4), 8)) return 19;
        if (!success(guard_rem_add(ROWS, -11, 4), 2)) return 20;
        if (!success(guard_shifts(ROWS, 63, 63), 3)) return 21;
        if (!success(guard_shifts(ROWS, 2, 1), 1)) return 22;
        // The unselected branch would divide by zero or overflow.
        if (!success(guard_early(ROWS, 6, 0), 7)) return 23;
        if (!success(guard_early(ROWS, INT64_MAX, INT64_MAX), 1)) return 24;
        if (!success(guard_nested(ROWS, 1, 0), 2)) return 25;
        if (!success(guard_nested(ROWS, INT64_MAX, -INT64_MAX), 0)) return 26;
        if (!success(guard_nested(ROWS, INT64_MIN, -3), 6148914691236517204LL)) return 27;
        if (!success(guard_nested(ROWS, -13, -2), 12)) return 28;
        if (!success(guard_pipeline(ROWS, -12, -5), 27)) return 29;
        if (!success(guard_pipeline(ROWS, INT64_MIN, 2), 4)) return 30;
        // Neither the skipped pipeline division nor the skipped multiply
        // may consume the row or raise an arithmetic failure.
        if (!success(guard_route(ROWS, 7, 0), 14)) return 31;
        if (!success(guard_route(ROWS, INT64_MAX - 1, 1), 1)) return 32;
        if (!success(guard_route(ROWS, INT64_MIN, 2), 4)) return 33;
        // Inactive division by zero and inactive subtraction overflow.
        if (!success(guard_predicate(ROWS, 3, 0), 3)) return 34;
        if (!success(guard_predicate(ROWS, INT64_MIN + 2, INT64_MAX), 0)) return 35;
        if (!success(guard_predicate(ROWS, -8, -2), 4)) return 36;
        if (!success(guard_predicate(ROWS, 9, 6), 3)) return 37;
        if (!success(guard_pow(ROWS, 0, 0), 1)) return 38;
        if (!success(guard_pow(ROWS, INT64_MIN, 0), 1)) return 39;
        if (!success(guard_pow(ROWS, 0, INT64_MAX), 0)) return 40;
        if (!success(guard_pow(ROWS, 1, INT64_MAX), 1)) return 41;
        if (!success(guard_pow(ROWS, -1, INT64_MAX - 1), 1)) return 42;
        if (!success(guard_pow(ROWS, -2, 62), INT64_C(1) << 62)) return 43;
        if (!success(guard_pow(ROWS, 3037000499LL, 2), 9223372030926249001LL)) return 44;
        if (!success(guard_pow_add(ROWS, -1, INT64_MAX), 0)) return 45;
        if (!success(guard_pow_add(ROWS, 2, 15), 32769)) return 46;
        // Neither overflow nor a negative exponent may trap on an inactive path.
        if (!success(guard_pow_add(ROWS, 3, INT64_MAX), 2)) return 47;
        if (!success(guard_pow_add(ROWS, 3, INT64_MIN), 2)) return 48;
    }
    return 0;
}
