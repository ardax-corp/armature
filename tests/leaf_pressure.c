#include <stdint.h>

extern uint64_t mixed(int64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern uint64_t *leaf_pressure(int64_t, uint64_t *);

static uint64_t reference(int64_t n, uint64_t x, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    uint64_t sum = 0;
    for (int64_t i = 0; i < n; ++i) {
        if ((x & 1) == 0) x += a * b;
        else x ^= c - d;
        sum += x;
    }
    return sum;
}

static int pressure(int64_t n, uint64_t seed) {
    uint64_t actual[22], expected[20];
    actual[0] = seed;
    actual[21] = ~seed;
    for (unsigned j = 0; j < 20; ++j) {
        seed = seed * UINT64_C(6364136223846793005) + 1;
        expected[j] = actual[j + 1] = seed;
    }
    for (int64_t count = n; count > 0; --count) {
        uint64_t first = expected[0];
        for (unsigned j = 0; j < 19; ++j) expected[j] += expected[j + 1] ^ (uint64_t)count;
        expected[19] += first ^ (uint64_t)count;
    }
    if (leaf_pressure(n, actual + 1) != actual + 1 || actual[0] != ~actual[21]) return 1;
    for (unsigned j = 0; j < 20; ++j)
        if (actual[j + 1] != expected[j]) return 2;
    return 0;
}

int main(void) {
    const int64_t counts[] = {INT64_MIN, -1, 0, 1, 2, 3, 7, 19, 20, 21, 127, 1024};
    const uint64_t data[] = {
        0, 1, 2, UINT64_MAX, INT64_MAX, UINT64_C(1) << 63,
        UINT64_C(0xfedcba9876543210), UINT64_C(0x0123456789abcdef)
    };
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; ++i) {
        int64_t n = counts[i];
        for (unsigned j = 0; j < 8; ++j) {
            uint64_t x = data[j];
            int status = pressure(n, x);
            if (status) return status;
            for (unsigned k = 0; k < 8; ++k) {
                uint64_t a = data[k], b = data[(j + k) % 8];
                uint64_t c = data[(j + 3) % 8], d = data[(k + 5) % 8];
                if (mixed(n, x, a, b, c, d) != reference(n, x, a, b, c, d)) return 3;
            }
        }
    }
    return 0;
}
