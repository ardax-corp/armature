#include <assert.h>
#include <stdint.h>
#include <math.h>

typedef void *kernel(void *, const void *, const void *);
extern kernel one, two, products, greater_equal;
extern int64_t armature_jit_features(void);

int main(void) {
    assert((armature_jit_features() & 384) == 384);
    uint32_t a[] = {0, 1, 2, 3, 0xffffffff, 7, 8, 9};
    uint32_t b[] = {3, 4, 5, 6, 7, 8, 9, 10};
    uint32_t out[9] = {0};
    assert(one(out, a, b) == out);
    for (int i = 0; i < 8; ++i)
        assert(out[i] == (i < 4 ? (a[i] + b[i]) << 2 : 0));
    assert(two(out, a, b) == out);
    for (int i = 0; i < 8; ++i)
        assert(out[i] == (a[i] + b[i]) << 2);
    assert(out[8] == 0);

    double x[] = {4, -2, 6, NAN}, y[] = {4, 0.5, 3, 2};
    uint64_t mask[4];
    assert(greater_equal(mask, x, y) == mask);
    for (int i = 0; i < 4; ++i)
        assert(mask[i] == (x[i] >= y[i] ? UINT64_MAX : 0));
    assert(products(x, x, y) == x);
    assert(x[0] == 16 && x[1] == -1 && x[2] == 18 && isnan(x[3]));
}
