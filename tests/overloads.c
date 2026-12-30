#include <assert.h>
#include <stdint.h>

extern double apply_both(int64_t, double);

int main(void) {
    assert(apply_both(8, 25.0) == 16.0);
    assert(apply_both(-10, 6.25) == -4.5);
    assert(apply_both(INT64_MAX, 0.0) == -0x1p63);
}
