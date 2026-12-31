// No C runtime is needed by the Linux cross harness.
#include <stdint.h>

typedef int64_t I;
typedef struct { I value_or_site, reason; } Status;
typedef Status Binary(I, I);
typedef Status Ternary(I, I, I);
extern Binary status_add, status_sub, status_mul, status_div, status_rem;
extern Binary status_left, status_right, status_power, status_index, status_unused, status_i128;
extern Ternary status_chain, status_mixed, status_relay, status_repeat;
extern Binary status_forward, status_discard;
extern Status status_i32(int32_t, int32_t);

static int reports;
I status_report(I reason, I site) {
    ++reports;
    return reason ^ site;
}

#define CHECK(call, value, code) do { \
    Status result = (call); \
    if (result.value_or_site != (value) || result.reason != (code)) return __LINE__; \
} while (0)

int main(void) {
    CHECK(status_add(INT64_MAX, 1), INT64_MAX, 1);
    CHECK(status_add(INT64_MAX, 0), INT64_MAX, 0);
    CHECK(status_add(INT64_MIN, -1), INT64_MAX, 1);
    CHECK(status_sub(INT64_MIN, 1), INT64_MIN, 1);
    CHECK(status_sub(INT64_MIN, 0), INT64_MIN, 0);
    CHECK(status_sub(INT64_MAX, -1), INT64_MIN, 1);
    CHECK(status_mul(INT64_MIN, -1), 0, 1);
    CHECK(status_mul(0, INT64_MIN), 0, 0);
    CHECK(status_mul(3037000500LL, 3037000500LL), 0, 1);
    CHECK(status_mul(-3, 14), -42, 0);

    CHECK(status_div(INT64_MIN, -1), -1, 1);
    CHECK(status_div(INT64_MIN, 0), -1, 2);
    CHECK(status_div(-1, 1), -1, 0);
    CHECK(status_div(-17, 5), -3, 0);
    CHECK(status_rem(INT64_MIN, -1), 0, 0);
    CHECK(status_rem(-17, 5), -2, 0);
    CHECK(status_rem(0, 0), 0x100000001LL, 2);

    CHECK(status_left(3, 63), INT64_MIN, 0);
    CHECK(status_left(3, 64), 106, 4);
    CHECK(status_left(0, -1), 106, 4);
    CHECK(status_right(INT64_MIN, 63), -1, 0);
    CHECK(status_right(42, 0), 42, 0);
    CHECK(status_right(42, INT64_MIN), 107, 4);
    CHECK(status_right(42, 64), 107, 4);

    CHECK(status_power(0, 0), 1, 0);
    CHECK(status_power(-2, 63), INT64_MIN, 0);
    CHECK(status_power(-1, -1), 108, 3);
    CHECK(status_power(2, 63), 108, 1);
    CHECK(status_power(INT64_MAX, 2), 108, 1);
    CHECK(status_index(-1, 8), 109, 5);
    CHECK(status_index(8, 8), 109, 5);
    CHECK(status_index(0, 0), 109, 5);
    CHECK(status_index(7, 8), 7, 0);
    CHECK(status_index(INT64_MIN, -1), INT64_MIN, 0);

    CHECK(status_chain(INT64_MAX, 1, 2), 201, 1);
    CHECK(status_chain(INT64_MAX, 0, 2), 202, 1);
    CHECK(status_chain(1, 0, 2), 203, 2);
    CHECK(status_chain(-INT64_MAX, -1, 1), 203, 1);
    CHECK(status_chain(6, 2, 4), 16, 0);
    CHECK(status_mixed(0, INT64_MAX, 0), 303, 1);
    CHECK(status_mixed(6, 2, 4), 14, 0);
    CHECK(status_unused(INT64_MAX, 2), 401, 1);
    CHECK(status_unused(13, 2), 13, 0);

    CHECK(status_i32(INT32_MAX, 1), 501, 1);
    CHECK(status_i32(INT32_MIN, 1), -2147483647, 0);
    CHECK(status_i128(-1, INT64_MAX), 502, 1);
    CHECK(status_i128(-1, 41), 42, 0);
    CHECK(status_i128(0, INT64_MAX), INT64_MAX, 0);
    CHECK(status_forward(INT64_MIN, 0), INT64_MIN, 0);
    CHECK(status_forward(0, INT64_MIN), 0, INT64_MIN);
    CHECK(status_forward(INT64_MAX, -1), INT64_MAX, -1);
    CHECK(status_relay(-42, 7, 3), -18, 0);
    CHECK(status_relay(42, 0, INT64_MAX), -1, 2);
    CHECK(status_relay(INT64_MIN, -1, 0), -1, 1);
    CHECK(status_relay(INT64_MAX, 1, 2), 601, 1);
    CHECK(status_repeat(77, 3, 4), 77, 3);
    CHECK(status_repeat(77, 0, INT64_MIN), 77, INT64_MIN);
    CHECK(status_repeat(77, 0, 0), 0, 0);
    CHECK(status_discard(19, 0), 0, 0);
    CHECK(status_discard(19, 0x100000000LL), 19, 0x100000000LL);
    return reports;
}
