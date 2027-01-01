#include <stdint.h>

typedef int64_t H;
#define ROWS INT64_MIN
#define A (INT64_MIN + 1)
#define B INT64_MAX
extern H choose_row(_Bool, H, H, H);
extern H mixed_row(_Bool, H, H, H);
extern H measure(_Bool, H, H);
extern double pick_double(_Bool, H, H);
extern _Bool pick_flag(_Bool, H, H);

// No retain or release symbols. An unexpected ownership hook must fail to link.
static H events, row, index_expected, bits;
static void record(H event) {
    events = 10 * events + event;
}

H test_length(H h) {
    if (h == ROWS) {
        record(1);
        return 2;
    }
    if (h != row) __builtin_trap();
    record(4);
    return h == A ? 2 : 1;
}

H test_borrow(H h, H i) {
    if (h != ROWS || (uint64_t)i >= 2 || (i ? B : A) != row) __builtin_trap();
    record(2);
    return i ? B : A;
}

H test_read(H h, H i) {
    if (h != row || i != index_expected || (uint64_t)i >= (h == A ? 2u : 1u))
        __builtin_trap();
    record(5);
    return bits;
}

#ifdef BAD_JOIN
extern void write_report(const H *);
H report(H reason, H site) {
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
}

int main(void) {
    row = BAD_JOIN == 3 ? B : A;
    if (BAD_JOIN == 0) choose_row(1, ROWS, -1, 0);
    if (BAD_JOIN == 1) choose_row(0, ROWS, 0, 2);
    if (BAD_JOIN == 2) measure(1, ROWS, INT64_MIN);
    if (BAD_JOIN == 3) pick_double(0, ROWS, 1);
    if (BAD_JOIN == 4) pick_flag(1, ROWS, 2);
    return 1;
}
#else
H report(H reason, H site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}

static int done(H expected) {
    int ok = events == expected;
    events = 0;
    return ok;
}

int main(void) {
    row = A;
    if (choose_row(1, ROWS, 0, -1) != 2 || !done(124)) return 1;
    row = B;
    if (choose_row(0, ROWS, 9, 1) != 1 || !done(124)) return 2;
    row = A;
    if (mixed_row(0, ROWS, A, -1) != 2 || !done(4)) return 3;
    row = B;
    if (mixed_row(1, ROWS, A, 1) != 1 || !done(124)) return 4;
    row = A;
    index_expected = 1;
    bits = -99;
    if (measure(1, ROWS, 1) != bits || !done(1245)) return 5;
    row = B;
    index_expected = 0;
    bits = INT64_C(0x7ff8000012345678);
    union { double x; H word; } value = {pick_double(0, ROWS, 0)};
    if (value.word != bits || !done(1245)) return 6;
    row = A;
    index_expected = 1;
    bits = 1;
    if (!pick_flag(1, ROWS, 1) || !done(1245)) return 7;
    row = B;
    index_expected = 0;
    bits = 0;
    if (pick_flag(0, ROWS, 0) || !done(1245)) return 8;
    return 0;
}
#endif
