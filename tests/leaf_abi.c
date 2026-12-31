// Cross-check the private raw-code ABI independently of Coil's entry wrappers.
#include <stdint.h>

typedef int64_t I;
typedef struct { I first, second; } Pair;
extern Pair abi_checked(I, I, double, I *);
extern Pair abi_plain(int32_t, double);
extern int32_t abi_bool(I, I, I, I, I, I, I, I, int32_t);
extern double abi_float(double, double);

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
    return 0;
}
