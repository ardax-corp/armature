#include <stdint.h>
#include <string.h>

extern uint32_t pick_u32(uint32_t, uint32_t, uint32_t);
extern uint64_t pick_u64(uint32_t, uint64_t, uint64_t);
extern _Bool pick_bool(uint32_t, _Bool, _Bool);
extern float pick_f32(uint32_t, float, float);
extern double pick_f64(uint32_t, double, double);
extern uint64_t *pick_wide(uint64_t *, uint32_t, const uint64_t *, const uint64_t *);
extern int64_t min_signed(int64_t, int64_t);
extern double pick_ordered(double, double);
extern uint64_t pick_pressure(const uint64_t *);
extern uint64_t pick_fp_pressure(const uint64_t *);
extern uint64_t pick_branch(uint64_t, uint64_t);

extern uint32_t pick_signed32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *);
extern uint32_t pick_carry32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *);
extern uint32_t pick_borrow32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *);
extern uint64_t pick_signed64(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t *);
extern uint64_t pick_carry64(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t *);
extern uint64_t pick_borrow64(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t *);

static int live32(uint32_t a, uint32_t b) {
    const uint32_t yes = 0xf00dcafeu, no = 0x02134567u;
    uint32_t out[3][3] = {{0}};
    if (pick_signed32(a, b, yes, no, out[0]) != ((int32_t)a >= (int32_t)b ? yes : no)) return 12;
    if (pick_carry32(a, b, yes, no, out[1]) != (a > UINT32_MAX - b ? yes : no)) return 13;
    if (pick_borrow32(a, b, yes, no, out[2]) != (a < b ? yes : no)) return 14;
    for (unsigned i = 0; i < 3; ++i)
        if (out[i][0] != yes || out[i][1] != no) return 15;
    return out[1][2] == a + b && out[2][2] == a - b ? 0 : 16;
}

static int live64(uint64_t a, uint64_t b) {
    const uint64_t yes = UINT64_C(0xf00dcafe12345678), no = UINT64_C(0x021345679abcdef0);
    uint64_t out[3][3] = {{0}};
    if (pick_signed64(a, b, yes, no, out[0]) != ((int64_t)a >= (int64_t)b ? yes : no)) return 17;
    if (pick_carry64(a, b, yes, no, out[1]) != (a > UINT64_MAX - b ? yes : no)) return 18;
    if (pick_borrow64(a, b, yes, no, out[2]) != (a < b ? yes : no)) return 19;
    for (unsigned i = 0; i < 3; ++i)
        if (out[i][0] != yes || out[i][1] != no) return 20;
    return out[1][2] == a + b && out[2][2] == a - b ? 0 : 21;
}

static float single(uint32_t n) { float f; memcpy(&f, &n, 4); return f; }
static double real64(uint64_t n) { double d; memcpy(&d, &n, 8); return d; }
static uint32_t bits32(float f) { uint32_t n; memcpy(&n, &f, 4); return n; }
static uint64_t bits64(double d) { uint64_t n; memcpy(&n, &d, 8); return n; }

int main(void) {
    const uint64_t patterns[] = {
        0, 1, UINT64_MAX, UINT64_C(0x8000000000000000), INT64_MAX,
        UINT64_C(0x7ff800000000002a), UINT64_C(0xfff0000000000042),
        UINT64_C(0x80000000), UINT64_C(0x7fc00042), UINT64_C(0xff800005), INT32_MAX, UINT32_MAX
    };
    const uint32_t conditions[] = {0, 1, 2, 0x80000000u, UINT32_MAX};
    const unsigned count = sizeof(patterns) / sizeof(patterns[0]);
    uint64_t words[43], sum = 0;
    for (unsigned i = 0; i < 40; ++i) {
        words[i] = patterns[i % count] + i;
        sum += words[i];
    }
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < count; ++j) {
            uint64_t a = patterns[i], b = patterns[j];
            int status = live32(a, b);
            if (status) return status;
            status = live64(a, b);
            if (status) return status;
            int64_t x = (int64_t)a, y = (int64_t)b;
            if (min_signed(x, y) != (x < y ? x : y)) return 1;
            if (pick_branch(a, b) != (a < b ? a : ~b)) return 2;
            double da = real64(a), db = real64(b);
            if (bits64(pick_ordered(da, db)) != (da == da && db == db ? a : b)) return 3;
            for (unsigned k = 0; k < 5; ++k) {
                uint32_t c = conditions[k];
                uint64_t chosen = c ? a : b;
                if (pick_u32(c, a, b) != (uint32_t)chosen) return 4;
                if (pick_u64(c, a, b) != chosen) return 5;
                if (pick_bool(c, a & 1, b & 1) != (chosen & 1)) return 6;
                if (bits32(pick_f32(c, single(a), single(b))) != (uint32_t)chosen) return 7;
                if (bits64(pick_f64(c, da, db)) != chosen) return 8;
                uint64_t lo[2] = {a, ~b}, hi[2] = {b, ~a}, out[2];
                if (pick_wide(out, c, lo, hi) != out || memcmp(out, c ? lo : hi, 16)) return 9;
                words[40] = UINT64_C(0xfedcba9800000000) | c;
                words[41] = a;
                words[42] = b;
                if (pick_pressure(words) != sum + chosen) return 10;
                if (pick_fp_pressure(words) != sum * 2 + chosen) return 11;
            }
        }
    }
    return 0;
}
