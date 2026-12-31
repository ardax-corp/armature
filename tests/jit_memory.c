#include "linux_jit.h"

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Inspect kernel permissions without deliberately faulting under qemu-user. */
static void permissions(int64_t address, const char *expected) {
    FILE *maps = fopen("/proc/self/maps", "r");
    assert(maps);
    char line[512], flags[5];
    int found = 0;
    while (fgets(line, sizeof line, maps)) {
        uintptr_t lo, hi;
        if (sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %4s", &lo, &hi, flags) == 3 &&
            lo <= (uintptr_t)address && (uintptr_t)address < hi) {
            assert(expected && !strcmp(flags, expected));
            found = 1;
            break;
        }
    }
    assert(found == (expected != NULL));
    assert(fclose(maps) == 0);
}

/* Install a constant-returning leaf, then change its result on the next
 * reservation so a recycled address cannot silently execute stale code. */
static void leaf(unsigned char *mem, unsigned value) {
#if defined(__x86_64__)
    assert(armature_jit_machine() == 62);
    const unsigned char body[] = {0xb8, (unsigned char)value, 0, 0, 0, 0xc3};
#elif defined(__aarch64__)
    assert(armature_jit_machine() == 183);
    const uint32_t body[] = {0x52800000 | (value << 5), 0xd65f03c0};
#elif defined(__riscv) && __riscv_xlen == 64
    assert(armature_jit_machine() == 243);
    const uint32_t body[] = {0x513 | (value << 20), 0x8067};
#else
#error Unsupported JIT test target
#endif
    memcpy(mem, body, sizeof body);
}

static void exercise(int64_t page, int64_t ro, int64_t rw, int64_t size, unsigned result) {
    int64_t base = armature_jit_reserve(size);
    assert(base > 0 && base % page == 0);
    unsigned char *mem = (unsigned char *)(uintptr_t)base;
    for (int64_t i = 0; i < size; ++i) assert(mem[i] == 0);
    assert(armature_jit_publish(base, 0, rw, size) == -EINVAL);
    assert(armature_jit_publish(base, ro, ro - page, size) == -EINVAL);
    assert(armature_jit_publish(base, ro, size + page, size) == -EINVAL);
    assert(armature_jit_publish(base, ro - 1, rw, size) == -EINVAL);
    assert(armature_jit_publish(base, ro, rw - 1, size) == -EINVAL);
    assert(armature_jit_publish(base + 1, ro, rw, size) == -EINVAL);
    assert(armature_jit_release(base, size - 1) == -EINVAL);
    assert(armature_jit_release(base + 1, size) == -EINVAL);
    for (int64_t i = 0; i < size; i += page) permissions(base + i, "rw-p");
    leaf(mem, result);
    if (ro < rw) mem[ro] = 77;
    assert(armature_jit_publish(base, ro, rw, size) == 0);
    for (int64_t i = 0; i < size; i += page)
        permissions(base + i, i < ro ? "r-xp" : i < rw ? "r--p" : "rw-p");
    if (ro < rw) assert(mem[ro] == 77);
    if (rw < size) {
        mem[rw] = 19;
        assert(mem[rw] == 19);
    }
    unsigned (*entry)(void) = (unsigned (*)(void))(uintptr_t)base;
    assert(entry() == result);
    assert(armature_jit_release(base, size) == 0);
    for (int64_t i = 0; i < size; i += page) permissions(base + i, NULL);
}

int main(void) {
    int64_t rvv = armature_jit_has_rvv();
    assert(rvv == 0 || (rvv == 1 && armature_jit_machine() == 243));
    int64_t p = armature_jit_page();
    assert(p == sysconf(_SC_PAGESIZE) && p >= 4096 && !(p & (p - 1)));
    assert(armature_jit_reserve(0) == -EINVAL);
    assert(armature_jit_reserve(-p) == -EINVAL);
    assert(armature_jit_reserve(p + 1) == -EINVAL);
    assert(armature_jit_publish(0, p, p, p) == -EINVAL);
    assert(armature_jit_release(-p, p) == -EINVAL);
    int64_t high = INT64_MAX - p + 1;
    assert(armature_jit_publish(high, p, p, p) == -EOVERFLOW);
    assert(armature_jit_release(high, p) == -EOVERFLOW);
    exercise(p, p, 2*p, 3*p, 42);
    exercise(p, p, 2*p, 3*p, 43);
    exercise(p, p, p, p, 44);
    exercise(p, p, p, 2*p, 45);
    exercise(p, 2*p, 3*p, 3*p, 46);
    printf("Linux JIT memory passed for ELF machine %" PRId64 "\n", armature_jit_machine());
    return 0;
}
