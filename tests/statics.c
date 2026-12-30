#include <stdint.h>
#include <string.h>

#ifdef SNAPSHOT
extern int64_t demo_0;
extern double demo_1;
extern uint64_t demo_2;
#define shared_counter demo_0
#define shared_scale demo_1
#define shared_enabled demo_2
#else
int64_t shared_counter = 7;
double shared_scale = 1.25;
uint64_t shared_enabled = 1;
#endif

extern int64_t bump(int64_t), reset_to(int64_t), magnitude(void);
extern double set_scale(double);
extern _Bool toggle(void);

static uint64_t bits(double x) {
    uint64_t word;
    memcpy(&word, &x, sizeof word);
    return word;
}

int main(void) {
    if (bump(3) != 10 || shared_counter != 10) return 1;
    if (reset_to(-42) != -42 || shared_counter != -42 || magnitude() != 42) return 2;
    shared_counter = INT64_MIN;
    if (bump(1) != INT64_MIN + 1 || shared_counter != INT64_MIN + 1) return 3;

    uint64_t payload = UINT64_C(0x7ff8000000000123);
    double nan;
    memcpy(&nan, &payload, sizeof nan);
    if (set_scale(-0.0) != 1.25 || bits(shared_scale) != bits(-0.0)) return 4;
    if (bits(set_scale(nan)) != bits(-0.0) || bits(shared_scale) != payload) return 5;
    if (bits(set_scale(2.0)) != payload || shared_scale != 2.0) return 6;

    if (toggle() || shared_enabled != 0) return 7;
    shared_enabled = 0xff02;
    if (!toggle() || shared_enabled != 1) return 8;
    shared_enabled = 0x101;
    if (toggle() || shared_enabled != 0) return 9;
    return 0;
}
