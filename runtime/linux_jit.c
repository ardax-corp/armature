#define _GNU_SOURCE
#include "linux_jit.h"

#include <errno.h>
#include <sys/mman.h>
#if defined(__linux__)
#include <sys/personality.h>
#include <sys/syscall.h>
#endif
#include <unistd.h>

#if defined(__riscv) && __riscv_xlen == 64 && defined(__riscv_float_abi_double)
#include <sys/auxv.h>
#include <sys/prctl.h>

/* Some LP64D sysroots predate the Linux 6.5 vector-control UAPI. */
#ifndef PR_RISCV_V_GET_CONTROL
#define PR_RISCV_V_GET_CONTROL 70
#define PR_RISCV_V_VSTATE_CTRL_CUR_MASK 3
#define PR_RISCV_V_VSTATE_CTRL_ON 2
#endif
#endif

#if defined(__x86_64__)
#include <cpuid.h>
#elif defined(__aarch64__) || defined(__loongarch64)
#include <sys/auxv.h>
#elif defined(__riscv)
/* Linux 6.4 riscv_hwprobe. Define the ABI for older sysroots. */
#define HWPROBE_SYSCALL 258
#define HWPROBE_IMA_EXT_0 4
#define HWPROBE_ZBA (1ULL << 3)
#define HWPROBE_ZBB (1ULL << 4)
struct hwprobe_pair {
    int64_t key;
    uint64_t value;
};
#endif

enum { ZBA = 1, ZBB = 2, POPCNT = 4, LZCNT = 8, BMI1 = 16, BMI2 = 32, LSE = 64, LSX = 128, LASX = 256 };

int64_t armature_jit_machine(void) {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ && __SIZEOF_POINTER__ == 8
# if defined(__FreeBSD__) && defined(__x86_64__)
    return 0x9003e; /* ELFOSABI_FREEBSD << 16 | EM_X86_64 */
# elif defined(__FreeBSD__) && defined(__aarch64__)
    return 0x900b7; /* ELFOSABI_FREEBSD << 16 | EM_AARCH64 */
# elif defined(__linux__)
#  if defined(__x86_64__)
    return 62;
#  elif defined(__aarch64__)
    return 183;
#  elif defined(__loongarch64) && defined(__loongarch_double_float)
    return 258;
#  elif defined(__riscv) && __riscv_xlen == 64 && defined(__riscv_float_abi_double)
    return 243;
#  endif
# endif
#endif
    return 0;
}

int64_t armature_jit_has_rvv(void) {
#if defined(__riscv) && __riscv_xlen == 64 && defined(__riscv_float_abi_double)
    /* Linux assigns the single-letter HWCAP bits in alphabetical order.
     * A process-wide hardware bit alone cannot authorize this thread. */
    const unsigned long vector = 1UL << ('V' - 'A');
    if (armature_jit_machine() != 243 || !(getauxval(AT_HWCAP) & vector)) return 0;
    int state = prctl(PR_RISCV_V_GET_CONTROL, 0UL, 0UL, 0UL, 0UL);
    return state >= 0 &&
           (state & PR_RISCV_V_VSTATE_CTRL_CUR_MASK) == PR_RISCV_V_VSTATE_CTRL_ON;
#else
    return 0;
#endif
}

int64_t armature_jit_features(void) {
    int64_t found = 0;
    if (!armature_jit_machine()) return 0;
#if defined(__x86_64__)
    /* These only use general registers, so no XSAVE state is involved. */
    unsigned a, b, c, d;
    if (__get_cpuid(1, &a, &b, &c, &d) && (c >> 23 & 1)) found |= POPCNT;
    if (__get_cpuid_count(7, 0, &a, &b, &c, &d)) {
        if (b >> 3 & 1) found |= BMI1;
        if (b >> 8 & 1) found |= BMI2;
    }
    /* Without this bit the LZCNT encoding silently executes as BSR. */
    if (__get_cpuid(0x80000001, &a, &b, &c, &d) && (c >> 5 & 1)) found |= LZCNT;
#elif defined(__aarch64__)
#if defined(__FreeBSD__)
    unsigned long caps = 0;
    if (elf_aux_info(AT_HWCAP, &caps, sizeof(caps)) == 0 && (caps & (1UL << 8))) found |= LSE;
#else
    if (getauxval(AT_HWCAP) >> 8 & 1) found |= LSE; /* HWCAP_ATOMICS */
#endif
#elif defined(__loongarch64)
    unsigned long caps = getauxval(AT_HWCAP);
    if (caps & (1UL << 4)) {
        found |= LSX;
        if (caps & (1UL << 5)) found |= LASX;
    }
#elif defined(__riscv)
    /* An empty CPU set asks for extensions common to all online harts.
     * Older kernels fail the call, and unknown keys come back negative. */
    struct hwprobe_pair pair = {HWPROBE_IMA_EXT_0, 0};
    if (!syscall(HWPROBE_SYSCALL, &pair, 1UL, 0UL, (void *)0, 0UL) &&
        pair.key == HWPROBE_IMA_EXT_0) {
        if (pair.value & HWPROBE_ZBA) found |= ZBA;
        if (pair.value & HWPROBE_ZBB) found |= ZBB;
    }
#endif
    return found;
}

int64_t armature_jit_page(void) {
    if (!armature_jit_machine()) return -ENOTSUP;
    long page = sysconf(_SC_PAGESIZE);
    if (page < 4096 || (page & (page - 1))) return -ENOTSUP;
    return page;
}

/* On legacy Linux personalities an explicit read permission can implicitly
 * grant execute permission, even when a mapping is also writable. */
static int check_permissions(void) {
#if defined(__linux__)
    int flags = personality(0xffffffffUL);
    if (flags < 0) return -errno;
    return (flags & READ_IMPLIES_EXEC) ? -EPERM : 0;
#else
    return 0;
#endif
}

int64_t armature_jit_reserve(int64_t size) {
    int64_t page = armature_jit_page();
    if (page < 0) return page;
    if (size <= 0 || size % page) return -EINVAL;
    int status = check_permissions();
    if (status < 0) return status;
    void *mem = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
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
    int status = check_permissions();
    if (status < 0) return status;
    char *mem = (char *)(uintptr_t)base;
    /* Remove write access first. A failed cache sync leaves text non-executable. */
    if (mprotect(mem, (size_t)rw, PROT_READ) != 0) return -errno;
#if defined(__riscv)
    /* fence.i alone cannot synchronize other harts after thread migration.
     * Linux flags=0 requests synchronization for the entire address space. */
    if (syscall(SYS_riscv_flush_icache, mem, mem + ro, 0UL) != 0) return -errno;
#elif defined(__aarch64__) || defined(__loongarch64)
    __builtin___clear_cache(mem, mem + ro);
#endif
    if (mprotect(mem, (size_t)ro, PROT_READ | PROT_EXEC) != 0) return -errno;
    return 0;
}

int64_t armature_jit_release(int64_t base, int64_t size) {
    int64_t page = check_range(base, size);
    if (page < 0) return page;
    if (munmap((void *)(uintptr_t)base, (size_t)size) != 0) return -errno;
    return 0;
}
