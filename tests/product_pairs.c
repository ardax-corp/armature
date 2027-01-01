#include <stdint.h>
#include <stdio.h>

#define DECLARE(mode, bits) \
    extern uint##bits##_t pair_##mode##_u##bits(const uint##bits##_t *, uint##bits##_t *); \
    extern uint##bits##_t pair_##mode##_s##bits(const uint##bits##_t *, uint##bits##_t *)
#define PAIRS(mode) DECLARE(mode, 32); DECLARE(mode, 64)
PAIRS(high);
PAIRS(spill);
PAIRS(reverse);
PAIRS(square);
extern uint64_t pair_hash_u64(const uint64_t *, uint64_t *);

// Widen before multiplying, then inspect the unsigned bit pattern.
#define CHECK(mode, kind, bits, input, product, checksum) do { \
    uint##bits##_t halves[2] = {0, 0}; \
    unsigned __int128 full = (unsigned __int128)(product); \
    uint##bits##_t actual = pair_##mode##_##kind##bits(input, halves); \
    if (halves[0] != (uint##bits##_t)full || \
        halves[1] != (uint##bits##_t)(full >> bits) || \
        actual != (uint##bits##_t)(checksum)) { \
        fprintf(stderr, "failed pair_" #mode "_" #kind #bits " on trial %u\n", trial); \
        return 1; \
    } \
} while (0)
#define BOTH(mode, bits, input, rhs, checksum) do { \
    CHECK(mode, u, bits, input, (unsigned __int128)input[0] * (rhs), checksum); \
    CHECK(mode, s, bits, input, (__int128)(int##bits##_t)input[0] * (int##bits##_t)(rhs), checksum); \
} while (0)
#define WIDTH(bits, input) do { \
    uint##bits##_t x = input[0], y = input[1], sum = 0; \
    for (unsigned i = 2; i < 18; ++i) sum += input[i]; \
    BOTH(high, bits, input, y, x + y); \
    BOTH(spill, bits, input, y, x + y + sum); \
    BOTH(reverse, bits, input, y, x + y + x + sum); \
    BOTH(square, bits, input, x, x + x + sum); \
} while (0)

int main(void) {
    const uint64_t edge[] = {0, 1, UINT64_MAX, 1ULL << 63, INT64_MAX, 1ULL << 31, INT32_MAX};
    const unsigned n = sizeof(edge) / sizeof(edge[0]);
    uint64_t state = 17;
    for (unsigned trial = 0; trial < 512; ++trial) {
        uint64_t wide[18];
        uint32_t narrow[18];
        for (unsigned i = 0; i < 18; ++i) {
            state = state * 6364136223846793005ULL + 1;
            wide[i] = state;
            if (trial < n * n && i < 2) wide[i] = edge[i ? trial / n : trial % n];
            narrow[i] = (uint32_t)wide[i];
        }
        WIDTH(32, narrow);
        WIDTH(64, wide);
        unsigned __int128 product = (unsigned __int128)wide[0] * 0x5851f42d4c957f2dULL;
        uint64_t hash = (uint64_t)product ^ (uint64_t)(product >> 64);
        for (unsigned i = 2; i < 18; ++i) hash += wide[i];
        if (pair_hash_u64(wide, NULL) != hash) return 2;
    }
    return 0;
}
