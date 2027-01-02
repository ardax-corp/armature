// Bytes, blocks of memory and text.
#include "kernel.h"

KERNEL U sum_u8(const B *p, I n) {
    U sum = 0;
    for (I i = 0; i < n; i++) sum += p[i];
    return sum;
}
RUN(sum_u8) { return sum_u8(AT(B, 0), n); }

KERNEL U count_byte(const B *p, W wanted, I n) {
    U count = 0;
    for (I i = 0; i < n; i++) count += p[i] == wanted;
    return count;
}
RUN(count_byte) { return count_byte(AT(B, 0), 'e', n); }

// The first place where two buffers differ, or n.
KERNEL I first_difference(const B *a, const B *b, I n) {
    I i = 0;
    while (i < n && a[i] == b[i]) i++;
    return i;
}
RUN(first_difference) { return (U)first_difference(AT(B, 0), AT(B, 4096), n); }

KERNEL I find_byte(const B *p, W wanted, I n) {
    I i = 0;
    while (i < n && p[i] != wanted) i++;
    return i;
}
RUN(find_byte) { return (U)find_byte(AT(B, 0), 0, n); }

KERNEL void lower_case(B *out, const B *p, I n) {
    for (I i = 0; i < n; i++) {
        W c = p[i];
        out[i] = (B)(c - 'A' < 26 ? c + 32 : c);
    }
}
RUN(lower_case) { lower_case(AT(B, 4096), AT(B, 0), n); return 0; }

KERNEL void copy_u8(B *out, const B *p, I n) {
    for (I i = 0; i < n; i++) out[i] = p[i];
}
RUN(copy_u8) { copy_u8(AT(B, 4096), AT(B, 0), n); return 0; }

KERNEL void zero_u8(B *out, I n) {
    for (I i = 0; i < n; i++) out[i] = 0;
}
RUN(zero_u8) { zero_u8(AT(B, 4096), n); return 0; }

KERNEL void fill_u32(W *out, W value, I n) {
    for (I i = 0; i < n; i++) out[i] = value;
}
RUN(fill_u32) { fill_u32(AT(W, 4096), 0x01020304, n); return 0; }

// Count characters and, from bit 16, bytes that break a sequence. This checks
// sequence lengths and continuation bytes only.
KERNEL W utf8_sequences(const B *p, I n) {
    W left = 0, starts = 0, bad = 0;
    for (I i = 0; i < n; i++) {
        W c = p[i];
        if (left != 0) {
            bad += (c & 0xc0) != 0x80;
            left--;
        } else {
            starts++;
            if (c >= 0x80) {
                bad += c - 0xc2 > 0x32;
                left = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            }
        }
    }
    return (bad + left) << 16 | starts;
}
RUN(utf8_sequences) { return utf8_sequences(AT(B, 0), n); }

// Two digits become a byte. The input has only digits.
KERNEL void hex_decode(B *out, const B *p, I n) {
    for (I i = 0; i < n; i++) {
        W high = p[i * 2], low = p[i * 2 + 1];
        high = high <= '9' ? high - '0' : (high | 32) - 'a' + 10;
        low = low <= '9' ? low - '0' : (low | 32) - 'a' + 10;
        out[i] = (B)(high << 4 | low);
    }
}
RUN(hex_decode) { hex_decode(AT(B, 4096), AT(B, 0), n); return 0; }

// The sum of unsigned decimal numbers, each ended by one other byte.
KERNEL U sum_decimals(const B *p, I n) {
    U sum = 0, value = 0;
    for (I i = 0; i < n; i++) {
        W digit = (W)p[i] - '0';
        if (digit < 10) {
            value = value * 10 + digit;
        } else {
            sum += value;
            value = 0;
        }
    }
    return sum;
}
RUN(sum_decimals) { return sum_decimals(AT(B, 0), n); }
