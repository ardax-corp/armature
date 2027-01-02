#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char byte;
typedef void *shifts(void *, const void *);

#define WIDTHS(M, op) M(op##8) M(op##16) M(op##32) M(op##64)
#define DECL(name) extern shifts v_##name, s_##name;
#define ROW(name) {#name, v_##name, s_##name},
WIDTHS(DECL, shl) WIDTHS(DECL, shru) WIDTHS(DECL, shrs)

static const struct { const char *name; shifts *lanes, *scalar; } table[] = {
    WIDTHS(ROW, shl) WIDTHS(ROW, shru) WIDTHS(ROW, shrs)
};

static uint64_t shift(int op, int bits, uint64_t x, int count) {
    uint64_t all = bits == 64 ? ~UINT64_C(0) : (UINT64_C(1) << bits) - 1;
    if (op == 0) return (x << count) & all;
    uint64_t y = x >> count;
    if (op == 2 && (x >> (bits - 1)) && count) y |= all & ~(all >> count);
    return y;
}

int main(void) {
    static const uint64_t words[] = {
        0, ~UINT64_C(0), UINT64_C(0x8000000000000000), UINT64_C(0x7fffffffffffffff),
        UINT64_C(0x8080808080808080), UINT64_C(0x7f7f7f7f7f7f7f7f), UINT64_C(0x0123456789abcdef),
        UINT64_C(0xfedcba9876543210), UINT64_C(0x80007fff80017ffe), UINT64_C(0x800000007fffffff),
        UINT64_C(0xff00ff0000ff00ff), 1,
    };
    int n = sizeof words / sizeof words[0];
    for (int f = 0; f < 12; ++f) for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) {
        int op = f / 4, bits = 8 << (f % 4), size = bits / 8;
        _Alignas(16) byte in[16], want[32 * 64], out[32 * 64];
        memcpy(in, &words[i], 8);
        memcpy(in + 8, &words[j], 8);
        memset(want, 0x5a, sizeof want);
        for (int count = 0; count < bits; ++count) for (int lane = 0; lane < 16; lane += size) {
            uint64_t x = 0;
            memcpy(&x, in + lane, size);
            uint64_t y = shift(op, bits, x, count), z = y - x;
            memcpy(want + 32 * count + lane, &y, size);
            memcpy(want + 32 * count + 16 + lane, &z, size);
        }
        for (int scalar = 0; scalar < 2; ++scalar) {
            shifts *fn = scalar ? table[f].scalar : table[f].lanes;
            memset(out, 0x5a, sizeof out);
            if (fn(out, in) == out && !memcmp(out, want, sizeof out)) continue;
            int at = 0;
            while (at < (int)sizeof out && out[at] == want[at]) ++at;
            fprintf(stderr, "%s%s failed for a count of %d at byte %d\n", table[f].name,
                    scalar ? " in scalar code" : "", at / 32, at % 32);
            return 1;
        }
    }
    return 0;
}
