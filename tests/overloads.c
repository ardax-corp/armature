#include <assert.h>
#include <stdint.h>

extern double apply_both(int64_t, double);

extern double pick_inputs(_Bool, int64_t, double);

int main(void) {
    assert(pick_inputs(1, -3, 100.0) == 5.0);
    assert(pick_inputs(0, -3, 6.25) == 13.5);
    assert(apply_both(8, 25.0) == 16.0);
    assert(apply_both(-10, 6.25) == -4.5);
    assert(apply_both(INT64_MAX, 0.0) == -0x1p63);
}
