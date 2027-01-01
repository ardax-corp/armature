// Source model for the graph emitted by testing/emit_reductions.coil.
typedef unsigned int u32;
typedef unsigned long long u64;

static u32 reference(u32 sum, u64 count, const u32 *p) {
    while (count != 0) {
        u32 value = *p;
        sum += value;
        ++p;
        --count;
    }
    return sum;
}

extern u32 tracked_sum(u32, u64, const u32 *);

int main(void) {
    static const u32 input[] = {1, 7, 40, 3, 21, 5, 11, 31, 4, 8, 9, 13, 14, 2, 0, 6, 12};
    for (u64 n = 0; n <= sizeof(input) / sizeof(*input); ++n) {
        if (tracked_sum(13, n, input) != reference(13, n, input)) return 1;
    }
    return 0;
}
