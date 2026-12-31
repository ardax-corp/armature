#include <stdint.h>

// Direct calls receive opaque words. The archive reference adds a context.
typedef int64_t Word;
#define HANDLE INT64_MIN
#ifdef ARCHIVE
#define PARAMS Word, Word
#define INPUT 42, HANDLE
#else
#define PARAMS Word
#define INPUT HANDLE
#endif
extern Word read_int(PARAMS, Word);
extern double read_float(PARAMS, Word);
extern _Bool read_bool(PARAMS, Word);
extern Word read_byte(PARAMS, Word);
extern Word read_pair(PARAMS, Word, Word);

static Word words[3] = {INT64_MAX, 1, -3};
static Word reads, lengths;
static Word length = 3;

Word test_length(Word h) {
    ++lengths;
    return h == HANDLE ? length : 0;
}

Word test_read(Word h, Word i) {
    if (h != HANDLE || i < 0 || i >= length || reads != lengths - 1) __builtin_trap();
    ++reads;
    return words[i];
}

#ifdef ARCHIVE
Word coil_native_len(Word h) { return test_length(h); }
Word coil_native_index(Word ctx, Word h, Word i) {
    if (ctx != 42) __builtin_trap();
    return test_read(h, i);
}
#endif

#ifdef BAD_READ
extern void write_report(const Word *);
Word report(Word reason, Word site) {
    Word record[] = {lengths * 10 + reads, reason, site};
    write_report(record);
    return 0;
}

int main(void) {
    if (BAD_READ == 4) length = 0;
    Word i = BAD_READ == 1 ? INT64_MIN : 0;
    Word j = BAD_READ == 2 ? 3 : BAD_READ == 3 ? -1 : 1;
    (void)read_pair(INPUT, i, j);
    return 1;
}
#else
Word report(Word reason, Word site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}

int main(void) {
    if (read_int(INPUT, 2) != -3 || read_pair(INPUT, 0, 2) != INT64_MAX - 3) return 1;
    words[0] = 0;
    words[1] = 255;
    if (read_byte(INPUT, 1) != 255 || read_bool(INPUT, 0) || !read_bool(INPUT, 1)) return 2;
    words[0] = INT64_MIN;
    words[1] = INT64_C(0x7ff8000012345678);
    union { double x; Word bits; } value = {read_float(INPUT, 0)};
    if (value.bits != words[0]) return 3;
    value.x = read_float(INPUT, 1);
    if (value.bits != words[1]) return 4;
    return reads != 8 || lengths != reads;
}
#endif
