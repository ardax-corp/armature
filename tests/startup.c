// The embedding program chooses when to run the archive startup sequence.
extern void demo_init(void);
extern long started_at(void);
extern double elapsed_seconds(void);
extern long swap_bias(long);
extern double swap_origin(double);

static long calls;

long test_clock(void) {
    ++calls;
    return calls == 1 ? 500 : 250000500;
}

int main(void) {
    if (calls != 0) return 1;
    demo_init();
    if (calls != 2 || started_at() != 500) return 2;
    if (elapsed_seconds() != 0.25) return 3;
    if (swap_bias(9) != -17 || swap_bias(12) != 9) return 4;
    if (!__builtin_signbit(swap_origin(7.5)) || swap_origin(1.0) != 7.5) return 5;
    return calls == 2 ? 0 : 6;
}
