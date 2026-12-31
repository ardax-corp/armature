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
extern u32 xor32(u32, u64, const u32 *);
extern u64 xor64(u64, u64, const u64 *);
extern u64 state64(u64, u64, const u64 *);

static int exercise(u32 *end32, u64 *end64) {
    // All lengths include both exact batches and every tail size.
    u64 random = 0x98397e8134ace510ULL;
    for (unsigned n = 0; n <= 257; ++n) {
        u32 *p = end32 - n;
        u64 *q = end64 - n;
        u64 seed = random;
        u32 a = (u32)seed, b = a;
        u64 c = seed, d = seed;
        for (unsigned i = 0; i < n; ++i) {
            random = random * 6364136223846793005ULL + 1;
            p[i] = (u32)(random >> 32);
            q[i] = random;
            a += p[i];
            b ^= p[i];
            c += q[i];
            d ^= q[i];
        }
        if (sum32((u32)seed, n, p) != a || xor32((u32)seed, n, p) != b) return 1;
        if (sum64(seed, n, q) != c || xor64(seed, n, q) != d) return 2;
        if (state64(seed, n, q) != (d ^ (u64)end64 ^ 1)) return 3;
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

int main(void) {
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
