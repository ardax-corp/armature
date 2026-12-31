// Cross-check the private raw-code ABI independently of Coil's entry wrappers.
#include <stdint.h>

typedef int64_t I;
typedef struct { I first, second; } Pair;
extern Pair abi_checked(I, I, double, I *);
extern Pair abi_plain(int32_t, double);
extern Pair abi_wide(I, double, int32_t, double, I *);
extern Pair abi_wide_checked(I, I, int32_t, double, I, I, I, I, I, double, I *);
extern const I abi_wide_sites[2];
extern int32_t abi_bool(I, I, I, I, I, I, I, I, int32_t);
extern double abi_float(double, double);

extern I group_mix(I, I);
extern int32_t group_test(I, I, I, I, I, I, I, I, int32_t);
extern double group_delta(double, double);
extern double group_run(I, I, int32_t, double, double);
extern Pair result_run(I, I, double, double, int32_t, I *);
extern Pair checked_scale(I, I, I, double, int32_t, I *);
extern Pair checked_run(I, I, I, I, double, int32_t, I *);
extern Pair checked_plain(int32_t, double, I *);
extern Pair checked_leaf(I, I, double, int32_t, I *);
extern const I checked_destinations[3];
extern Pair checked_loop(I, I, I, double, int32_t, I *);

static int check_loop_group(void) {
    I slots[] = { 401, 402, 403, 404 };
    // The same leaf as in the acyclic group now occupies selection index 1.
    const I add = (INT64_C(1) << 32) | checked_destinations[0];
    Pair p = checked_loop(4, INT64_MAX - 3, 1, -0.0, 0, slots + 1);
    if (p.second != 1 || p.first != add) return 52;
    for (int j = 0; j < 4; ++j)
        if (slots[j] != 401 + j) return 53;

    // The same prefix succeeds if the loop ends before the fourth addition.
    p = checked_loop(3, INT64_MAX - 3, 1, -0.0, 0, slots + 1);
    if (p.second || p.first != INT64_MAX || slots[1] || slots[2] != 1) return 54;
    p = checked_loop(0, INT64_MIN, -1, -0.0, 1, slots + 1);
    if (p.second || p.first != INT64_MIN || slots[1] != INT64_MIN || slots[2] != 1) return 55;
    p = checked_loop(1024, 99, -7, -0.0, 0, slots + 1);
    if (p.second || p.first != 99 - 7 * 1024 || slots[1] != INT64_MIN || slots[2]) return 56;
    if (slots[0] != 401 || slots[3] != 404) return 57;
    return 0;
}

static int check_checked_group(void) {
    const union { I bits; double value; } nan = { .bits = INT64_C(0x7ff8000000000042) };
    // Selection order is scale, run, plain, leaf. Site low bits are MIR IDs.
    const I add = (INT64_C(3) << 32) | checked_destinations[0];
    const I mul = checked_destinations[1];
    const I div = (INT64_C(1) << 32) | checked_destinations[2];
    const struct { I x, y, factor, divisor, site, reason; } failures[] = {
        { INT64_MAX, 1, 2, 0, add, 1 }, // first failure wins across both callers
        { INT64_MIN, -1, 1, 2, add, 1 },
        { INT64_MAX, 0, 2, 0, mul, 1 },
        { 1, 2, -5, 0, div, 2 },
        { INT64_MIN, 0, 1, -1, div, 1 },
    };
    I slots[] = { 301, 302, 303, 304 };
    for (unsigned i = 0; i < sizeof failures / sizeof failures[0]; ++i) {
        Pair p = checked_run(failures[i].x, failures[i].y, failures[i].factor,
                             failures[i].divisor, nan.value, 1, slots + 1);
        if (p.first != failures[i].site || p.second != failures[i].reason) return 40 + i;
        for (int j = 0; j < 4; ++j)
            if (slots[j] != 301 + j) return 45;
    }
    // Even the nontrapping pair uses the checked ABI within this group.
    Pair p = checked_plain(0, -0.0, slots + 1);
    if (p.first != 1 || p.second || slots[1] != INT64_MIN || slots[2] != 303) return 46;
    p = checked_leaf(-9, 2, nan.value, 1, slots + 1);
    if (p.first != -7 || p.second || slots[1] != nan.bits || slots[2] != 0) return 47;
    p = checked_scale(-9, 2, 6, -0.0, 0, slots + 1);
    if (p.first != INT64_MIN || p.second || slots[1] != 1 || slots[2] != -42) return 48;
    p = checked_run(-9, 2, 6, 4, nan.value, 1, slots + 1);
    if (p.first != 1 || p.second || slots[1] != nan.bits || slots[2] != -10) return 49;
    p = checked_run(9, 2, 6, 3, -0.0, 0, slots + 1);
    if (p.first || p.second || slots[1] != INT64_MIN || slots[2] != 22) return 50;
    if (slots[0] != 301 || slots[3] != 304) return 51;
    return 0;
}

static int check_result_group(void) {
    const union { I bits; double value; } nan = { .bits = INT64_C(0x7ff8000000000042) };
    const I a = INT64_MIN + 17, b = INT64_MAX;
    const I key_a = a ^ 63, key_b = b ^ 126;
    for (int flag = 0; flag < 2; ++flag) {
        I x = flag ? nan.bits : INT64_MIN, y = flag ? INT64_MIN : nan.bits;
        // Two packets, the pair and the triple in the order returned by Coil.
        const I expected[] = {
            y, !flag, key_a, x, flag,
            x, flag, key_b, y, !flag,
            !flag, x,
            y, !flag, key_a ^ key_b,
        };
        // Two words are returned in registers. Guard the remaining 13 on both sides.
        I slots[15];
        for (int i = 0; i < 15; ++i) slots[i] = 100 + i;
        Pair result = result_run(a, b, flag ? nan.value : -0.0, flag ? -0.0 : nan.value,
                                 flag, slots + 1);
        if (result.first != expected[0] || result.second != expected[1]) return 20;
        for (int i = 2; i < 15; ++i)
            if (slots[i - 1] != expected[i]) return 20 + i;
        if (slots[0] != 100 || slots[14] != 114) return 35;
    }
    return 0;
}

static int check_wide(void) {
    const union { I bits; double value; } nan = { .bits = INT64_C(0x7ff8000000000042) };
    const I key = INT64_MIN + 17;
    I plain[] = {11, 12, 13, 14, 15};
    Pair pair = abi_wide(key, nan.value, 0, -0.0, plain + 1);
    if (pair.first != INT64_MIN || pair.second != 1 || plain[1] != key ||
        plain[2] != nan.bits || plain[3] || plain[0] != 11 || plain[4] != 15) return 14;
    pair = abi_wide(-1, -0.0, 1, nan.value, plain + 1);
    if (pair.first != nan.bits || pair.second || plain[1] != -1 ||
        plain[2] != INT64_MIN || plain[3] != 1 || plain[0] != 11 || plain[4] != 15) return 15;

    // Overflow of the second operation must not publish the already valid sum.
    I checked[] = {21, 22, 23, 24, 25, 26};
    for (int i = 0; i < 2; ++i) {
        pair = abi_wide_checked(INT64_MAX, i ? -1 : 1, 1, nan.value,
                                1, 2, 4, 8, 16, -0.0, checked + 1);
        if (pair.first != abi_wide_sites[i] || pair.second != 1) return 16;
        for (int j = 0; j < 6; ++j)
            if (checked[j] != 21 + j) return 17;
    }
    pair = abi_wide_checked(50, -8, 1, nan.value, 1, 2, 4, 8, 16, -0.0, checked + 1);
    if (pair.first != nan.bits || pair.second || checked[1] != 42 || checked[2] != 1 ||
        checked[3] != INT64_MIN || checked[4] != (58 ^ 31) ||
        checked[0] != 21 || checked[5] != 26) return 18;
    pair = abi_wide_checked(key, 0, 0, -0.0, 1, 2, 4, 8, 16, nan.value, checked + 1);
    if (pair.first != INT64_MIN || pair.second || checked[1] != key || checked[2] ||
        checked[3] != nan.bits || checked[4] != (key ^ 31) ||
        checked[0] != 21 || checked[5] != 26) return 19;
    return 0;
}

static int check_group(void) {
    const I inputs[] = { INT64_MIN, -1, 0, 62, INT64_MAX };
    if (group_delta(-5.5, 2.25) != -7.75) return 10;
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            I x = inputs[i], y = inputs[j];
            if (group_mix(x, y) != (x ^ y)) return 11;
            for (int flag = 0; flag < 2; ++flag) {
                // The callee XORs the mixed key with y and five constants.
                int take = flag ? (x ^ 62) < y : (x ^ 62) >= y;
                if ((group_test(x ^ y, y, 2, 4, 8, 16, 32, y, flag) & 1) != take)
                    return 12;
                double a = 1.25 + i, b = -0.5 - j;
                double expected = take ? (a - b) + a : (a - b) - b;
                if (group_run(x, y, flag, a, b) != expected) return 13;
            }
        }
    }
    return 0;
}

int main(void) {
    const union { I bits; double value; } payload = { .bits = INT64_C(0x7ff8000000000042) };
    Pair plain = abi_plain(1, payload.value);
    if (plain.first != 1 || plain.second != payload.bits) return 1;
    plain = abi_plain(0, -0.0);
    if (plain.first != 0 || plain.second != INT64_MIN) return 2;

    I slot = 41;
    Pair result = abi_checked(INT64_MAX, 1, 3.5, &slot);
    if (result.first != EXPECTED_SITE || result.second != 1 || slot != 41) return 3;
    result = abi_checked(INT64_MIN, INT64_MAX, payload.value, &slot);
    if (result.first != -1 || result.second || slot != payload.bits) return 4;
    result = abi_checked(INT64_MIN, -1, 0.0, &slot);
    if (result.first != EXPECTED_SITE || result.second != 1 || slot != payload.bits) return 5;
    result = abi_checked(50, -8, -0.0, &slot);
    if (result.first != 42 || result.second || slot != INT64_MIN) return 6;

    if (!(abi_bool(1, 2, 3, 4, 5, 6, 7, 8, 0) & 1)) return 7;
    if (abi_bool(1, 2, 3, 4, 5, 6, 7, 8, 1) & 1) return 8;
    if (abi_float(1.25, 7.75) != -6.5) return 9;
    int wide = check_wide();
    if (wide) return wide;
    int group = check_group();
    if (group) return group;
    int results = check_result_group();
    if (results) return results;
    int checked = check_checked_group();
    if (checked) return checked;
    return check_loop_group();
}
