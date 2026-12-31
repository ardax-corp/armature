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

static H live, events, bits;
static void record(H event) {
    events = 10 * events + event;
}

H test_length(H h) {
    if (h == ROWS) {
        if (live) __builtin_trap();
        record(1);
        return 2;
    }
    if (live != h) __builtin_trap();
    record(4);
    return h == A ? 2 : 1;
}

H test_borrow(H h, H i) {
    if (h != ROWS || live || (uint64_t)i >= 2) __builtin_trap();
    record(2);
    return i ? B : A;
}

H test_retain(H h) {
    if (live || (h != A && h != B)) __builtin_trap();
    record(3);
    return live = h;
}

H test_read(H h, H i) {
    if (live != h || (uint64_t)i >= (h == A ? 2u : 1u)) __builtin_trap();
    record(5);
    return bits;
}

#ifdef WALK_JOIN
#include <unwind.h>
int main(void);
static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    unsigned *depth = data;
    uintptr_t pc = _Unwind_GetRegionStart(context);
    if (*depth == 1) {
        if (pc != (uintptr_t)main) __builtin_trap();
        *depth = 2;
        return _URC_END_OF_STACK;
    }
    if (pc == (uintptr_t)measure || pc == (uintptr_t)pick_double ||
        pc == (uintptr_t)pick_flag || pc == (uintptr_t)choose_row ||
        pc == (uintptr_t)mixed_row) *depth = 1;
    return _URC_NO_REASON;
}
#endif

void test_release(H h) {
#ifdef WALK_JOIN
    unsigned depth = 0;
    _Unwind_Backtrace(visit, &depth);
    if (depth != 2) __builtin_trap();
#endif
    if (!live || live != h) __builtin_trap();
    record(6);
    live = 0;
}

#ifdef BAD_JOIN
extern void write_report(const H *);
H report(H reason, H site) {
    if (live) __builtin_trap();
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
}

int main(void) {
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
    int ok = !live && events == expected;
    events = 0;
    return ok;
}

int main(void) {
    if (choose_row(1, ROWS, 0, -1) != 2 || !done(12346)) return 1;
    if (choose_row(0, ROWS, 9, 1) != 1 || !done(12346)) return 2;
    if (mixed_row(0, ROWS, A, -1) != 2 || !done(346)) return 3;
    if (mixed_row(1, ROWS, B, 1) != 1 || !done(12346)) return 4;
    bits = -99;
    if (measure(1, ROWS, 1) != bits || !done(123456)) return 5;
    bits = INT64_C(0x7ff8000012345678);
    union { double x; H word; } value = {pick_double(0, ROWS, 0)};
    if (value.word != bits || !done(123456)) return 6;
    bits = 1;
    if (!pick_flag(1, ROWS, 1) || !done(123456)) return 7;
    bits = 0;
    if (pick_flag(0, ROWS, 0) || !done(123456)) return 8;
    return 0;
}
#endif
