// Operations on bits, spelled without the instructions that do them.
#include "kernel.h"

KERNEL U popcount_loop(const U *p, I n) {
    U count = 0;
    for (I i = 0; i < n; i++) {
        U x = p[i];
        while (x != 0) {
            x &= x - 1;
            count++;
        }
    }
    return count;
}
RUN(popcount_loop) { return popcount_loop(AT(U, 0), n); }

KERNEL U popcount_masks(const U *p, I n) {
    U count = 0;
    for (I i = 0; i < n; i++) {
        U x = p[i];
        x = x - (x >> 1 & 0x5555555555555555);
        x = (x & 0x3333333333333333) + (x >> 2 & 0x3333333333333333);
        x = (x + (x >> 4)) & 0x0f0f0f0f0f0f0f0f;
        count += x * 0x0101010101010101 >> 56;
    }
    return count;
}
RUN(popcount_masks) { return popcount_masks(AT(U, 0), n); }

KERNEL U leading_zeros_loop(const U *p, I n) {
    U count = 0;
    for (I i = 0; i < n; i++) {
        U x = p[i];
        I zeros = 64;
        while (x != 0) {
            x >>= 1;
            zeros--;
        }
        count += (U)zeros;
    }
    return count;
}
RUN(leading_zeros_loop) { return leading_zeros_loop(AT(U, 0), n); }

KERNEL U lowest_bit(const U *p, I n) {
    U all = 0;
    for (I i = 0; i < n; i++) all += p[i] & (0 - p[i]);
    return all;
}
RUN(lowest_bit) { return lowest_bit(AT(U, 0), n); }

KERNEL void byte_swap_shifts(W *out, const W *p, I n) {
    for (I i = 0; i < n; i++) {
        W x = p[i];
        out[i] = x << 24 | (x & 0xff00) << 8 | (x >> 8 & 0xff00) | x >> 24;
    }
}
RUN(byte_swap_shifts) { byte_swap_shifts(AT(W, 4096), AT(W, 0), n); return 0; }

KERNEL void rotate_shifts(W *out, const W *p, I n) {
    for (I i = 0; i < n; i++) out[i] = p[i] << 7 | p[i] >> 25;
}
RUN(rotate_shifts) { rotate_shifts(AT(W, 4096), AT(W, 0), n); return 0; }

KERNEL U parity_folds(const U *p, I n) {
    U odd = 0;
    for (I i = 0; i < n; i++) {
        U x = p[i];
        x ^= x >> 32;
        x ^= x >> 16;
        x ^= x >> 8;
        x ^= x >> 4;
        x ^= x >> 2;
        x ^= x >> 1;
        odd += x & 1;
    }
    return odd;
}
RUN(parity_folds) { return parity_folds(AT(U, 0), n); }

KERNEL void bit_reverse_masks(W *out, const W *p, I n) {
    for (I i = 0; i < n; i++) {
        W x = p[i];
        x = (x >> 1 & 0x55555555) | (x & 0x55555555) << 1;
        x = (x >> 2 & 0x33333333) | (x & 0x33333333) << 2;
        x = (x >> 4 & 0x0f0f0f0f) | (x & 0x0f0f0f0f) << 4;
        x = (x >> 8 & 0x00ff00ff) | (x & 0x00ff00ff) << 8;
        out[i] = x >> 16 | x << 16;
    }
}
RUN(bit_reverse_masks) { bit_reverse_masks(AT(W, 4096), AT(W, 0), n); return 0; }

KERNEL void absolute_shifts(W *out, const W *p, I n) {
    for (I i = 0; i < n; i++) {
        W sign = (W)((int32_t)p[i] >> 31);
        out[i] = (p[i] ^ sign) - sign;
    }
}
RUN(absolute_shifts) { absolute_shifts(AT(W, 4096), AT(W, 0), n); return 0; }

// Interleave the low 16 bits of two coordinates.
static inline W spread(W x) {
    x &= 0xffff;
    x = (x | x << 8) & 0x00ff00ff;
    x = (x | x << 4) & 0x0f0f0f0f;
    x = (x | x << 2) & 0x33333333;
    return (x | x << 1) & 0x55555555;
}
KERNEL void morton_codes(W *out, const W *x, const W *y, I n) {
    for (I i = 0; i < n; i++) out[i] = spread(x[i]) | spread(y[i]) << 1;
}
RUN(morton_codes) { morton_codes(AT(W, 8192), AT(W, 0), AT(W, 4096), n); return 0; }
