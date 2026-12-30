// No headers or runtime needed. Make each intermediate rounding observable.
struct pair { int scale; float value; };
_Static_assert(sizeof(struct pair) == 8 && __builtin_offsetof(struct pair, value) == 4,
               "expected an I32 then an F32");

typedef float reduction(struct pair *, int, float);
extern reduction stack_single, ssa_single, stack_wide, ssa_wide;

extern float stack_carried(int, float, float);
extern float ssa_carried(int, float, float);

typedef float fields(float, const struct pair *, float);
extern fields read_pairs1, stack_call1, ssa_call1, read_pairs8, stack_call8, ssa_call8;

static unsigned calls;
float reset_pairs(struct pair *p, float seed) {
    ++calls;
    for (int i = 0; i < 24; ++i) {
        p[i].scale = 0;
        p[i].value = 0;
    }
    return seed + 0.25f;
}

static float reference(const struct pair *p, int reverse, float seed, int wide) {
    volatile float single = seed + 0.25f;
    volatile double sum = single;
    for (int i = 0; i < 24; ++i) {
        struct pair x = p[reverse ? 23 - i : i];
        volatile float product = x.scale * x.value;
        volatile double exact = (double)x.scale * x.value;
        single += product;
        sum += exact;
    }
    return wide ? (float)sum : single;
}

int main(void) {
    reduction *variants[] = {stack_single, ssa_single, stack_wide, ssa_wide};
    unsigned distinguished = 0;
    for (int k = 0; k < 32; ++k) {
        for (int reverse = 0; reverse < 2; ++reverse) {
            float seed = k - 0.25f;
            for (int mode = 0; mode < 4; ++mode) {
                struct pair p[24];
                for (int i = 0; i < 24; ++i) {
                    p[i].scale = ((i + k) % 7) - 3;
                    p[i].value = (i - 13) * 0.125f;
                }
                p[0].scale = p[1].scale = p[2].scale = 1;
                p[0].value = 16777216.0f;
                p[1].value = 1.0f;
                p[2].value = -16777216.0f;
                float narrow = reference(p, reverse, seed, 0);
                float wide = reference(p, reverse, seed, 1);
                distinguished += narrow != wide;
                float actual = variants[mode](p, reverse, seed);
                if (actual != (mode < 2 ? narrow : wide)) return 1 + mode + 4 * reverse;
                if (p[0].value || p[23].scale) return 9;
            }
        }
    }
    for (int n = 0; n < 128; ++n) {
        float seed = n % 2 ? 16777216.0f : -0.5f;
        float delta = n % 3 ? 0.1f : -1.25f;
        volatile float expected = seed;
        for (int i = n; i > 0; --i) {
            volatile float term = i * delta;
            expected += term;
        }
        if (stack_carried(n, seed, delta) != expected) return 11;
        if (ssa_carried(n, seed, delta) != expected) return 12;
    }
    for (int n = 0; n < 128; ++n) {
        struct pair p[8];
        float start = n - 45.0f, end = n * -0.75f;
        volatile float expected = start;
        for (int i = 0; i < 8; ++i) {
            p[i].scale = n * i - 21;
            p[i].value = (i - 3) * 0.1f;
            volatile float term = p[i].scale * p[i].value;
            expected += term;
            volatile float result = expected + end;
            if (i == 0 && (read_pairs1(start, p, end) != result ||
                           stack_call1(start, p, end) != result ||
                           ssa_call1(start, p, end) != result)) return 13;
            if (i == 7 && (read_pairs8(start, p, end) != result ||
                           stack_call8(start, p, end) != result ||
                           ssa_call8(start, p, end) != result)) return 14;
        }
    }
    return calls == 256 && distinguished ? 0 : 10;
}
