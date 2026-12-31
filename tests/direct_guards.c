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
    }
    return 0;
}
