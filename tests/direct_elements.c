#include <stdint.h>

// These tokens are neither pointers nor array offsets.
typedef int64_t H;
enum { TEXTS = 10, ROWS, CUBE, NAMES, ROW, EMPTY, TEXT };
#ifdef ARCHIVE
#define PARAMS H, H
#define ARG(h) 42, h
#else
#define PARAMS H
#define ARG(h) h
#endif
extern H read_text(PARAMS, H);
extern H read_row(PARAMS, H);
extern H name_at(PARAMS, H, H);
extern H size_row(PARAMS, H);
extern H cell(PARAMS, H, H);
extern H deep(PARAMS, H, H, H);
extern H adjacent(PARAMS, H, H);
extern H across(PARAMS, H, H);
extern H last_cell(PARAMS, H);
extern H head_or(PARAMS, H, H);
extern H pick_column(PARAMS, H, _Bool);
extern H probe_row(PARAMS, H, H);

static H retains, borrows, lengths, reads, retained;

static H size_of(H h) {
    switch (h) {
    case CUBE: case NAMES: return 1;
    case TEXTS: case ROWS: return 2;
    case ROW: return 3;
    case EMPTY: return 0;
    default: __builtin_trap();
    }
}

H test_length(H h) {
    ++lengths;
    return size_of(h);
}

H test_borrow(H h, H i) {
    if (i < 0 || i >= size_of(h)) __builtin_trap();
    ++borrows;
    switch (h) {
    case CUBE: return ROWS;
    case NAMES: return TEXTS;
    case TEXTS: return i ? INT64_MIN : TEXT;
    case ROWS: return i ? EMPTY : ROW;
    default: __builtin_trap();
    }
}

H test_read(H h, H i) {
    if (h != ROW || i < 0 || i >= size_of(h)) __builtin_trap();
    ++reads;
    return i == 0 ? -7 : i == 1 ? 10 : 0;
}

H test_retain(H h) {
    ++retains;
    retained = h;
    return h;
}

#ifdef ARCHIVE
H coil_native_len(H h) { return test_length(h); }
H coil_native_index(H ctx, H h, H i) {
    if (ctx != 42) __builtin_trap();
    return h == ROW ? test_read(h, i) : test_borrow(h, i);
}
H coil_native_rc(H ctx, H h, H mode) {
    if (ctx != 42 || mode) __builtin_trap();
    test_retain(h);
    return 0;
}
#endif

#ifdef BAD_ELEMENT
extern void write_report(const H *);
H report(H reason, H site) {
    H record[] = {1000 * retains + 100 * borrows + 10 * lengths + reads, reason, site};
    write_report(record);
    return 0;
}

int main(void) {
    if (BAD_ELEMENT == 0) read_text(ARG(TEXTS), -1);
    if (BAD_ELEMENT == 1) name_at(ARG(NAMES), 0, 2);
    if (BAD_ELEMENT == 2) deep(ARG(CUBE), 0, 1, 0);
    if (BAD_ELEMENT == 3) adjacent(ARG(ROWS), 0, 2);
    if (BAD_ELEMENT == 4) probe_row(ARG(ROWS), 1, 2);
    return 1;
}
#else
H report(H reason, H site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}

int main(void) {
    if (read_text(ARG(TEXTS), 1) != INT64_MIN || retained != INT64_MIN || retains != 1) return 1;
    if (read_row(ARG(ROWS), 0) != ROW || retained != ROW || retains != 2) return 2;
    if (name_at(ARG(NAMES), 0, 0) != TEXT || retained != TEXT || retains != 3) return 3;
    if (borrows != 4 || reads || lengths != 4) return 4;
    if (size_row(ARG(ROWS), 0) != 3 || cell(ARG(ROWS), 0, 1) != 10) return 5;
    if (deep(ARG(CUBE), 0, 0, 0) != -7 || adjacent(ARG(ROWS), 0, 0) != 3) return 6;
    if (last_cell(ARG(ROWS), 0) || across(ARG(ROWS), 0, 0) != -4) return 7;
    if (head_or(ARG(ROWS), 1, 99) != 99 || head_or(ARG(ROWS), 0, 99) != -7) return 8;
    if (pick_column(ARG(ROWS), 0, 0) != 10 || pick_column(ARG(ROWS), 0, 1) != -7) return 9;
    H before = borrows;
    if (probe_row(ARG(ROWS), 0, 10) != 2 || probe_row(ARG(ROWS), 0, 2) != -1) return 10;
    return retains != 3 || borrows != before + 2;
}
#endif
