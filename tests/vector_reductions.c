// Inputs end exactly at a protected page on the Linux host. The same
// boundary cases run freestanding under the cross-target emulators.
#ifdef GUARD_PAGE
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#endif

typedef unsigned int u32;
typedef unsigned long long u64;
extern u32 sum32(u32, u64, const u32 *);
extern u64 sum64(u64, u64, const u64 *);
extern u32 product32(u32, u64, const u32 *);
extern u64 product64(u64, u64, const u64 *);
extern u32 xor32(u32, u64, const u32 *);
extern u64 xor64(u64, u64, const u64 *);
extern u32 and32(u32, u64, const u32 *);
extern u64 and64(u64, u64, const u64 *);
extern u32 or32(u32, u64, const u32 *);
extern u64 or64(u64, u64, const u64 *);
extern u64 state64(u64, u64, const u64 *);

static int exercise(u32 *end32, u64 *end64) {
    // All lengths include both exact batches and every tail size.
    u64 random = 0x98397e8134ace510ULL;
    for (unsigned n = 0; n <= 257; ++n) {
        u32 *p = end32 - n;
        u64 *q = end64 - n;
        u64 seed = random;
        u32 a = (u32)seed, b = a, intersection32 = a, union32 = a;
        u64 c = seed, d = seed, intersection64 = seed, union64 = seed;
        for (unsigned i = 0; i < n; ++i) {
            random = random * 6364136223846793005ULL + 1;
            p[i] = (u32)(random >> 32);
            q[i] = random;
            a += p[i];
            b ^= p[i];
            c += q[i];
            d ^= q[i];
            intersection32 &= p[i];
            intersection64 &= q[i];
            union32 |= p[i];
            union64 |= q[i];
        }
        if (sum32((u32)seed, n, p) != a || xor32((u32)seed, n, p) != b) return 1;
        if (sum64(seed, n, q) != c || xor64(seed, n, q) != d) return 2;
        if (state64(seed, n, q) != (d ^ (u64)end64 ^ 1)) return 3;
        if (and32((u32)seed, n, p) != intersection32 || or32((u32)seed, n, p) != union32) return 6;
        if (and64(seed, n, q) != intersection64 || or64(seed, n, q) != union64) return 7;

        // Even factors quickly reduce long products to zero modulo 2^N.
        // Keep all factors odd so every lane and tail affects the result.
        u32 mul32 = (u32)seed | 1;
        u64 mul64 = seed | 1;
        for (unsigned i = 0; i < n; ++i) {
            p[i] |= 1;
            q[i] |= 1;
            mul32 *= p[i];
            mul64 *= q[i];
        }
        if (product32((u32)seed | 1, n, p) != mul32) return 11;
        if (product64(seed | 1, n, q) != mul64) return 12;
    }
    return 0;
}

#ifdef GUARD_PAGE
static void *guard(void) {
    long page = sysconf(_SC_PAGESIZE);
    if (page < 257 * (long)sizeof(u64)) return 0;
    char *start = mmap(0, 2 * page, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (start == MAP_FAILED || mprotect(start + page, page, PROT_NONE)) return 0;
    return start + page;
}
#endif

// Random AND/OR results quickly saturate. Make each element decisive,
// including the final scalar element after the last complete batch.
static int masks(void) {
    u32 p[17];
    u64 q[17];
    const u64 seed = 0xff00ff00ff00ff00ULL;
    const u64 mask = 0xaaaabbbbccccddddULL;
    for (unsigned pivot = 0; pivot < 17; ++pivot) {
        for (unsigned i = 0; i < 17; ++i) {
            q[i] = i == pivot ? mask : ~0ULL;
            p[i] = (u32)q[i];
        }
        if (and32((u32)seed, 17, p) != (u32)(seed & mask) ||
            and64(seed, 17, q) != (seed & mask)) return 8;
        for (unsigned i = 0; i < 17; ++i) {
            q[i] = i == pivot ? mask : 0;
            p[i] = (u32)q[i];
        }
        if (or32((u32)seed, 17, p) != (u32)(seed | mask) ||
            or64(seed, 17, q) != (seed | mask)) return 9;
    }
    return 0;
}

int main(void) {
    int result = masks();
    if (result) return result;
    u32 factors32[9] = {1, 1, 1, 1, 1, 1, 1, 2, 3};
    u64 factors64[5] = {1, 1, 1, 2, 3};
    if (product32(~0u, 9, factors32) != 0u - 6 ||
        product64(~0ULL, 5, factors64) != 0ULL - 6) return 14;
    factors32[2] = 0;
    factors64[1] = 0;
    if (product32(1, 9, factors32) || product64(1, 5, factors64)) return 15;
    if (product32(37, 0, 0) != 37 || product64(42, 0, 0) != 42) return 13;
    if (and32(~0u, 0, 0) != ~0u || or64(42, 0, 0) != 42) return 10;
    if (sum32(~0u, 0, 0) != ~0u || xor64(~0ULL, 0, 0) != ~0ULL) return 4;
#ifdef GUARD_PAGE
    u32 *p = guard();
    u64 *q = guard();
    if (!p || !q) return 5;
    return exercise(p, q);
#else
    static u32 words[257];
    static u64 longs[257];
    return exercise(words + 257, longs + 257);
#endif
}
