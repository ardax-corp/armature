// Put the byte just outside the range on an inaccessible page. A
// speculative full vector load in the scalar tail must fail this test.
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern uint64_t find_byte(const void *, uint64_t, uint32_t);
extern uint32_t any_equal(const void *, const void *);

int main(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    size_t page = info.dwPageSize;
    unsigned char *mem = VirtualAlloc(NULL, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    DWORD old;
    if (!mem || !VirtualProtect(mem + page, page, PAGE_NOACCESS, &old)) return 1;
#else
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    unsigned char *mem = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED || mprotect(mem + page, page, PROT_NONE)) return 1;
#endif
    unsigned char pattern[16];
    memset(pattern, 0xf1, sizeof pattern);
    for (size_t n = 0; n <= 170; ++n) {
        unsigned char *p = mem + page - n;
        memset(p, 0, n);
        if (find_byte(p, n, 0xf1) != n) return 2;
        if (n >= 16 && any_equal(p, pattern)) return 3;
        for (size_t i = n; i-- > 0;) {
            p[i] = 0xf1;
            if (find_byte(p, n, 0xfffffff1u) != i) return 4;
            if (n >= 16 && any_equal(p, pattern) != (i < 16)) return 5;
        }
        // Keep the only matching byte one past the logical end.
        if (n) {
            memset(p, 0, n - 1);
            if (find_byte(p, n - 1, 0xf1) != n - 1) return 6;
        }
    }
#ifdef _WIN32
    VirtualFree(mem, 0, MEM_RELEASE);
#else
    munmap(mem, 2 * page);
#endif
    return 0;
}
