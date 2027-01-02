#include <assert.h>
#include <stdint.h>
#include <math.h>

typedef uint64_t U;
typedef unsigned __int128 Wide;
extern int64_t quot(int64_t, int64_t), remain(int64_t, int64_t);
extern U high(U, U), rotate(U, U), smaller(U, U), swap_bytes(U), count_bits(U);
extern Wide product(Wide, Wide);
extern double as_double(U);
extern U saturate(double);

int main(void) {
    assert(quot(71, 0) == -1 && remain(71, 0) == 71);
    assert(quot(INT64_MIN, -1) == INT64_MIN && remain(INT64_MIN, -1) == 0);
    assert(quot(-71, 3) == -23 && remain(-71, 3) == -2);
    assert(saturate(NAN) == 0 && saturate(-1.5) == 0 && saturate(3.9) == 3);
    assert(saturate(INFINITY) == UINT64_MAX && saturate(0x1p63) == (UINT64_C(1) << 63));
    U x = 1;
    for (U i = 0; i < 2048; ++i) {
        U y = x * UINT64_C(6364136223846793005) + 1;
        assert(high(x, y) == (U)(((Wide)x * y) >> 64));
        assert(smaller(x, y) == (x < y ? x : y));
        assert(rotate(x, i) == ((x << (i & 63)) | (x >> (-i & 63))));
        assert(swap_bytes(x) == __builtin_bswap64(x));
        assert(count_bits(x) == (U)__builtin_popcountll(x));
        assert(as_double(x) == (double)x);
        assert(saturate((double)x) == (U)(double)x);
        Wide a = ((Wide)x << 64) | y, b = ((Wide)y << 64) | x;
        assert(product(a, b) == a * b);
        x = y;
    }
}
