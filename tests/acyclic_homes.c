typedef unsigned long long Word;
extern Word checksum(const Word *, Word, Word, Word);
extern Word checksum_mixed(const Word *, Word, Word, Word, double);
extern Word checksum_local(const Word *, Word, Word, double);
static volatile unsigned calls;

static Word transform(Word x) {
    return (x ^ 0xabcdef0123456789ULL) + 71;
}

// Force every ordinary volatile GP register to change, including registers
// the compiler would otherwise leave untouched in a small leaf callback.
Word clobber(Word x) {
    ++calls;
#if defined(__x86_64__)
    __asm__ volatile("xorpd %%xmm0, %%xmm0" ::: "xmm0");
#define CLEAR(r) "xor %%" #r ", %%" #r "\n"
    __asm__ volatile(CLEAR(rax) CLEAR(rcx) CLEAR(rdx) CLEAR(rdi) CLEAR(rsi)
                     CLEAR(r8) CLEAR(r9) CLEAR(r10) CLEAR(r11)
                     ::: "rax","rcx","rdx","rdi","rsi","r8","r9","r10","r11","cc");
#elif defined(__aarch64__)
    __asm__ volatile("fmov d0, xzr" ::: "v0");
#define CLEAR(r) "mov " #r ", xzr\n"
    __asm__ volatile(CLEAR(x0) CLEAR(x1) CLEAR(x2) CLEAR(x3) CLEAR(x4) CLEAR(x5)
                     CLEAR(x6) CLEAR(x7) CLEAR(x8) CLEAR(x9) CLEAR(x10) CLEAR(x11)
                     CLEAR(x12) CLEAR(x13) CLEAR(x14) CLEAR(x15) CLEAR(x16) CLEAR(x17)
                     ::: "x0","x1","x2","x3","x4","x5","x6","x7","x8","x9","x10",
                         "x11","x12","x13","x14","x15","x16","x17");
#elif defined(__riscv)
    __asm__ volatile("fmv.d.x fa0, zero" ::: "fa0");
#define CLEAR(r) "li " #r ", 0\n"
    __asm__ volatile(CLEAR(a0) CLEAR(a1) CLEAR(a2) CLEAR(a3) CLEAR(a4) CLEAR(a5)
                     CLEAR(a6) CLEAR(a7) CLEAR(t0) CLEAR(t1) CLEAR(t2) CLEAR(t3)
                     CLEAR(t4) CLEAR(t5) CLEAR(t6)
                     ::: "a0","a1","a2","a3","a4","a5","a6","a7",
                         "t0","t1","t2","t3","t4","t5","t6");
#endif
    return transform(x);
}

int main(void) {
    Word words[64], seed = 0x8000000000000000ULL;
    for (unsigned trial = 0; trial < 64; ++trial) {
        for (unsigned i = 0; i < 64; ++i) {
            seed = seed * 6364136223846793005ULL + 1;
            words[i] = seed;
        }
        Word bias = words[trial] | 1;
        // Use a finite double with a different bit pattern on each trial.
        union { Word bits; double value; } tag = {
            0x3ff0000000000000ULL | (seed & 0x000fffffffffffffULL)
        };
        Word local = transform(transform(seed));
        for (unsigned i = 0; i < 32; ++i)
            local = (local * bias + words[i]) ^ words[32 + i];
        local = ((local + seed) ^ tag.bits) + tag.bits;
        calls = 0;
        if (checksum_local(words, seed, bias, tag.value) != local) return 5;
        if (calls != 2) return 6;

        for (unsigned cold = 0; cold <= 1; ++cold) {
            Word expected = cold ? seed ^ transform(transform(seed)) : seed;
            for (unsigned i = 0; i < 64; ++i)
                expected = expected * bias + (words[i] ^ bias);
            calls = 0;
            if (checksum(words, seed, bias, cold) != expected) return 1;
            if (calls != cold * 2) return 2;

            calls = 0;
            if (checksum_mixed(words, seed, bias, cold, tag.value) != (expected ^ tag.bits))
                return 3;
            if (calls != cold * 2) return 4;
        }
    }
    return 0;
}
