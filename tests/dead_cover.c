// The input words deliberately have nonzero bits outside the stored fields.
typedef unsigned long long u64;
typedef u64 cover(u64, unsigned, u64);
extern cover original_cover, optimized_cover;
extern cover original_collective, optimized_collective;
extern u64 copy_record(u64, u64, u64);
static u64 first, third;
static unsigned second, calls, failed;

u64 inspect_cover(const unsigned char *p, u64 tag, unsigned half, u64 again,
                  u64 high, u64 word) {
    ++calls;
    unsigned stored = p[0] | ((unsigned)p[1] << 8);
    if (stored != (second & 65535) || tag != first || half != second ||
        again != first || high != ((second >> 8) & 255) || word != third)
        failed = 1;
    return tag ^ word;
}

int main(void) {
    for (unsigned i = 0; i < 65536; ++i) {
        first = 0xacef312874510000ULL | i;
        second = 0xf1230000U | (i ^ 0x5ab7U);
        third = 0x76543210fedcba98ULL + i * 0x0101010101010101ULL;
        u64 expected = ((first ^ third) & ~0xff00ULL) | ((second & 255) << 8);
        u64 high = ((u64)i << 48) | second;
        u64 mask = 0xff00000000000000ULL;
        u64 copied = (high & ~mask) | (third & mask);
        if (copy_record(first, high, third) != (first ^ copied)) return 5;
        calls = 0;
        if (original_cover(first, second, third) != expected || failed || calls != 1) return 1;
        if (optimized_cover(first, second, third) != expected || failed || calls != 2) return 2;
        u64 packed = ((u64)second << 32) | ((third & 65535) << 16) |
                     ((third & 255) << 8) | (second & 255);
        if (original_collective(first, second, third) != (packed ^ first)) return 3;
        if (optimized_collective(first, second, third) != (packed ^ first)) return 4;
    }
    return 0;
}
