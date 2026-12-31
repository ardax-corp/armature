typedef unsigned long long u64;
typedef u64 sample(u64 *, u64, u64);
extern sample original_i32, original_i64, original_i128, original_other;
extern sample compact_i32, compact_i64, compact_i128, compact_other;

static unsigned calls;

u64 observe(u64 *slot, u64 mask) {
    ++calls;
    u64 before = *slot;
    *slot += 5;
    return before ^ mask;
}

static int check(u64 x, u64 y) {
    sample *const cases[] = {
        original_i32, compact_i32, original_i64, compact_i64,
        original_i128, compact_i128, original_other, compact_other
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        calls = 0;
        u64 slots[] = {~x, ~x};
        u64 result = cases[i](slots, x, y);
        if (i < 6) {
            u64 expected = i < 2 ? (unsigned)(x ^ y) : x ^ y;
            if (calls != 2 || result != expected || slots[0] != x + 10 ||
                slots[1] != (i < 4 ? ~x : x)) return 1 + i;
        } else if (calls || slots[0] != (x != 0) || slots[1] != y ||
                   result != (y & 0x7fffffffffffffffULL)) return 1 + i;
    }
    return 0;
}

int main(void) {
    static const u64 edges[] = {
        0, 1, ~0ULL, 0xffffffff, 0x80000000, 0x100000000ULL,
        0x8000000000000000ULL, 0x7fffffffffffffffULL,
        0x7ff0000000000000ULL, 0xfff0000000000011ULL, 0x7ff8123400000001ULL
    };
    unsigned count = sizeof(edges) / sizeof(edges[0]);
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < count; ++j) {
            int failure = check(edges[i], edges[j]);
            if (failure) return failure;
        }
    }
    u64 x = 0x123456789abcdefULL;
    for (unsigned i = 0; i < 4096; ++i) {
        u64 y = x * 6364136223846793005ULL + 1;
        int failure = check(x, y);
        if (failure) return failure;
        x = y;
    }
    return 0;
}
