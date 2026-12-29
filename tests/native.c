#include <stdint.h>
#include <stdio.h>

extern uint64_t reduction(uint64_t a, uint64_t b);
extern uint64_t spill_loop(uint64_t a, uint64_t b);
extern uint64_t example(uint64_t a, uint64_t b);

extern uint64_t swaps(uint64_t a, uint64_t b);
extern uint64_t flow(uint64_t a, uint64_t b);

static uint64_t reference(uint64_t a, uint64_t b) {
    uint64_t x;
    if (a == b) x = 7;
    else if ((int64_t)a < (int64_t)b) x = 3 + (a < b);
    else x = a - b;
    do { x *= 2; } while (x & 15);
    return x;
}

extern uint32_t mix(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t);

static uint32_t mix_ref(uint64_t a, uint64_t b, uint32_t x, uint32_t y, uint32_t z, uint32_t k) {
    uint64_t sum = a + b;
    uint32_t low = sum * sum < a;
    uint32_t product = (x - y) * z;
    uint32_t sign = (int32_t)product < (int32_t)k;
    return (product - 19u) ^ (low - sign);
}

int main(void) {
    const uint64_t inputs[] = {0, 1, 2, UINT32_MAX, UINT64_MAX, 1ULL << 63, 0xabcdef0123456789ULL};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; ++i) {
        for (unsigned j = 0; j < sizeof inputs / sizeof *inputs; ++j) {
            uint64_t a = inputs[i], b = inputs[j];
            uint64_t mask = a | ((uint64_t)-17 & (UINT32_MAX ^ b));
            uint64_t expected = ((a + b * (0x123456789abcdef0ULL - mask)) * a) ^ b;
            uint32_t x = a, y = b, z = (a >> 32) + 3, k = b >> 32;
            if (reduction(a, b) != a * b - 36 * a - 666) return 4;
            uint64_t v = a, original;
            for (unsigned n = 0; n <= (b & 3); ++n) {
                original = v ^ 20;
                v = original + 210;
            }
            if (spill_loop(a, b) != (v ^ original)) return 5;
            if (swaps(a, b) != (a & 1 ? b : a + a - b)) return 3;
            if (mix(a, b, x, y, z, k) != mix_ref(a, b, x, y, z, k)) return 2;
            if (example(a, b) != expected || flow(a, b) != reference(a, b)) {
                fprintf(stderr, "mismatch at inputs %u, %u\n", i, j);
                return 1;
            }
        }
    }
    puts("native C ABI passed");
}
