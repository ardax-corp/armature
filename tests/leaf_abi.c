// Cross-check the private raw-code ABI independently of Coil's entry wrappers.
#include <stdint.h>

typedef int64_t I;
typedef struct { I first, second; } Pair;
extern Pair abi_checked(I, I, double, I *);
extern Pair abi_plain(int32_t, double);
extern int32_t abi_bool(I, I, I, I, I, I, I, I, int32_t);
extern double abi_float(double, double);

#ifdef CHECK_GROUP
extern I group_mix(I, I);
extern int32_t group_test(I, I, I, I, I, I, I, I, int32_t);
extern double group_delta(double, double);
extern double group_run(I, I, int32_t, double, double);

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
#endif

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
#ifdef CHECK_GROUP
    return check_group();
#else
    return 0;
#endif
}
