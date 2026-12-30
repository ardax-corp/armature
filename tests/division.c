// The IR operation is total. The Coil frontend must still enforce checks.
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>

extern int64_t by_zero(int64_t);
extern int64_t by_negative_one(int64_t);
extern int64_t mod_negative_one(int64_t);
extern int64_t by_eight(int64_t);
extern int64_t mod_eight(int64_t);

static jmp_buf panic;
static uint64_t reported;

uint64_t report(uint64_t reason, uint64_t site) {
    (void)site;
    reported = reason;
    longjmp(panic, 1);
}

static void expect(int64_t (*fn)(int64_t), int64_t value, uint64_t reason) {
    if (setjmp(panic) == 0) {
        fn(value);
        assert(0);
    }
    assert(reported == reason);
}

int main(void) {
    expect(by_zero, 17, 2);
    expect(by_negative_one, INT64_MIN, 1);
    assert(by_negative_one(7) == -7);
    assert(mod_negative_one(INT64_MIN) == 0);
    int64_t cases[] = {INT64_MIN, INT64_MIN + 1, -9, -8, -7, 0, 7, 8, 9, INT64_MAX};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        assert(by_eight(cases[i]) == cases[i] / 8);
        assert(mod_eight(cases[i]) == cases[i] % 8);
    }
}
