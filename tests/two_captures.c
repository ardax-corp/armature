#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long two(long, double, _Bool);

int check_two_captures(void) {
    for (long n = -10; n <= 10; ++n) {
        double scale = (double)n + 0.5;
        long value = two(n, scale, n > 0);
        long expected = n + 3 + (n > 0 ? 4 + (long)scale : 4 * (long)scale);
        if (value != expected) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n", value);
#endif
    }
    return 0;
}

#ifdef TWO_MAIN
int main(void) {
    return check_two_captures();
}
#endif

#ifdef CHECK_TAG
#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

extern long invoke_two(const long *, long);
static void expected_trap(int sig) {
    (void)sig;
    _Exit(0);
}

int main(void) {
    // Only the tag is readable. Touching either payload would fault.
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) return 1;
    char *base = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED || mprotect(base + page, page, PROT_NONE)) return 2;
    long *tag = (long *)(base + page) - 1;
    *tag = -1;
#ifdef __x86_64__
    signal(SIGILL, expected_trap);
#else
    signal(SIGTRAP, expected_trap);
#endif
    (void)invoke_two(tag, 0);
    return 3;
}
#endif
