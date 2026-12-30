#include <stdint.h>

extern int64_t wrap_int8(int64_t);
extern int64_t wrap_int16(int64_t);
extern int64_t wrap_uint8(int64_t);
extern int64_t wrap_uint16(int64_t);
extern int64_t wrap_uint32(int64_t);
extern int64_t wrap_uint64(int64_t);

// Check the argument independently of the result. A simple round-trip
// could mask a missing extension on one side of the ABI boundary.
static int64_t received;

int8_t step_int8(int8_t x) {
    received = x;
    return (int8_t)(x ^ 0x80);
}

int16_t step_int16(int16_t x) {
    received = x;
    return (int16_t)(x ^ 0x8000);
}

uint8_t step_uint8(uint8_t x) {
    received = x;
    return x ^ 0x80;
}

uint16_t step_uint16(uint16_t x) {
    received = x;
    return x ^ 0x8000;
}

uint32_t step_uint32(uint32_t x) {
    received = x;
    return x ^ UINT32_C(0x80000000);
}

uint64_t step_uint64(uint64_t x) {
    received = (int64_t)x;
    return x ^ (UINT64_C(1) << 63);
}

static int check(int64_t x) {
    if (wrap_int8(x) != (int8_t)(x ^ 128) || received != (int8_t)x) return 1;
    if (wrap_int16(x) != (int16_t)(x ^ 32768) || received != (int16_t)x) return 2;
    if (wrap_uint8(x) != (uint8_t)(x ^ 128) || received != (uint8_t)x) return 3;
    if (wrap_uint16(x) != (uint16_t)(x ^ 32768) || received != (uint16_t)x) return 4;
    if (wrap_uint32(x) != (uint32_t)(x ^ UINT32_C(0x80000000)) || received != (uint32_t)x) return 5;
    if (wrap_uint64(x) != (x ^ INT64_MIN) || received != x) return 6;
    return 0;
}

int main(void) {
    for (int64_t x = -32768; x <= 32767; ++x) {
        int failure = check(x);
        if (failure) return failure;
    }
    const int64_t edges[] = {INT64_MIN, INT64_MAX, INT32_MIN, INT32_MAX,
                             UINT32_MAX, INT64_C(0x123456788765fedc)};
    for (unsigned i = 0; i < sizeof edges / sizeof *edges; ++i) {
        int failure = check(edges[i]);
        if (failure) return failure;
    }
    return 0;
}
