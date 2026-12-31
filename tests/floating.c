typedef __UINT64_TYPE__ uint64_t;
typedef __UINT32_TYPE__ uint32_t;

struct sample {
    short increment;
    double value;
    _Bool active;
};

struct batch {
    uint32_t tag;
    struct sample samples[3];
};

extern double adjust_sample(struct batch *);
extern double bounded_delta(double, double, uint64_t);
extern double rotate_arrays(uint64_t *, float *, uint64_t);
extern float sum32(const float *, float *);
extern double sum64(const double *, double *);
extern double mixed(uint64_t, double, float, double, float, double, float, double,
                    float, float, float *, double, uint64_t, uint64_t, uint64_t,
                    uint64_t, uint64_t, uint64_t, double *, double);
extern float ratio(float, float);
extern double delta(double, double);
extern float payload(float *);
extern double promote(float);
extern float demote(double);
extern uint64_t clamp_doubles(const double *, uint64_t *, uint64_t *);
extern float unsigned_singles(const uint64_t *, float *);
extern double root_and_signs(double, double *);
extern double flip_signs(double *);
extern double rounded_sum(const double *);
extern uint64_t count_below(const double *, double, uint64_t, unsigned char *);

_Bool flag_probe(_Bool a, _Bool b) {
    return a != b;
}

_Bool flag_mixed(_Bool a, _Bool b, double value) {
    return value == 3.5 && a == b;
}

extern _Bool invoke_flags(_Bool, uint64_t, uint64_t, uint64_t, uint64_t,
                          uint64_t, uint64_t, uint64_t, _Bool, __typeof__(&flag_probe));
extern uint32_t flag_words(uint64_t, uint32_t, _Bool, uint32_t *);
extern uint32_t flag_pressure(const uint64_t *, uint64_t, unsigned char *);
extern uint32_t mixed_flags(_Bool, uint64_t, uint64_t, uint64_t, uint64_t,
                            uint64_t, uint64_t, uint64_t, _Bool, double);

static float probe(float a, double b, float c, double d, float e, double f,
                   float g, double h, float i, double j, uint64_t k,
                   uint64_t *state, uint64_t l, uint64_t m, uint64_t n,
                   uint64_t o, uint64_t p, uint64_t q, uint64_t r, float s) {
    if (a != 2.5f || b != 6.25 || c != a || d != b || e != a || f != b ||
        g != a || h != b || i != a || j != b || k != 13 || l != k || m != k ||
        n != k || o != k || p != k || q != k || r != k || s != a) return -1;
    *state = 1;
    return a + 1.0f;
}

uint64_t record_value(uint64_t *state, double x, float y, uint64_t seed) {
    if (x != 6.25 || y != 2.5f || seed != 13) return 0;
    *state += seed;
    return *state;
}

extern double invoke_mixed(__typeof__(&probe), uint64_t *, double, float, uint64_t);
extern double reverse_delta(double, double);

float fraction_value(float a, uint64_t b, float c, uint64_t d, float e) {
    return a == 32 && b == 32 && c == 32 && d == 32 && e == 31 ? 0.5f : -1;
}

uint64_t whole_value(float a, uint64_t b, float c, uint64_t d, float e) {
    return a == 32 && b == 32 && c == 32 && d == 32 && e == 31 ? 5 : 0;
}

extern double call_pressure(const uint64_t *);

static uint32_t bits32(float f) {
    union { float f; uint32_t u; } v = { .f = f };
    return v.u;
}

static uint64_t bits64(double d) {
    union { double d; uint64_t u; } v = { .d = d };
    return v.u;
}

// A freestanding C entry point for all three targets. Return the line of
// the first failure so ABI or instruction regressions are easy to locate.
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
int run_flag_words(void) {
    const uint64_t words[] = {0, 2, 256, 1ULL << 31, 1ULL << 32, 1ULL << 63, ~0ULL};
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
        uint64_t x = words[i];
        uint32_t y = (uint32_t)x;
        uint32_t bits[5];
        CHECK(flag_words(x, y, i & 1, bits) == (i & 1));
        CHECK(bits[0] == x >> 63 && bits[1] == y >> 31 && bits[2] == (i & 1));
        CHECK(bits[3] == (x != 0) && bits[4] == (y != 0));
    }
    uint64_t inputs[32];
    unsigned char flags[32];
    const uint64_t high = 1ULL << 63;
    for (unsigned i = 0; i < 32; ++i) inputs[i] = high + ((i * 11) % 32);
    for (unsigned n = 0; n <= 32; n += 8) {
        uint64_t pivot = high + n;
        CHECK(flag_pressure(inputs, pivot, flags) == ((inputs[0] < pivot) != (inputs[31] < pivot)));
        for (unsigned i = 0; i < 32; ++i) CHECK(flags[i] == (inputs[i] < pivot));
    }
    return 0;
}

int run_floating(void) {
    struct batch batch;
    batch.tag = 123;
    batch.samples[1].value = 18.5;
    batch.samples[2].increment = -7;
    batch.samples[2].value = 4.25;
    batch.samples[2].active = 1;
    CHECK(adjust_sample(&batch) == -2.75);
    CHECK(batch.samples[2].value == -2.75 && batch.samples[2].increment == -7);
    CHECK(batch.tag == 123 && batch.samples[1].value == 18.5 && batch.samples[2].active);
    for (unsigned i = 0; i < 4; ++i) {
        _Bool x = i & 1, y = i >> 1;
        CHECK(invoke_flags(x, 1, 2, 3, 4, 5, 6, 7, y, flag_probe) == (x != y));
        CHECK(mixed_flags(x, 1, 2, 3, 4, 5, 6, 7, y, 3.5) == (x == y));
    }
    float a[32], out[3] = {1, 2, 3};
    double b[32], wide[3] = {4, 5, 6};
    for (int i = 0; i < 32; ++i) {
        a[i] = i + 0.25f;
        b[i] = i - 0.125;
    }
    CHECK(sum32(a, &out[1]) == 504.0f);
    CHECK(out[0] == 1 && out[1] == 504.0f && out[2] == 3);
    CHECK(sum64(b, wide) == 492.0);
    CHECK(wide[0] == 492.0 && wide[1] == 5 && wide[2] == 6);
    CHECK(mixed(3, 5.5, 1.25f, 4, 5, 6, 7, 8, 9, 7.5f, out, -4.5,
                12, 13, 14, 15, 16, 17, wide, 8.25) == -8.25);
    CHECK(out[0] == 6.25f && wide[1] == -8.25 && wide[2] == 6);
    CHECK(bits32(payload(&out[1])) == 0x7fc12345);
    CHECK(bits32(out[0]) == 0x7fc12345 && out[1] == 504.0f);
    CHECK(bits32(ratio(-0.0f, 2.0f)) == 0x80000000);
    CHECK(bits32(ratio(1.0f, -0.0f)) == 0xff800000);
    CHECK((bits32(ratio(0.0f, 0.0f)) & 0x7fffffff) > 0x7f800000);
    CHECK(bits32(ratio(1.0f, 3.0f)) == 0x3eaaaaab);
    CHECK(bits32(ratio(0x1p-126f, 2.0f)) == 0x00400000);
    CHECK(bits64(delta(-0.0, 0.0)) == 0x8000000000000000ULL);
    CHECK(bits64(delta(0x1p-1022, 0x1p-1023)) == 0x8000000000000ULL);
    CHECK(bits64(promote(-0.0f)) == 0x8000000000000000ULL);
    CHECK(promote(0x1p-149f) == 0x1p-149);
    CHECK(bits32(demote(-0.0)) == 0x80000000);
    CHECK(bits32(demote(0x1p-150)) == 0);
    CHECK(bits32(demote(0x1.000001p0)) == 0x3f800000);
    CHECK(bits32(demote(0x1.000003p0)) == 0x3f800002);
    CHECK(bits32(demote(0x1p128)) == 0x7f800000);
    CHECK((bits32(demote(__builtin_nan(""))) & 0x7fffffff) > 0x7f800000);
    b[31] += 0x1p-22;
    CHECK(rounded_sum(b) == 492.0);
    unsigned char flags[32];
    b[3] = __builtin_nan("");
    b[21] = -__builtin_inf();
    b[31] = 15.0;
    CHECK(count_below(b, 15.0, 100, flags) == 116);
    for (int i = 0; i < 32; ++i) {
        CHECK(flags[i] == (b[i] < 15.0));
    }
    CHECK(count_below(b, __builtin_nan(""), 47, flags) == 47);
    for (int i = 0; i < 32; ++i) {
        CHECK(flags[i] == 0);
    }
    union { uint64_t u; double d; } payload64 = { .u = 0x7ff0000000001234ULL };
    b[0] = 0.0;
    b[31] = payload64.d;
    uint64_t before[32];
    for (int i = 0; i < 32; ++i) before[i] = bits64(b[i]);
    CHECK(bits64(flip_signs(b)) == 0x8000000000000000ULL);
    for (int i = 0; i < 32; ++i) {
        CHECK(bits64(b[i]) == (before[i] ^ 0x8000000000000000ULL));
    }
    for (int i = 0; i < 32; ++i) {
        before[i] = (1ULL << 63) + (1ULL << 39) + (i & 1);
    }
    CHECK(bits32(unsigned_singles(before, a)) == 0x5f000001);
    for (int i = 0; i < 32; ++i) {
        CHECK(bits32(a[i]) == 0x5f000000u + (i & 1));
    }
    const double values[] = {0x1.8p63, 0x1p64, -0x1p64, -3.75, 4.5,
                             __builtin_inf(), -__builtin_inf(), __builtin_nan("")};
    const uint64_t high = 1ULL << 63, max = high - 1;
    const uint64_t natural[] = {3ULL << 62, ~0ULL, 0, 0, 4, ~0ULL, 0, 0};
    const uint64_t signed_bits[] = {max, max, high, -3ULL, 4, max, high, 0};
    uint64_t result[32];
    for (int i = 0; i < 32; ++i) b[i] = values[i % 8];
    CHECK(clamp_doubles(b, before, result) == 0);
    for (int i = 0; i < 32; ++i) {
        CHECK(before[i] == natural[i % 8]);
        CHECK(result[i] == signed_bits[i % 8]);
    }
    CHECK(root_and_signs(2.25, wide) == 1.5);
    CHECK(wide[0] == -2.25 && wide[1] == 2.25);
    CHECK(bits64(root_and_signs(-0.0, wide)) == high);
    CHECK(bits64(wide[0]) == 0 && bits64(wide[1]) == 0);
    CHECK((bits64(root_and_signs(-1.0, wide)) & max) > 0x7ff0000000000000ULL);
    CHECK(wide[0] == 1.0 && wide[1] == 1.0);
    root_and_signs(payload64.d, wide);
    CHECK(bits64(wide[0]) == (payload64.u ^ high) && bits64(wide[1]) == payload64.u);
    uint64_t state = 0;
    CHECK(invoke_mixed(probe, &state, 6.25, 2.5f, 13) == 36.75);
    CHECK(state == 27);
    CHECK(reverse_delta(9.5, 3.25) == -6.25);
    for (int i = 0; i < 32; ++i) before[i] = i + 1;
    CHECK(call_pressure(before) == 1061.5);
    CHECK(bounded_delta(10.5, 2.0, 0) == 10.5);
    CHECK(bounded_delta(10.5, 2.0, 3) == 4.5);
    CHECK(bounded_delta(10.5, 2.0, 12) == 0.5);
    CHECK(bounded_delta(10.5, __builtin_nan(""), 4) == 10.5);
    CHECK(bits64(bounded_delta(-0.0, 0.0, 4)) == high);
    for (int i = 0; i < 32; ++i) {
        before[i] = high + i;
        a[i] = i + 0.25f;
    }
    CHECK(rotate_arrays(before, a, 3) == 2.25);
    for (int i = 0; i < 32; ++i) {
        CHECK(before[i] == high + ((i + 3) % 32));
        CHECK(a[i] == ((i + 3) % 32) + 0.25f);
    }
    return 0;
}
#ifdef NATIVE_TEST
int main(void) {
    int status = run_floating();
    return status ? status : run_flag_words();
}
#endif
