// Exercise a cross-built Darwin image in an Intel or Apple Silicon process.
#include "../runtime/macos_jit.h"

#include <mach/mach.h>
#include <mach/machine.h>
#include <mach/vm_map.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <unwind.h>

#if defined(__aarch64__)
#define ARCH "aarch64-macos"
#define CPU CPU_TYPE_ARM64
#elif defined(__x86_64__)
#define ARCH "x86_64-macos"
#define CPU CPU_TYPE_X86_64
#else
#error "expected Intel or Apple Silicon macOS"
#endif

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    exit(1); \
} } while (0)

typedef int64_t (*unary)(int64_t);
static unary run;
static int calls;

static void check_page(vm_address_t page, vm_prot_t protection) {
    vm_address_t start = page;
    vm_size_t size;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    CHECK(vm_region_64(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64,
                       (vm_region_info_t)&info, &count, &object) == KERN_SUCCESS);
    CHECK(start <= page && page - start < size && info.protection == protection);
    if (MACH_PORT_VALID(object)) {
        CHECK(mach_port_deallocate(mach_task_self(), object) == KERN_SUCCESS);
    }
}

__attribute__((noinline)) static void invoke(int64_t x) {
    int64_t result = run(x);
    CHECK(result == 3 * x + 1);
}

// The import trampoline tail-jumps. The frame immediately above run must
// therefore be the native caller, even when run has stack slots in use.
static _Unwind_Reason_Code visit(struct _Unwind_Context *context, void *arg) {
    unsigned *depth = arg;
    uintptr_t start = _Unwind_GetRegionStart(context);
    if (*depth == 1) {
        // The linker can merge compact unwind entries of adjacent functions,
        // so the region may start before invoke. Check the return address.
        uintptr_t ip = _Unwind_GetIP(context), entry = (uintptr_t)invoke;
        CHECK(start <= entry && entry < ip && ip - entry < 256);
        *depth = 2;
        return _URC_END_OF_STACK;
    }
    if (start == (uintptr_t)run) *depth = 1;
    return _URC_NO_REASON;
}

__attribute__((noinline)) static int64_t callback(int64_t x) {
    unsigned depth = 0;
    _Unwind_Backtrace(visit, &depth);
    CHECK(depth == 2);
    ++calls;
    return 2 * x + 1;
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc > 1) {
        // Signed with the hardened runtime but without the entitlement. A
        // refusal must come from reserve, before the process runs the code.
        int64_t base = armature_jit_reserve(armature_jit_page());
        puts(base < 0 ? "the host refused JIT memory without the entitlement"
                      : "this host does not enforce the hardened runtime");
        return base > 0 && armature_jit_release(base, armature_jit_page()) != 0;
    }
    CHECK(armature_jit_machine() == CPU);
    CHECK(armature_jit_has_rvv() == 0);
    int64_t page = armature_jit_page();
    CHECK(page > 0 && page == sysconf(_SC_PAGESIZE));
    CHECK(armature_jit_reserve(0) < 0);
    CHECK(armature_jit_reserve(page + 1) < 0);

    FILE *file = fopen("target/" ARCH "-jit.bin", "rb");
    CHECK(file);
    uint32_t header[7];
    CHECK(fread(header, sizeof header, 1, file) == 1);
    uint32_t size = header[0], ro = header[1], rw = header[2];
    uint32_t frames = header[3], entry = header[4], slot = header[5], data = header[6];
    CHECK(0 < ro && ro < rw && rw < size);
    CHECK(ro % page == 0 && rw % page == 0 && size % page == 0);
    CHECK(entry < ro && ro <= slot && slot + sizeof(unary) <= frames && frames < rw);
    CHECK(rw <= data && data <= size - sizeof(uint64_t));

    int64_t base = armature_jit_reserve(size);
    CHECK(base > 0 && base % page == 0);
    CHECK(armature_jit_publish(base, ro - 1, rw, size) < 0);
    CHECK(armature_jit_publish(base, rw, ro, size) < 0);
    CHECK(armature_jit_release(base + 1, size) < 0);
    for (int64_t i = 0; i < size; i += page)
        check_page(base + i, VM_PROT_READ | VM_PROT_WRITE);
    uint8_t *bytes = (uint8_t *)(uintptr_t)base;
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);

    // Text and .eh_frame are PC-relative. Only the callback needs rebinding.
    uint64_t placeholder;
    memcpy(&placeholder, bytes + slot, sizeof placeholder);
    CHECK(placeholder == UINT64_C(0x200000000));
    unary target = callback;
    memcpy(bytes + slot, &target, sizeof target);
    CHECK(armature_jit_publish(base, ro, rw, size) == 0);
    for (int64_t i = 0; i < size; i += page)
        check_page(base + i, VM_PROT_READ | (i < ro ? VM_PROT_EXECUTE : i < rw ? 0 : VM_PROT_WRITE));
    for (size_t i = 0; i < sizeof(uint64_t); ++i) CHECK(bytes[data + i] == 0);
    bytes[data] = 42;
    run = (unary)(uintptr_t)(base + entry);
    CHECK(armature_jit_register_frames(base + frames) == 0);
    invoke(14);
    invoke(-7);
    CHECK(calls == 2 && bytes[data] == 42);
    CHECK(armature_jit_deregister_frames(base + frames) == 0);
    CHECK(armature_jit_release(base, size) == 0);
    puts(ARCH " JIT protection, imported calls and native unwinding passed");
    return 0;
}
