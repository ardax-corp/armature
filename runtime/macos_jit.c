#include "macos_jit.h"

#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach/machine.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int64_t armature_jit_machine(void) {
#if defined(__x86_64__)
    return CPU_TYPE_X86_64;
#elif defined(__aarch64__) && !defined(__arm64e__)
    return CPU_TYPE_ARM64;
#else
    return 0;
#endif
}

int64_t armature_jit_has_rvv(void) {
    return 0;
}

int64_t armature_jit_features(void) {
    return 0;
}

int64_t armature_jit_page(void) {
    if (!armature_jit_machine()) return -ENOTSUP;
    long page = sysconf(_SC_PAGESIZE);
    if (page < 4096 || (page & (page - 1))) return -ENOTSUP;
    return page;
}

int64_t armature_jit_reserve(int64_t size) {
    int64_t page = armature_jit_page();
    if (page < 0) return page;
    if (size <= 0 || size % page) return -EINVAL;
    /* The hardened runtime kills a process that executes an ordinary
     * page without a signature. It refuses MAP_JIT with an error instead
     * if the allow-jit entitlement is missing. Other processes need no
     * entitlement. No page here is ever writable and executable, so the
     * per-thread switch of pthread_jit_write_protect_np does not apply. */
    void *mem = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) return -errno;
    if (!mem || (uintptr_t)mem > (uint64_t)(INT64_MAX - size)) {
        munmap(mem, (size_t)size);
        return -EOVERFLOW;
    }
    return (int64_t)(uintptr_t)mem;
}

static int64_t check_range(int64_t base, int64_t size) {
    int64_t page = armature_jit_page();
    if (page < 0) return page;
    if (base <= 0 || size <= 0 || base % page || size % page) return -EINVAL;
    if (base > INT64_MAX - size) return -EOVERFLOW;
    return page;
}

int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size) {
    int64_t page = check_range(base, size);
    if (page < 0) return page;
    if (ro <= 0 || ro > rw || rw > size || ro % page || rw % page) return -EINVAL;
    void *mem = (void *)(uintptr_t)base;
    /* Never retry with writable executable pages or switch write
     * permissions on unrelated JIT mappings. */
    if (mprotect(mem, (size_t)rw, PROT_READ) != 0) return -errno;
    sys_icache_invalidate(mem, (size_t)ro);
    if (mprotect(mem, (size_t)ro, PROT_READ | PROT_EXEC) != 0) return -errno;
    return 0;
}

int64_t armature_jit_release(int64_t base, int64_t size) {
    int64_t page = check_range(base, size);
    if (page < 0) return page;
    if (munmap((void *)(uintptr_t)base, (size_t)size) != 0) return -errno;
    return 0;
}

/* Darwin libunwind takes a single FDE per call. A CIE only supplies rules. */
extern void __register_frame(const void *);
extern void __deregister_frame(const void *);

static uint32_t word(const uint8_t *p) {
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return value;
}

static int64_t visit_frames(int64_t address, void (*visit)(const void *)) {
    if (address <= 0 || (address & 7) || address > INT64_MAX - 8) return -EINVAL;
    const uint8_t *first = (const uint8_t *)(uintptr_t)address;
    /* Check the record sequence before changing registration state. The
     * planner guarantees readable storage through the zero terminator. */
    const uint8_t *end = first;
    int has_fde = 0;
    for (;;) {
        uint32_t len = word(end);
        if (!len) break;
        uint64_t span = (uint64_t)len + 4;
        if (span < 24 || (span & 7) || span > INT32_MAX ||
            (uintptr_t)end > INT64_MAX - span - 8) return -EINVAL;
        uint32_t cie = word(end + 4);
        if (end == first && cie) return -EINVAL;
        if (cie) has_fde = 1;
        end += span;
    }
    if (!has_fde) return -EINVAL;
    for (const uint8_t *p = first; p < end; p += (size_t)word(p) + 4) {
        if (word(p + 4)) visit(p);
    }
    return 0;
}

int64_t armature_jit_register_frames(int64_t address) {
    return visit_frames(address, __register_frame);
}

int64_t armature_jit_deregister_frames(int64_t address) {
    return visit_frames(address, __deregister_frame);
}
