// Hashes, checksums and ciphers. Words are little-endian in memory.
#include "kernel.h"

#define ROTATE(x, n) ((x) << (n) | (x) >> (32 - (n)))

KERNEL U fnv1a(const B *p, I n) {
    U hash = 0xcbf29ce484222325;
    for (I i = 0; i < n; i++) hash = (hash ^ p[i]) * 0x100000001b3;
    return hash;
}
RUN(fnv1a) { return fnv1a(AT(B, 0), n); }

// The body of MurmurHash3 without its two multiplications of the input.
KERNEL W rotate_mix(const W *p, I n) {
    W hash = 0x9e3779b9;
    for (I i = 0; i < n; i++) {
        hash ^= p[i];
        hash = ROTATE(hash, 13);
        hash = hash * 5 + 0xe6546b64;
    }
    return hash;
}
RUN(rotate_mix) { return rotate_mix(AT(W, 0), n); }

// The four lanes of xxHash32 over n blocks of 16 bytes, with the seed zero.
KERNEL W xxhash32_lanes(const W *p, I n) {
    W a = 0x24234428, b = 0x85ebca77, c = 0, d = 0x61c8864f;
    for (I i = 0; i < n; i++) {
        a = ROTATE(a + p[i * 4] * 0x85ebca77, 13) * 0x9e3779b1;
        b = ROTATE(b + p[i * 4 + 1] * 0x85ebca77, 13) * 0x9e3779b1;
        c = ROTATE(c + p[i * 4 + 2] * 0x85ebca77, 13) * 0x9e3779b1;
        d = ROTATE(d + p[i * 4 + 3] * 0x85ebca77, 13) * 0x9e3779b1;
    }
    return ROTATE(a, 1) + ROTATE(b, 7) + ROTATE(c, 12) + ROTATE(d, 18);
}
RUN(xxhash32_lanes) { return xxhash32_lanes(AT(W, 0), n); }

KERNEL W crc32_bits(const B *p, I n) {
    W crc = 0xffffffff;
    for (I i = 0; i < n; i++) {
        crc ^= p[i];
        for (I k = 0; k < 8; k++) crc = crc >> 1 ^ ((0 - (crc & 1)) & 0xedb88320);
    }
    return crc ^ 0xffffffff;
}
RUN(crc32_bits) { return crc32_bits(AT(B, 0), n); }

KERNEL W crc32_table(const B *p, const W *table, I n) {
    W crc = 0xffffffff;
    for (I i = 0; i < n; i++) crc = crc >> 8 ^ table[(crc ^ p[i]) & 255];
    return crc ^ 0xffffffff;
}
RUN(crc32_table) { return crc32_table(AT(B, 0), AT(W, 4096), n); }

// At most 5,552 bytes, so the sums need no remainder inside the loop.
KERNEL W adler32(const B *p, I n) {
    W a = 1, b = 0;
    for (I i = 0; i < n; i++) {
        a += p[i];
        b += a;
    }
    return (b % 65521) << 16 | a % 65521;
}
RUN(adler32) { return adler32(AT(B, 0), n); }

// n blocks of 64 bytes, without the padding. The words are already in host
// order. `state` holds the initial value and then the result.
KERNEL void sha256_blocks(W *out, const W *state, const W *p, const W *k, I n) {
    W w[64];
    for (I i = 0; i < 8; i++) out[i] = state[i];
    for (I block = 0; block < n; block++) {
        for (I i = 0; i < 16; i++) w[i] = p[block * 16 + i];
        for (I i = 16; i < 64; i++) {
            W x = w[i - 15], y = w[i - 2];
            W s0 = ROTATE(x, 25) ^ ROTATE(x, 14) ^ x >> 3;
            W s1 = ROTATE(y, 15) ^ ROTATE(y, 13) ^ y >> 10;
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        W a = out[0], b = out[1], c = out[2], d = out[3];
        W e = out[4], f = out[5], g = out[6], h = out[7];
        for (I i = 0; i < 64; i++) {
            W s1 = ROTATE(e, 26) ^ ROTATE(e, 21) ^ ROTATE(e, 7);
            W t1 = h + s1 + ((e & f) ^ (~e & g)) + k[i] + w[i];
            W s0 = ROTATE(a, 30) ^ ROTATE(a, 19) ^ ROTATE(a, 10);
            W t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));
            h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        out[0] += a, out[1] += b, out[2] += c, out[3] += d;
        out[4] += e, out[5] += f, out[6] += g, out[7] += h;
    }
}
RUN(sha256_blocks) { sha256_blocks(AT(W, 8192), AT(W, 4352), AT(W, 0), AT(W, 4096), n); return 0; }

// n blocks of key stream. Word 12 of the state counts blocks.
#define QUARTER(a, b, c, d) \
    x##a += x##b, x##d = ROTATE(x##d ^ x##a, 16), x##c += x##d, x##b = ROTATE(x##b ^ x##c, 12), \
    x##a += x##b, x##d = ROTATE(x##d ^ x##a, 8), x##c += x##d, x##b = ROTATE(x##b ^ x##c, 7)
KERNEL void chacha20_blocks(W *out, const W *s, I n) {
    for (I block = 0; block < n; block++) {
        W count = s[12] + (W)block;
        W x0 = s[0], x1 = s[1], x2 = s[2], x3 = s[3], x4 = s[4], x5 = s[5], x6 = s[6], x7 = s[7];
        W x8 = s[8], x9 = s[9], x10 = s[10], x11 = s[11], x12 = count, x13 = s[13], x14 = s[14], x15 = s[15];
        for (I i = 0; i < 10; i++) {
            QUARTER(0, 4, 8, 12);
            QUARTER(1, 5, 9, 13);
            QUARTER(2, 6, 10, 14);
            QUARTER(3, 7, 11, 15);
            QUARTER(0, 5, 10, 15);
            QUARTER(1, 6, 11, 12);
            QUARTER(2, 7, 8, 13);
            QUARTER(3, 4, 9, 14);
        }
        W *o = out + block * 16;
        o[0] = x0 + s[0], o[1] = x1 + s[1], o[2] = x2 + s[2], o[3] = x3 + s[3];
        o[4] = x4 + s[4], o[5] = x5 + s[5], o[6] = x6 + s[6], o[7] = x7 + s[7];
        o[8] = x8 + s[8], o[9] = x9 + s[9], o[10] = x10 + s[10], o[11] = x11 + s[11];
        o[12] = x12 + count, o[13] = x13 + s[13], o[14] = x14 + s[14], o[15] = x15 + s[15];
    }
}
RUN(chacha20_blocks) { chacha20_blocks(AT(W, 4096), AT(W, 0), n); return 0; }
