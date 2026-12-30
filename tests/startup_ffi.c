// The linked functions replace the archive's library handles.
typedef long long word;

extern void demo_init(void);
extern word distance(word);
extern double interval(double);

static int reads, ints, floats;

word ticks(void) {
    return ++reads == 1 ? 500 : 250000500;
}

word distance_abs(word x) {
    ++ints;
    return x < 0 ? -x : x;
}

double interval_abs(double x) {
    ++floats;
    return x < 0 ? -x : x;
}

int main(void) {
    if (reads || ints || floats) return 1;
    demo_init();
    if (reads != 2 || ints || floats) return 2;
    if (distance(12) != 488 || distance(520) != 20) return 3;
    if (interval(-1.0) != 1.25 || interval(0.75) != 0.5) return 4;
    return reads != 2 || ints != 2 || floats != 2;
}
