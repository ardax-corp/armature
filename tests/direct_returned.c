#include <stdint.h>

typedef int64_t H;
#define ROWS INT64_MIN
#define ROW INT64_MAX
#define COPY (INT64_MIN + 17)
extern H fetch_row(H, H);
extern H returned_size(H, H);
extern H returned_at(H, H, H);
extern H returned_first(H, H);

static H shared, events, owners, length;
#ifdef WALK_OWNER
#include <unwind.h>
int main(void);
static uintptr_t caller;
static int in_fetch;
static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *data) {
    uintptr_t pc = _Unwind_GetRegionStart(context);
    unsigned *depth = data;
    if (*depth == 0) {
        if (in_fetch && pc == (uintptr_t)fetch_row) *depth = 1;
        if (!in_fetch && pc == caller) *depth = 2;
    } else if (*depth == 1) {
        if (pc != caller) __builtin_trap();
        *depth = 2;
    } else {
        if (pc != (uintptr_t)main) __builtin_trap();
        *depth = 3;
        return _URC_END_OF_STACK;
    }
    return _URC_NO_REASON;
}

static void walk(int nested) {
    unsigned depth = 0;
    in_fetch = nested;
    _Unwind_Backtrace(visit, &depth);
    if (depth != 3) __builtin_trap();
}
#define EXPECT(f) (caller = (uintptr_t)(f))
#else
#define EXPECT(f) ((void)0)
#endif

static void record(H digit) {
#ifdef WALK_OWNER
    walk(digit <= 3);
#endif
    events = 10 * events + digit;
}

H test_length(H h) {
    if (h == ROWS) {
        if (events || owners) __builtin_trap();
        record(1);
        return 2;
    }
    if (h != shared || owners != 1 || events != 12345) __builtin_trap();
    record(6);
    return length;
}

H test_borrow(H h, H i) {
    if (h != ROWS || (uint64_t)i >= 2 || events != 1) __builtin_trap();
    length = i == 0 ? 2 : 1;
    record(2);
    return ROW;
}

H test_retain(H h) {
    if (h != ROW || events != 12 || owners) __builtin_trap();
    record(3);
    ++owners;
    return h;
}

H test_share(H h) {
    if (h != ROW || events != 123 || owners != 1) __builtin_trap();
    record(4);
    ++owners;
    return shared;
}

void test_release(H h) {
    if (owners == 2 && h == ROW && events == 1234) record(5);
    else if (owners == 1 && h == shared && (events == 123456 || events == 1234567)) record(8);
    else __builtin_trap();
    --owners;
}

H test_read(H h, H i) {
    if (h != shared || owners != 1 || i < 0 || i >= length || events != 123456) __builtin_trap();
    record(7);
    return i ? 42 : -7;
}

#ifdef BAD_RETURNED
extern void write_report(const H *);
H report(H reason, H site) {
    if (owners) __builtin_trap();
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
}
int main(void) {
    shared = BAD_RETURNED % 2 ? COPY : ROW;
    EXPECT(returned_at);
    returned_at(ROWS, BAD_RETURNED == 0 ? -1 : 1, BAD_RETURNED == 1 ? INT64_MIN : 1);
    return 1;
}
#else
H report(H reason, H site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}
static int done(H expected) {
    int ok = !owners && events == expected;
    events = 0;
    return ok;
}
int main(void) {
    for (int copy = 0; copy != 2; ++copy) {
        shared = copy ? COPY : ROW;
        EXPECT(returned_size);
        if (returned_size(ROWS, 1) != 1 || !done(1234568)) return 1;
        EXPECT(returned_at);
        if (returned_at(ROWS, 0, 1) != 42 || !done(12345678)) return 2;
        EXPECT(returned_first);
        if (returned_first(ROWS, 0) != -7 || !done(12345678)) return 3;
    }
    return 0;
}
#endif
