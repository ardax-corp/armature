// Step through the traced function and read its variables back with DbgHelp.
//
// scripts/check-windows-value-trace.sh links testing/value_trace.coil into a
// DLL with a PDB. This program plays the debugger of its own thread: the trap
// flag stops it before every instruction of `follow`. The expected values
// come from the listing in testing/value_trace.coil, independently of the
// scopes that the compiler emitted.
#include <windows.h>
#include <oaidl.h>
#include <dbghelp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Some MinGW distributions ship these imports without header declarations.
#ifdef __MINGW32__
DWORD IMAGEAPI SymAddrIncludeInlineTrace(HANDLE, DWORD64);
BOOL IMAGEAPI SymQueryInlineTrace(HANDLE, DWORD64, DWORD, DWORD64, DWORD64, PDWORD, PDWORD);
BOOL IMAGEAPI SymFromInlineContext(HANDLE, DWORD64, ULONG, PDWORD64, PSYMBOL_INFO);
BOOL IMAGEAPI SymGetLineFromInlineContext(HANDLE, DWORD64, ULONG, DWORD64, PDWORD, PIMAGEHLP_LINE64);
BOOL IMAGEAPI SymSetScopeFromInlineContext(HANDLE, ULONG64, ULONG);
BOOL IMAGEAPI SymEnumSymbolsEx(HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID, DWORD);
#endif
#ifdef __MINGW32__
#define SYMBOL_ID(symbol) ((symbol)->info)
#else
#define SYMBOL_ID(symbol) ((symbol)->Index)
#endif
#ifndef SYMENUM_OPTIONS_INLINE
#define SYMENUM_OPTIONS_DEFAULT 1
#define SYMENUM_OPTIONS_INLINE 2
#endif
#ifndef SYMFLAG_NULL
#define SYMFLAG_NULL 0x80000
#endif

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed (Win32 error %lu) at follow+%llu\n", \
            __FILE__, __LINE__, #expr, GetLastError(), (unsigned long long)(place - start)); \
    exit(1); \
} } while (0)

typedef int64_t (*binary)(int64_t, int64_t);
enum { TRAP = 0x100, LINES = 23 };
enum { TOTAL = 1, PART = 2, REST = 4 };
enum { CONSTANT = 1, REGISTER = 2, MEMORY = 4 };

typedef struct { int names; int64_t total, part, rest; } values;

static HANDLE process;
static DWORD64 base, start, end, place;
static binary follow;
static values want[LINES];
static int shown[LINES], suspended[2], stops, homes, steps, armed;
// Wine's DbgHelp files the constants of a lexical block under the module
// and has no SymEnumSymbolsEx.
static int wine;
static CONTEXT caller;

static void expect(int64_t x, int64_t y) {
    memset(want, 0, sizeof want);
    int64_t total = 42;
    want[3] = (values){TOTAL, total, 0, 0};
    want[21] = (values){PART, 0, total, 0};
    want[22] = (values){PART, 0, total * x, 0};
    total = total * x + x;
    want[4] = (values){TOTAL, total, 0, 0};
    int64_t rest = total;
    for (int64_t i = 1; i <= 32; ++i) rest += y ^ i;
    total ^= y;
    want[6] = (values){TOTAL, total, 0, 0};
    total += y - 2 * total;
    want[7] = (values){TOTAL, total, 0, 0};
    int low = total < 0 ? 8 : 10;
    want[low] = (values){TOTAL, total, 0, 0};
    total = total < 0 ? -total : total * 3;
    want[low + 1] = (values){TOTAL, total, 0, 0};
    want[12] = (values){TOTAL | REST, total, 0, rest};
}

// CodeView numbers the 64-bit registers from RAX.
static int64_t reg(const CONTEXT *ctx, ULONG number) {
    const DWORD64 all[] = {
        ctx->Rax, ctx->Rbx, ctx->Rcx, ctx->Rdx, ctx->Rsi, ctx->Rdi, ctx->Rbp, ctx->Rsp,
        ctx->R8, ctx->R9, ctx->R10, ctx->R11, ctx->R12, ctx->R13, ctx->R14, ctx->R15,
    };
    CHECK(number >= 328 && number < 344);
    return (int64_t)all[number - 328];
}

typedef struct { const CONTEXT *ctx; values found; } reader;

static BOOL CALLBACK variable(PSYMBOL_INFO symbol, ULONG size, PVOID user) {
    (void)size;
    reader *out = user;
    int64_t value;
    int home;
    // A variable of an inline frame is listed without a location outside
    // its ranges. Wine gives it the register -1 there.
    if (symbol->Flags & SYMFLAG_NULL || symbol->Register == (ULONG)-1) return TRUE;
    if (symbol->Flags & SYMFLAG_CONSTANT) {
        // SYMBOL_INFO has a Value only for constants outside functions.
        VARIANT constant = {0};
        CHECK(SymGetTypeInfo(process, symbol->ModBase, SYMBOL_ID(symbol), TI_GET_VALUE, &constant));
        CHECK(V_VT(&constant) == VT_I2);
        value = V_I2(&constant);
        home = CONSTANT;
    } else if (symbol->Flags & SYMFLAG_REGREL) {
        value = *(const int64_t *)(intptr_t)(reg(out->ctx, symbol->Register) + (int64_t)symbol->Address);
        home = MEMORY;
    } else {
        CHECK(symbol->Flags & SYMFLAG_REGISTER);
        value = reg(out->ctx, symbol->Register);
        home = REGISTER;
    }
    int name = !strcmp(symbol->Name, "total") ? TOTAL : !strcmp(symbol->Name, "part") ? PART : REST;
    CHECK(name != REST || !strcmp(symbol->Name, "rest"));
    CHECK(!(out->found.names & name)); // One home at a time.
    out->found.names |= name;
    *(name == TOTAL ? &out->found.total : name == PART ? &out->found.part : &out->found.rest) = value;
    if (name == TOTAL) homes |= home;
    return TRUE;
}

static int same(const values *a, const values *b) {
    return a->names == b->names && a->total == b->total && a->part == b->part && a->rest == b->rest;
}

static void show(const char *label, const values *v) {
    fprintf(stderr, "%s: names %d, total %lld, part %lld, rest %lld\n", label, v->names,
            (long long)v->total, (long long)v->part, (long long)v->rest);
}

// The source line at an address, after checking the visible variables there.
static DWORD inspect(const CONTEXT *ctx, DWORD64 pc, int *visible) {
    DWORD depth = SymAddrIncludeInlineTrace(process, pc);
    CHECK(depth <= 1);
    IMAGEHLP_LINE64 line = {0};
    line.SizeOfStruct = sizeof line;
    SYMBOL_INFO_PACKAGE symbol = {0};
    symbol.si.SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol.si.MaxNameLen = MAX_SYM_NAME;
    DWORD delta;
    DWORD64 offset;
    if (depth) {
        DWORD context, index;
        CHECK(SymQueryInlineTrace(process, pc, 0, pc, pc, &context, &index));
        CHECK(SymFromInlineContext(process, pc, context, &offset, &symbol.si));
        CHECK(SymGetLineFromInlineContext(process, pc, context, base, &delta, &line));
        CHECK(SymSetScopeFromInlineContext(process, pc, context));
    } else {
        CHECK(SymFromAddr(process, pc, &offset, &symbol.si));
        // The prologue before the first statement has no line.
        if (!SymGetLineFromAddr64(process, pc, &delta, &line)) line.LineNumber = 0;
        IMAGEHLP_STACK_FRAME frame = {0};
        frame.InstructionOffset = pc;
        // Setting the same scope twice is reported as a failure.
        CHECK(SymSetContext(process, &frame, NULL) || GetLastError() == ERROR_SUCCESS);
    }
    CHECK(!strcmp(symbol.si.Name, depth ? "mix" : "follow"));
    CHECK(line.LineNumber < LINES);
    CHECK(!line.LineNumber || strstr(line.FileName, "value_trace.c"));
    CHECK((line.LineNumber > 20) == (depth == 1));
    reader out = {ctx, {0}};
    // Without the option, Microsoft's DbgHelp leaves out inline frames.
    CHECK(wine ? SymEnumSymbols(process, 0, "*", variable, &out)
               : SymEnumSymbolsEx(process, 0, "*", variable, &out,
                                  SYMENUM_OPTIONS_DEFAULT | SYMENUM_OPTIONS_INLINE));
    *visible = out.found.names != 0;
    if (*visible && !same(&out.found, &want[line.LineNumber])) {
        fprintf(stderr, "line %lu\n", line.LineNumber);
        show("expected", &want[line.LineNumber]);
        show("found", &out.found);
        CHECK(!"the variables match");
    }
    return line.LineNumber;
}

static void unwind(CONTEXT *ctx, DWORD64 function) {
    DWORD64 image, frame;
    PVOID handler;
    PRUNTIME_FUNCTION row = RtlLookupFunctionEntry(ctx->Rip, &image, NULL);
    CHECK(row && image + row->BeginAddress == function);
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx->Rip, row, ctx, &handler, &frame, NULL);
}

// The caller's view of these holds at every instruction, including the
// prologue and the epilogue.
static void kept(const CONTEXT *now) {
    CHECK(now->Rip == caller.Rip && now->Rsp == caller.Rsp && now->Rbp == caller.Rbp);
    CHECK(now->Rbx == caller.Rbx && now->Rsi == caller.Rsi && now->Rdi == caller.Rdi);
    CHECK(now->R12 == caller.R12 && now->R13 == caller.R13);
    CHECK(now->R14 == caller.R14 && now->R15 == caller.R15);
    CHECK(!memcmp(&now->Xmm6, &caller.Xmm6, 10 * sizeof(M128A)));
}

static LONG CALLBACK step(PEXCEPTION_POINTERS info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT *ctx = info->ContextRecord;
    place = ctx->Rip;
    if (ctx->Rip < start || ctx->Rip >= end) {
        // Skip the callee, which arms the flag again before it returns.
        ctx->EFlags = armed ? ctx->EFlags | TRAP : ctx->EFlags & ~(DWORD)TRAP;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    armed = 0;
    CONTEXT outer = *ctx;
    unwind(&outer, start);
    if (ctx->Rip == start) {
        caller = outer;
        CHECK(caller.Rip == *(const DWORD64 *)(uintptr_t)ctx->Rsp && caller.Rsp == ctx->Rsp + 8);
    }
    kept(&outer);
    int visible;
    DWORD line = inspect(ctx, ctx->Rip, &visible);
    if (visible) ++shown[line];
    ++steps;
    ctx->EFlags |= TRAP;
    return EXCEPTION_CONTINUE_EXECUTION;
}

#define ARM() do { armed = 1; \
    __asm__ volatile("pushfq\n\torq $0x100, (%%rsp)\n\tpopfq" ::: "cc", "memory"); \
} while (0)

// Read the suspended function from its callee, which has overwritten every
// preserved register by now.
__declspec(noinline) static void trace_stop(DWORD64 callee) {
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    unwind(&ctx, (DWORD64)(uintptr_t)&trace_stop);
    unwind(&ctx, callee);
    place = ctx.Rip;
    CHECK(ctx.Rip > start && ctx.Rip < end);
    int visible;
    CHECK(stops < 2);
    suspended[stops++] = (int)inspect(&ctx, ctx.Rip - 1, &visible);
    CHECK(visible);
    unwind(&ctx, start);
    kept(&ctx);
}

__declspec(dllexport) __declspec(noinline) int64_t probe(int64_t total, int64_t rest) {
    __asm__ volatile(
        "mov $-1, %%rbx\n\tmov $-1, %%rsi\n\tmov $-1, %%rdi\n\t"
        "mov $-1, %%r12\n\tmov $-1, %%r13\n\tmov $-1, %%r14\n\tmov $-1, %%r15\n\t"
        "pcmpeqd %%xmm6, %%xmm6\n\tpcmpeqd %%xmm7, %%xmm7\n\tpcmpeqd %%xmm8, %%xmm8\n\t"
        "pcmpeqd %%xmm9, %%xmm9\n\tpcmpeqd %%xmm10, %%xmm10\n\tpcmpeqd %%xmm11, %%xmm11\n\t"
        "pcmpeqd %%xmm12, %%xmm12\n\tpcmpeqd %%xmm13, %%xmm13\n\tpcmpeqd %%xmm14, %%xmm14\n\t"
        "pcmpeqd %%xmm15, %%xmm15"
        ::: "rbx", "rsi", "rdi", "r12", "r13", "r14", "r15", "xmm6", "xmm7", "xmm8", "xmm9",
            "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
    trace_stop((DWORD64)(uintptr_t)&probe);
    ARM();
    return rest - 2 * total;
}

static int64_t result(int64_t x, int64_t y) {
    expect(x, y);
    return want[12].rest - 2 * want[12].total + want[12].total + want[12].rest;
}

__declspec(noinline) static int trace(int64_t x, int64_t y) {
    int64_t answer = result(x, y);
    memset(shown, 0, sizeof shown);
    steps = stops = homes = 0;
    ARM();
    int64_t value = follow(x, y);
    CHECK(value == answer);
    for (int line = 1; line < LINES; ++line) {
        // A stop covers one marker. The variables of a statement with a call
        // stay visible until the call returns.
        int calls = line == 6 || line == 12;
        if (line == 3 && wine) continue;
        CHECK(want[line].names ? calls ? shown[line] > 2 : shown[line] == 1 : !shown[line]);
    }
    CHECK(stops == 2 && suspended[0] == 6 && suspended[1] == 12);
    CHECK(homes == (REGISTER | MEMORY | (wine ? 0 : CONSTANT)));
    return steps;
}

int main(void) {
    HMODULE dll = LoadLibraryA(".\\target\\armature-trace.dll");
    CHECK(dll);
    follow = (binary)(void *)GetProcAddress(dll, "follow");
    CHECK(follow);
    start = (DWORD64)(uintptr_t)follow;
    DWORD64 image;
    PRUNTIME_FUNCTION row = RtlLookupFunctionEntry(start, &image, NULL);
    CHECK(row && image + row->BeginAddress == start);
    end = image + row->EndAddress;
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(dll, path, MAX_PATH);
    CHECK(length && length < MAX_PATH);
    wine = !memcmp((const char *)GetModuleHandleA("dbghelp.dll") + 64, "Wine builtin DLL", 16);
    process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_EXACT_SYMBOLS |
                  SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    CHECK(SymInitialize(process, ".\\target", FALSE));
    base = (DWORD64)(uintptr_t)dll;
    CHECK(SymLoadModuleEx(process, NULL, path, NULL, base, 0, NULL, 0) == base);
    CHECK(AddVectoredExceptionHandler(1, step));
    int grown = trace(3, 5), flipped = trace(-4, 9);
    CHECK(SymCleanup(process));
    printf("DbgHelp followed one value through %d and %d instructions\n", grown, flipped);
    return 0;
}
