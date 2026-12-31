#include <stdint.h>

typedef uint64_t H;
extern H int_array(int64_t, int64_t);
extern H double_array(double, double);
extern H bool_array(_Bool, _Bool);
extern H byte_array(int64_t, int64_t);
extern H choose_array(_Bool, int64_t, int64_t);
extern H empty_array(void);
extern H single_array(double, double);

static int calls;
#ifdef FAIL_ARRAY
extern void write_report(const uint64_t *);

H test_array(const uint64_t *words, int64_t count, int64_t storage) {
    if (words && count == (FAIL_ARRAY ? 1 : 2) && storage == 1) ++calls;
    return 0;
}

int64_t report(int64_t reason, int64_t site) {
    uint64_t record[] = {calls, reason, site};
    write_report(record);
    return 0;
}

int main(void) {
    (void)choose_array(FAIL_ARRAY, 7, 9);
    return 1;
}
#else
// The high bit alone must count as success, even with a zero low word.
// Copy while the generated function's slot is live.
#define TOKEN (UINT64_C(1) << 63)
static uint64_t copy[3];
static int64_t length, kind;

H test_array(const uint64_t *words, int64_t count, int64_t storage) {
    if (count < 0 || count > 3 || (!words != !count) || ((uintptr_t)words & 7)) return 0;
    for (int i = 0; i < count; ++i) copy[i] = words[i];
    length = count;
    kind = storage;
    ++calls;
    return TOKEN;
}

int64_t report(int64_t reason, int64_t site) {
    (void)reason;
    (void)site;
    return 0;
}

int main(void) {
    if (int_array(INT64_MIN, 7) != TOKEN || length != 3 || kind != 1
        || copy[0] != TOKEN || copy[1] != 7 || copy[2] != TOKEN) return 1;
    union { uint64_t bits; double value; } nan = {UINT64_C(0x7ff8000012345678)};
    if (double_array(nan.value, -0.0) != TOKEN || length != 2 || kind != 1
        || copy[0] != TOKEN || copy[1] != nan.bits) return 2;
    if (bool_array(1, 0) != TOKEN || length != 2 || kind != 3 || copy[0] != 1 || copy[1]) return 3;
    if (byte_array(128, 255) != TOKEN || length != 2 || kind != 3 || copy[0] != 255 || copy[1] != 128) return 4;
    if (choose_array(1, 7, 9) != TOKEN || length != 1 || kind != 1 || copy[0] != 7) return 5;
    if (choose_array(0, 7, 9) != TOKEN || length != 2 || kind != 1 || copy[0] != 9 || copy[1] != 7) return 6;
    if (empty_array() != TOKEN || length || kind != 1) return 7;
    if (single_array(16777217.0, -0.0) != TOKEN || length != 2 || kind != 5
        || copy[0] != UINT64_C(0x4170000000000000) || copy[1] != TOKEN) return 8;
    return calls != 8;
}
#endif
