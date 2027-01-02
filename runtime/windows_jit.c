#include "windows_jit.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <string.h>

#if defined(_M_ARM64) || defined(__aarch64__)
#define ARMATURE_WIN_ARM64 1
#elif !defined(_WIN64) || (!defined(_M_X64) && !defined(__x86_64__))
#error "The Windows JIT runtime requires x64 or ARM64"
#endif

int64_t armature_jit_machine(void) {
#ifdef ARMATURE_WIN_ARM64
    return IMAGE_FILE_MACHINE_ARM64;
#else
    return IMAGE_FILE_MACHINE_AMD64;
#endif
}

int64_t armature_jit_has_rvv(void) {
    return 0;
}

int64_t armature_jit_features(void) {
#ifdef ARMATURE_WIN_ARM64
#ifdef PF_ARM_V81_ATOMIC_INSTRUCTIONS_AVAILABLE
    return IsProcessorFeaturePresent(PF_ARM_V81_ATOMIC_INSTRUCTIONS_AVAILABLE) ? 64 : 0;
#else
    return 0;
#endif
#else
    enum { POPCNT = 4, LZCNT = 8, BMI1 = 16, BMI2 = 32 };
    int64_t found = 0;
    /* EAX, EBX, ECX, EDX. Leaf zero and 0x80000000 hold the last leaf.
     * These instructions only use general registers, so the operating
     * system has no additional state to enable. */
    int word[4];
    __cpuid(word, 0);
    int last = word[0];
    __cpuid(word, 1);
    if (word[2] >> 23 & 1) found |= POPCNT;
    if (last >= 7) {
        __cpuidex(word, 7, 0);
        if (word[1] >> 3 & 1) found |= BMI1;
        if (word[1] >> 8 & 1) found |= BMI2;
    }
    __cpuid(word, (int)0x80000000);
    if ((unsigned)word[0] > 0x80000000) {
        __cpuid(word, (int)0x80000001);
        /* Without this bit the LZCNT encoding silently executes as BSR. */
        if (word[2] >> 5 & 1) found |= LZCNT;
    }
    return found;
#endif
}

int64_t armature_jit_page(void) {
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
}

int64_t armature_jit_reserve(int64_t size) {
    if (size <= 0 || size % armature_jit_page()) return -ERROR_INVALID_PARAMETER;
    void *mem = VirtualAlloc(NULL, (SIZE_T)size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem) return -(int64_t)GetLastError();
    if ((uintptr_t)mem > (uint64_t)(INT64_MAX - size)) {
        VirtualFree(mem, 0, MEM_RELEASE);
        return -ERROR_ARITHMETIC_OVERFLOW;
    }
    return (int64_t)(uintptr_t)mem;
}

static int64_t check_range(int64_t base, int64_t size) {
    int64_t page = armature_jit_page();
    if (base <= 0 || size <= 0 || base % page || size % page) return -ERROR_INVALID_PARAMETER;
    if (base > INT64_MAX - size) return -ERROR_ARITHMETIC_OVERFLOW;
    return page;
}

int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size) {
    int64_t page = check_range(base, size);
    if (page < 0) return page;
    if (ro <= 0 || ro > rw || rw > size || ro % page || rw % page) {
        return -ERROR_INVALID_PARAMETER;
    }
    void *mem = (void *)(uintptr_t)base;
    DWORD old;
    /* Stop writes before cache synchronization. If it fails, no page
     * in this reservation has become executable. */
    if (!VirtualProtect(mem, (SIZE_T)rw, PAGE_READONLY, &old) ||
        !FlushInstructionCache(GetCurrentProcess(), mem, (SIZE_T)ro) ||
        !VirtualProtect(mem, (SIZE_T)ro, PAGE_EXECUTE_READ, &old)) {
        return -(int64_t)GetLastError();
    }
    return 0;
}

enum { HEADER_SIZE = 16 };

int64_t armature_jit_register_frames(int64_t address) {
    if (address <= 0 || (address & 3) || address > INT64_MAX - HEADER_SIZE) {
        return -ERROR_INVALID_PARAMETER;
    }
    const uint8_t *header = (const uint8_t *)(uintptr_t)address;
    MEMORY_BASIC_INFORMATION region;
    if (!VirtualQuery(header, &region, sizeof(region))) return -(int64_t)GetLastError();
    /* VirtualQuery starts at the page containing the header. Only read
     * the count after proving that the entire header lies in R storage. */
    SIZE_T skip = (uintptr_t)header - (uintptr_t)region.BaseAddress;
    if (region.State != MEM_COMMIT || region.Protect != PAGE_READONLY ||
        skip > region.RegionSize || region.RegionSize - skip < HEADER_SIZE) {
        return -ERROR_INVALID_PARAMETER;
    }
    DWORD count, rva;
    memcpy(&count, header, sizeof(count));
    memcpy(&rva, header + 4, sizeof(rva));
    SIZE_T available = region.RegionSize - skip - HEADER_SIZE;
    if (!count || count > available / sizeof(RUNTIME_FUNCTION) ||
        !rva || rva >= address || address - rva != (int64_t)(uintptr_t)region.AllocationBase) {
        return -ERROR_INVALID_PARAMETER;
    }
    PRUNTIME_FUNCTION table = (PRUNTIME_FUNCTION)(uintptr_t)(address + HEADER_SIZE);
    /* RtlAddFunctionTable and RtlDeleteFunctionTable report only BOOLEAN. */
    if (!RtlAddFunctionTable(table, count, (DWORD64)(address - rva))) return -ERROR_INVALID_DATA;
    return 0;
}

int64_t armature_jit_deregister_frames(int64_t address) {
    if (address <= 0 || (address & 3) || address > INT64_MAX - HEADER_SIZE) {
        return -ERROR_INVALID_PARAMETER;
    }
    PRUNTIME_FUNCTION table = (PRUNTIME_FUNCTION)(uintptr_t)(address + HEADER_SIZE);
    if (!RtlDeleteFunctionTable(table)) return -ERROR_NOT_FOUND;
    return 0;
}

int64_t armature_jit_release(int64_t base, int64_t size) {
    int64_t page = check_range(base, size);
    if (page < 0) return page;
    /* MEM_RELEASE requires a zero size and frees the whole reservation. */
    if (!VirtualFree((void *)(uintptr_t)base, 0, MEM_RELEASE)) return -(int64_t)GetLastError();
    return 0;
}
