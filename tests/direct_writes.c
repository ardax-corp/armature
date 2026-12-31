#include <stdint.h>

typedef int64_t Word;
#define HANDLE INT64_MIN
#ifdef ARCHIVE
#define PARAMS Word, Word
#define INPUT 42, HANDLE
#else
#define PARAMS Word
#define INPUT HANDLE
#endif
extern Word write_int(PARAMS, Word, Word);
extern Word write_float(PARAMS, Word, double);
extern Word write_byte(PARAMS, Word, Word);
extern Word write_bool(PARAMS, Word, _Bool);
extern Word swap(PARAMS, Word, Word);

static Word words[2], lengths, reads, writes;

Word test_length(Word h) {
    if (h != HANDLE) __builtin_trap();
    ++lengths;
    return 2;
}

static void check(Word h, Word i) {
    if (h != HANDLE || (uint64_t)i >= 2 || reads + writes + 1 != lengths) __builtin_trap();
}

Word test_read(Word h, Word i) {
    check(h, i);
    ++reads;
    return words[i];
}

void test_write(Word h, Word i, Word bits) {
    check(h, i);
    ++writes;
    words[i] = bits;
}

#ifdef ARCHIVE
Word coil_native_len(Word h) { return test_length(h); }
Word coil_native_index(Word ctx, Word h, Word i) {
    if (ctx != 42) __builtin_trap();
    return test_read(h, i);
}
Word coil_native_store_index(Word ctx, Word h, Word i, Word bits) {
    if (ctx != 42) __builtin_trap();
    test_write(h, i, bits);
    return bits;
}
#endif

#ifdef BAD_WRITE
extern void write_report(const Word *);
Word report(Word reason, Word site) {
    Word record[] = {100 * writes + 10 * lengths + reads, reason, site};
    write_report(record);
    return 0;
}

int main(void) {
    if (BAD_WRITE == 0) write_int(INPUT, -1, 5);
    if (BAD_WRITE == 1) write_float(INPUT, 2, 0.25);
    if (BAD_WRITE == 2) write_bool(INPUT, INT64_MIN, 1);
    if (BAD_WRITE == 3) write_byte(INPUT, INT64_MAX, 255);
    if (BAD_WRITE == 4) swap(INPUT, 1, 2);
    return 1;
}
#else
Word report(Word reason, Word site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}

int main(void) {
    if (write_int(INPUT, 0, -9) || words[0] != -9) return 1;
    if (write_float(INPUT, 1, -0.0) || words[1] != INT64_MIN) return 2;
    union { Word bits; double x; } nan = {INT64_C(0x7ff8000012345678)};
    if (write_float(INPUT, 1, nan.x) || words[1] != nan.bits) return 3;
    if (write_bool(INPUT, 0, 0) || words[0]) return 4;
    if (write_bool(INPUT, 0, 1) || words[0] != 1) return 5;
    if (write_byte(INPUT, 1, 255) || words[1] != 255) return 6;
    if (swap(INPUT, 0, 1) || words[0] != 255 || words[1] != 1) return 7;
    if (swap(INPUT, 1, 1) || words[0] != 255 || words[1] != 1) return 8;
    return writes != 10 || reads != 4 || lengths != 14;
}
#endif
