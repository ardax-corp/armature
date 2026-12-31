#include <stdint.h>

typedef int64_t H;
typedef struct { H value, status; } Read;
#define ROWS INT64_MIN
#define ROW INT64_MAX
#define COPY (INT64_MIN + 17)
extern H returned_size(H, H);
extern H returned_at(H, H, H);
extern H returned_first(H, H);

static H shared, owners, events, length, fail_share;
#if !defined(PLAIN_READ) || defined(CHECK_FAILURES)
static H status;
#endif

// Only the terminal read of an owned row may use a fallible hook.
// Looking up that row through the outer borrow still uses test_length.
static H row_length(H h) {
    if (h != shared || owners != 1 || events != 12345) __builtin_trap();
    events = 123456;
    return length;
}

H test_length(H h) {
    if (h == ROWS && !events && !owners) {
        events = 1;
        return 1;
    }
#ifdef PLAIN_LENGTH
    return row_length(h);
#else
    __builtin_trap();
#endif
}

H try_length(H h) {
#ifdef PLAIN_LENGTH
    (void)h;
    __builtin_trap();
#else
    return row_length(h);
#endif
}

H test_borrow(H h, H i) {
    if (h != ROWS || i || events != 1) __builtin_trap();
    events = 12;
    return ROW;
}

H test_retain(H h) {
    if (h != ROW || owners || events != 12) __builtin_trap();
    events = 123;
    owners = 1;
    return h;
}

H try_share(H h) {
    if (h != ROW || owners != 1 || events != 123) __builtin_trap();
    events = 1234;
    if (fail_share) return 0;
    owners = 2;
    return shared;
}

H test_share(H h) {
    if (fail_share) __builtin_trap();
    return try_share(h);
}

void test_release(H h) {
    // The original must be released once even when no new owner exists.
    if (owners == 1 && fail_share && h == ROW && events == 1234) events = 12345;
    else if (owners == 2 && h == ROW && events == 1234) events = 12345;
    else if (owners == 1 && h == shared && (events == 123456 || events == 1234567))
        events = events * 10 + 8;
    else __builtin_trap();
    --owners;
}

static H element(H h, H i) {
    if (h != shared || owners != 1 || events != 123456 || i < 0 || i >= length)
        __builtin_trap();
    events = 1234567;
    return i == 0 ? INT64_MIN : i == 1 ? INT64_MAX : i;
}

H test_read(H h, H i) {
#ifdef PLAIN_READ
    return element(h, i);
#else
    (void)h;
    (void)i;
    __builtin_trap();
#endif
}

Read try_read(H h, H i) {
#ifdef PLAIN_READ
    (void)h;
    (void)i;
    __builtin_trap();
#else
    Read result = {element(h, i), status};
    return result;
#endif
}

#ifdef CHECK_FAILURES
extern void write_report(const H *);
#endif
H report(H reason, H site) {
#ifdef CHECK_FAILURES
    if (owners) __builtin_trap();
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
#else
    (void)reason;
    (void)site;
    __builtin_trap();
#endif
}

static int success(H value, H expected, H sequence) {
    int ok = value == expected && !owners && events == sequence;
    events = 0;
    return ok;
}

int main(int argc, char **argv) {
#ifdef CHECK_FAILURES
    if (argc > 1) {
        shared = argv[1][1] == '1' ? COPY : ROW;
        length = 2;
        switch (argv[1][0]) {
        case 'a': returned_at(ROWS, 1, 0); break;
        case 'b': returned_at(ROWS, 0, -1); break;
        case 'c': returned_at(ROWS, 0, 2); break;
        case 'd': length = 0; returned_first(ROWS, 0); break;
        case 'e': length = -1; returned_size(ROWS, 0); break;
        case 'f': length = INT64_MIN; returned_at(ROWS, 0, 1); break;
        case 'g': length = -1; returned_first(ROWS, 0); break;
        case 'h': length = -1; returned_at(ROWS, 0, -1); break;
        case 'i': status = 1; returned_first(ROWS, 0); break;
        case 'j': status = INT64_MIN; returned_at(ROWS, 0, 1); break;
        case 'k': status = INT64_C(1) << 32; returned_at(ROWS, 0, 0); break;
        case 'l': fail_share = 1; returned_size(ROWS, 0); break;
        case 'm': fail_share = 1; returned_at(ROWS, 0, 1); break;
        case 'n': fail_share = 1; returned_first(ROWS, 0); break;
        }
        return 1;
    }
#else
    (void)argc;
    (void)argv;
#endif
    const H handles[] = {ROW, COPY, INT64_C(1) << 32};
    for (int copy = 0; copy < 3; ++copy) {
        shared = handles[copy];
        length = 0;
        if (!success(returned_size(ROWS, 0), 0, 1234568)) return 2;
        length = INT64_MAX;
        if (!success(returned_size(ROWS, 0), INT64_MAX, 1234568)) return 3;
        if (!success(returned_first(ROWS, 0), INT64_MIN, 12345678)) return 4;
        if (!success(returned_at(ROWS, 0, 1), INT64_MAX, 12345678)) return 5;
        if (!success(returned_at(ROWS, 0, length - 1), length - 1, 12345678)) return 6;
    }
    return 0;
}
