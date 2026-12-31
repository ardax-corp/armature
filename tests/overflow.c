#include <stdint.h>

typedef int checked32(int32_t, int32_t, uint32_t *);
typedef int checked64(int64_t, int64_t, uint64_t *);
extern checked32 ok_add32, bad_add32, ok_sub32, bad_sub32, ok_mul32, bad_mul32;
extern checked64 ok_add64, bad_add64, ok_sub64, bad_sub64, ok_mul64, bad_mul64;

static checked32 *const ops32[][2] = {
    {ok_add32, bad_add32}, {ok_sub32, bad_sub32}, {ok_mul32, bad_mul32}
};
static checked64 *const ops64[][2] = {
    {ok_add64, bad_add64}, {ok_sub64, bad_sub64}, {ok_mul64, bad_mul64}
};

// Test the mathematical bounds separately from the modular result. Even
// the magnitude of INT64_MIN is representable as an unsigned word.
static int overflow(int op, int64_t x, int64_t y, int64_t lo, int64_t hi) {
    if (op == 0) return y > 0 ? x > hi - y : x < lo - y;
    if (op == 1) return y > 0 ? x < lo + y : x > hi + y;
    uint64_t a = x < 0 ? 0 - (uint64_t)x : (uint64_t)x;
    uint64_t b = y < 0 ? 0 - (uint64_t)y : (uint64_t)y;
    uint64_t limit = (uint64_t)hi + ((x < 0) != (y < 0));
    return b && a > limit / b;
}

static uint64_t wrapped(int op, uint64_t x, uint64_t y) {
    return op == 0 ? x + y : op == 1 ? x - y : x * y;
}

int main(void) {
    const int32_t small[] = {
        INT32_MIN, INT32_MIN + 1, INT32_MIN / 2, -46341, -46340, -2, -1, 0, 1, 2,
        46340, 46341, INT32_MAX / 2, INT32_MAX / 2 + 1, INT32_MAX - 1, INT32_MAX
    };
    const int64_t large[] = {
        INT64_MIN, INT64_MIN + 1, INT64_MIN / 2, -4294967296LL, -3037000500LL,
        -3037000499LL, -2, -1, 0, 1, 2, 3037000499LL, 3037000500LL, 4294967296LL,
        INT64_MAX / 2, INT64_MAX / 2 + 1, INT64_MAX - 1, INT64_MAX
    };
    for (int op = 0; op < 3; ++op) {
        for (int dir = 0; dir < 2; ++dir) {
            for (unsigned i = 0; i < sizeof small / sizeof *small; ++i) {
                for (unsigned j = 0; j < sizeof small / sizeof *small; ++j) {
                    int32_t x = small[i], y = small[j];
                    uint32_t low = (uint32_t)wrapped(op, x, y);
                    uint32_t out[3] = {~(uint32_t)x, ~(uint32_t)y, ~low};
                    int flag = ops32[op][dir](x, y, out);
                    if (flag != overflow(op, x, y, INT32_MIN, INT32_MAX) ||
                        out[0] != (uint32_t)x || out[1] != (uint32_t)y || out[2] != low)
                        return 1 + 2 * op + dir;
                }
            }
            for (unsigned i = 0; i < sizeof large / sizeof *large; ++i) {
                for (unsigned j = 0; j < sizeof large / sizeof *large; ++j) {
                    int64_t x = large[i], y = large[j];
                    uint64_t low = wrapped(op, x, y);
                    uint64_t out[3] = {~(uint64_t)x, ~(uint64_t)y, ~low};
                    int flag = ops64[op][dir](x, y, out);
                    if (flag != overflow(op, x, y, INT64_MIN, INT64_MAX) ||
                        out[0] != (uint64_t)x || out[1] != (uint64_t)y || out[2] != low)
                        return 7 + 2 * op + dir;
                }
            }
        }
    }
    return 0;
}
