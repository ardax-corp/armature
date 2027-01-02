// Exercise a cross-planned Win64 image with the native loader and unwinder.
#include "../runtime/windows_jit.h"

#include <windows.h>
#include <dbghelp.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    exit(1); \
} } while (0)

typedef int64_t (*unary)(int64_t);
static unary run;
static DWORD64 base;
static int calls;

// Windows has no interface through which a process hands the symbols of
// generated code to a debugger. DbgHelp in the same process, which crash
// reporters use, accepts a module without a file and names for its functions.
static void name_function(uint32_t size) {
    HANDLE process = GetCurrentProcess();
    CHECK(SymInitialize(process, NULL, FALSE));
    CHECK(SymLoadModuleEx(process, NULL, "generated", NULL, base, size, NULL, SLMFLAG_VIRTUAL) == base);
    DWORD64 image;
    PRUNTIME_FUNCTION row = RtlLookupFunctionEntry((DWORD64)run, &image, NULL);
    CHECK(row && image == base);
    CHECK(SymAddSymbol(process, base, "affine", base + row->BeginAddress, row->EndAddress - row->BeginAddress, 0));
}

static int named(DWORD64 pc) {
    static union { SYMBOL_INFO info; char room[sizeof(SYMBOL_INFO) + 64]; } symbol;
    memset(&symbol, 0, sizeof symbol);
    symbol.info.SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol.info.MaxNameLen = 64;
    DWORD64 offset;
    return SymFromAddr(GetCurrentProcess(), pc, &offset, &symbol.info) &&
           !memcmp(symbol.room + offsetof(SYMBOL_INFO, Name), "affine", 7) &&
           offset == pc - (DWORD64)run;
}

static void page_state(DWORD64 address, DWORD protection) {
    MEMORY_BASIC_INFORMATION info;
    CHECK(VirtualQuery((LPCVOID)address, &info, sizeof info) == sizeof info);
    if (protection) {
        CHECK(info.State == MEM_COMMIT && info.AllocationBase == (void *)base);
        CHECK(info.Protect == protection);
    } else {
        CHECK(info.State == MEM_FREE);
    }
}

static void unwind(CONTEXT *ctx, DWORD64 expected) {
    DWORD64 image, establisher;
    PVOID handler;
    PRUNTIME_FUNCTION record = RtlLookupFunctionEntry(ctx->Rip, &image, NULL);
    CHECK(record && image + record->BeginAddress == expected);
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx->Rip, record, ctx,
                     &handler, &establisher, NULL);
}

__declspec(noinline) static void invoke(int64_t x) {
    int64_t result = run(x);
    CHECK(result == 3 * x + 1);
}

// The import stub tail-jumps here, so only the generated caller should
// appear between this callback and invoke in the captured native stack.
__declspec(noinline) static int64_t callback(int64_t x) {
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    unwind(&ctx, (DWORD64)&callback);
    DWORD64 frame = ctx.Rbp;
    CHECK(frame >= ctx.Rsp + 32); // Win64 home space
    CHECK(named(ctx.Rip));
    unwind(&ctx, (DWORD64)run);
    CHECK(ctx.Rsp == frame + 16);
    DWORD64 image;
    PRUNTIME_FUNCTION parent = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
    CHECK(parent && image + parent->BeginAddress == (DWORD64)&invoke);
    ++calls;
    return 2 * x + 1;
}

int main(void) {
    CHECK(armature_jit_machine() == IMAGE_FILE_MACHINE_AMD64);
    CHECK(armature_jit_has_rvv() == 0);
    int64_t page = armature_jit_page();
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    CHECK(page == system.dwPageSize);
    CHECK(armature_jit_reserve(0) < 0);
    CHECK(armature_jit_reserve(page + 1) < 0);
    CHECK(armature_jit_register_frames(0) < 0);

    FILE *file = fopen("target/windows-jit.bin", "rb");
    CHECK(file);
    // The fixture's seven little-endian words precede the complete image.
    uint32_t header[7];
    CHECK(fread(header, sizeof header, 1, file) == 1);
    uint32_t size = header[0], ro = header[1], rw = header[2];
    uint32_t frames = header[3], entry = header[4], slot = header[5], data = header[6];
    CHECK(0 < ro && ro < rw && rw < size);
    CHECK(ro % page == 0 && rw % page == 0 && size % page == 0);
    CHECK(entry < ro && ro <= frames && frames <= rw - 16);
    CHECK(ro <= slot && slot <= rw - sizeof(unary));
    CHECK(rw <= data && data <= size - sizeof(uint64_t));

    int64_t address = armature_jit_reserve(size);
    CHECK(address > 0 && address % page == 0);
    base = (DWORD64)address;
    uint8_t *bytes = (uint8_t *)base;
    CHECK(armature_jit_publish(address, ro - 1, rw, size) < 0);
    CHECK(armature_jit_publish(address, rw, ro, size) < 0);
    CHECK(armature_jit_release(address + 1, size) < 0);
    for (int64_t i = 0; i < size; i += page)
        page_state(base + i, PAGE_READWRITE);
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);

    // All text and frame references are image-relative. Only the single
    // external call slot must be rebound at this process's load address.
    uint64_t placeholder;
    memcpy(&placeholder, bytes + slot, sizeof placeholder);
    CHECK(placeholder == UINT64_C(0x200000000));
    unary target = callback;
    memcpy(bytes + slot, &target, sizeof target);
    CHECK(armature_jit_register_frames(address + frames) < 0); // Still writable.
    CHECK(armature_jit_publish(address, ro, rw, size) == 0);
    for (int64_t i = 0; i < size; i += page)
        page_state(base + i, i < ro ? PAGE_EXECUTE_READ : i < rw ? PAGE_READONLY : PAGE_READWRITE);
    for (size_t i = 0; i < sizeof(uint64_t); ++i) CHECK(bytes[data + i] == 0);
    bytes[data] = 42;
    CHECK(armature_jit_register_frames(address) < 0); // RX text
    CHECK(armature_jit_register_frames(address + rw) < 0); // RW data
    CHECK(armature_jit_register_frames(address + rw - 4) < 0); // Truncated header

    run = (unary)(base + entry);
    DWORD64 image;
    CHECK(!RtlLookupFunctionEntry((DWORD64)run, &image, NULL));
    CHECK(armature_jit_register_frames(address + frames) == 0);
    CHECK(RtlLookupFunctionEntry((DWORD64)run, &image, NULL) && image == base);
    name_function(size);
    invoke(14);
    invoke(-7);
    // Remove the name before the addresses can belong to another image.
    CHECK(SymUnloadModule64(GetCurrentProcess(), base) && !named((DWORD64)run));
    CHECK(SymCleanup(GetCurrentProcess()));
    CHECK(calls == 2 && bytes[data] == 42);
    CHECK(armature_jit_deregister_frames(address + frames) == 0);
    CHECK(!RtlLookupFunctionEntry((DWORD64)run, &image, NULL));
    CHECK(armature_jit_release(address, size) == 0);
    page_state(base, 0);
    puts("Win64 JIT publication, calls, native unwinding and retirement passed");
    return 0;
}
