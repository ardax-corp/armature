#include <inttypes.h>
#include <stdio.h>

extern int64_t choose(int64_t, int64_t);
extern int64_t split_words(int64_t, int64_t);
extern int64_t unpack(int64_t, int64_t);
extern int64_t series(int64_t, int64_t);
extern int64_t divide(int64_t, int64_t);
extern int64_t modulo(int64_t, int64_t);
extern int64_t left_shift(int64_t, int64_t);
extern int64_t product(int64_t, int64_t);
extern int64_t power(int64_t, int64_t);
extern int64_t sum(int64_t, int64_t);
extern int64_t negate(int64_t);
extern int64_t right_shift(int64_t, int64_t);
extern int64_t difference(int64_t, int64_t);

extern double blend_steps(double, double, int64_t);
extern int64_t guarded_scale(double, int64_t);
extern int64_t encode_single(double);
extern double decode_single(int64_t);
extern double single_mix(double, double);
extern double ratio_or(double, double);

extern uint32_t flag_check(uint32_t, int64_t, int64_t);
extern uint32_t flag_flip(uint32_t, uint32_t);
extern uint32_t flag_loop(uint32_t, int64_t);
extern uint32_t flag_test(uint32_t, uint32_t);
extern uint32_t flag_cmp(int64_t, int64_t);

extern int64_t pick_int(uint32_t, int64_t, int64_t);
extern uint32_t pick_bool(uint32_t, uint32_t, uint32_t);
extern double pick_float(double, double);

static void print_flag(uint32_t value) {
    puts(value > 1 ? "invalid" : value ? "true" : "false");
}

int main(void) {
    for (int64_t a = -5; a <= 5; ++a) {
        for (int64_t b = -2; b <= 8; ++b) {
            printf("%" PRId64 "\n", choose(a, b));
            printf("%" PRId64 "\n", series(a, b));
            printf("%" PRId64 "\n", unpack(a, b));
            printf("%" PRId64 "\n", split_words(a, b));
            printf("%" PRId64 "\n", divide(a, b + 3));
            printf("%" PRId64 "\n", modulo(a, b + 3));
            printf("%" PRId64 "\n", left_shift(a, b + 2));
            printf("%" PRId64 "\n", product(a, b));
            printf("%" PRId64 "\n", power(a, b + 2));
            printf("%" PRId64 "\n", sum(a, b));
            printf("%" PRId64 "\n", difference(a, b));
            printf("%" PRId64 "\n", negate(a));
            printf("%" PRId64 "\n", right_shift(a, b + 2));
        }
    }
    printf("%" PRId64 "\n", encode_single(-0.0));
    printf("%" PRId64 "\n", encode_single(decode_single(8581545984)));
    printf("%" PRId64 "\n", (int64_t)single_mix(16777216.0, 0x1p-24));
    if (single_mix(16777217.0, 1.0) != 33554432.0) return 1;
    if (single_mix(0x1p-149, -0.5) != 0x1p-149) return 2;
    for (int i = -10; i <= 10; ++i) {
        double a = i * 0.25;
        for (int n = 0; n < 8; ++n) {
            double b = n + 1;
            printf("%" PRId64 "\n", (int64_t)(blend_steps(a, b, n) * 4096.0));
            printf("%" PRId64 "\n", guarded_scale(a, n));
            printf("%" PRId64 "\n", (int64_t)(ratio_or(a, b) * 4096.0));
        }
    }
    for (int i = -8; i <= 8; ++i) {
        uint32_t a = (unsigned)i & 1, b = i < 0;
        for (int n = 0; n < 6; ++n) {
            print_flag(flag_check(a, i, n));
            print_flag(flag_flip(a, b));
            print_flag(flag_loop(a, n));
            print_flag(flag_test(a, b));
            print_flag(flag_cmp(i, n));
        }
    }
    for (int i = -8; i <= 8; ++i) {
        for (int n = 0; n < 6; ++n) {
            uint32_t c = n & 1;
            printf("%" PRId64 "\n", pick_int(c, i, n));
            print_flag(pick_bool(c, i < 0, n < 3));
            printf("%" PRId64 "\n", (int64_t)pick_float(i, n));
        }
    }
    return 0;
}
