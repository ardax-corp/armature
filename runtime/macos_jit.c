#include "macos_jit.h"

#include <dlfcn.h>
#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/loader.h>
#include <mach/machine.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#if defined(__x86_64__)
#include <cpuid.h>
#else
#include <sys/sysctl.h>
#endif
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
    int64_t found = 0;
    if (!armature_jit_machine()) return 0;
#if defined(__x86_64__)
    enum { POPCNT = 4, LZCNT = 8, BMI1 = 16, BMI2 = 32 };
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
    enum { LSE = 64 };
    int value = 0;
    size_t size = sizeof value;
    /* The first name appeared in macOS 12. */
    if ((!sysctlbyname("hw.optional.arm.FEAT_LSE", &value, &size, NULL, 0) ||
         !sysctlbyname("hw.optional.armv8_1_atomics", &value, &size, NULL, 0)) && value) {
        found |= LSE;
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

/* A function registered that way belongs to no image. When a personality
 * routine moves the instruction pointer to a landing pad, libunwind on
 * Apple Silicon reads the CPU subtype from the Mach header of the image
 * and crashes without one. From macOS 14 it also asks callbacks for the
 * tables of an address, and they can name a header. The SDK does not
 * declare these functions. */
struct unwind_sections {
    uintptr_t header;
    uintptr_t dwarf;
    size_t dwarf_size;
    uintptr_t compact;
    size_t compact_size;
};
typedef int (*find_sections)(uintptr_t address, struct unwind_sections *out);

struct image {
    struct mach_header_64 header;
    uintptr_t start, end; /* code */
    uintptr_t table;
    size_t size;
    struct image *next;
};

static struct image *images;
static pthread_rwlock_t lock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static int (*stop_finding)(find_sections);
static void (*forget_sections)(uintptr_t header);

static int find_image(uintptr_t address, struct unwind_sections *out) {
    int found = 0;
    pthread_rwlock_rdlock(&lock);
    for (struct image *i = images; i; i = i->next) {
        if (address < i->start || address >= i->end) continue;
        *out = (struct unwind_sections){(uintptr_t)&i->header, i->table, i->size, 0, 0};
        found = 1;
        break;
    }
    pthread_rwlock_unlock(&lock);
    return found;
}

/* Never call libunwind with the lock held: it calls find_image under a
 * lock of its own. */
static void start_finding(void) {
    int (*add)(find_sections) =
        (int (*)(find_sections))dlsym(RTLD_DEFAULT, "__unw_add_find_dynamic_unwind_sections");
    int (*stop)(find_sections) =
        (int (*)(find_sections))dlsym(RTLD_DEFAULT, "__unw_remove_find_dynamic_unwind_sections");
    void (*forget)(uintptr_t) =
        (void (*)(uintptr_t))dlsym(RTLD_DEFAULT, "__unw_remove_dynamic_eh_frame_section");
    if (!add || !stop || !forget || add(find_image) != 0) return;
    stop_finding = stop;
    forget_sections = forget;
}

/* The loader can be part of a library that closes before the process. */
__attribute__((destructor)) static void finish_finding(void) {
    if (stop_finding) stop_finding(find_image);
}

static uint32_t word(const uint8_t *p) {
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return value;
}

/* Return the size of the table without its terminator. */
static int64_t check_frames(int64_t address) {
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
    return end - first;
}

static void visit_frames(const uint8_t *p, int64_t size, void (*visit)(const void *)) {
    for (const uint8_t *end = p + size; p < end; p += (size_t)word(p) + 4) {
        if (word(p + 4)) visit(p);
    }
}

#if defined(__aarch64__)
static int has_personality(const uint8_t *p, int64_t size) {
    for (const uint8_t *end = p + size; p < end; p += (size_t)word(p) + 4) {
        /* The augmentation string of a CIE follows its version. */
        if (!word(p + 4) && memchr(p + 9, 'P', strnlen((const char *)p + 9, word(p) - 5))) return 1;
    }
    return 0;
}
#endif

int64_t armature_jit_register_frames(int64_t address) {
    int64_t size = check_frames(address);
    if (size < 0) return size;
    const uint8_t *first = (const uint8_t *)(uintptr_t)address;
    pthread_once(&once, start_finding);
    if (!forget_sections) {
#if defined(__aarch64__)
        /* Landing in this code would crash, so the image must not load. */
        if (has_personality(first, size)) return -ENOTSUP;
#endif
        visit_frames(first, size, __register_frame);
        return 0;
    }
    struct image *image = calloc(1, sizeof *image);
    if (!image) return -ENOMEM;
    image->header.magic = MH_MAGIC_64;
    image->header.cputype = (cpu_type_t)armature_jit_machine();
#if defined(__x86_64__)
    image->header.cpusubtype = CPU_SUBTYPE_X86_64_ALL;
#else
    image->header.cpusubtype = CPU_SUBTYPE_ARM64_ALL;
#endif
    image->header.filetype = MH_BUNDLE;
    image->start = UINTPTR_MAX;
    image->table = (uintptr_t)first;
    image->size = (size_t)size;
    for (const uint8_t *p = first; p < first + size; p += (size_t)word(p) + 4) {
        if (!word(p + 4)) continue;
        /* Every Armature CIE selects PC-relative sdata4 for the start. */
        uintptr_t start = (uintptr_t)(p + 8) + (uintptr_t)(intptr_t)(int32_t)word(p + 8);
        uintptr_t end = start + word(p + 12);
        if (start < image->start) image->start = start;
        if (end > image->end) image->end = end;
    }
    pthread_rwlock_wrlock(&lock);
    image->next = images;
    images = image;
    pthread_rwlock_unlock(&lock);
    return 0;
}

int64_t armature_jit_deregister_frames(int64_t address) {
    int64_t size = check_frames(address);
    if (size < 0) return size;
    if (!forget_sections) {
        visit_frames((const uint8_t *)(uintptr_t)address, size, __deregister_frame);
        return 0;
    }
    pthread_rwlock_wrlock(&lock);
    struct image **at = &images;
    while (*at && (*at)->table != (uintptr_t)address) at = &(*at)->next;
    struct image *image = *at;
    if (image) *at = image->next;
    pthread_rwlock_unlock(&lock);
    if (!image) return -EINVAL;
    /* libunwind keeps the entries it has found, under this header. */
    forget_sections((uintptr_t)&image->header);
    free(image);
    return 0;
}
