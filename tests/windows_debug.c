// Query the actual cross-linked image and matching PDB using Windows DbgHelp.
#include <windows.h>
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
#endif

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed (Win32 error %lu)\n", \
            __FILE__, __LINE__, #expr, GetLastError()); \
    exit(1); \
} } while (0)

static HANDLE process;
static DWORD64 base;

static void check_line(IMAGEHLP_LINE64 *line, const char *file, DWORD number) {
    CHECK(line->FileName);
    printf("  %s:%lu\n", line->FileName, line->LineNumber);
    CHECK(strstr(line->FileName, file) && line->LineNumber == number);
}

static void physical(DWORD64 pc, const char *name, const char *file, DWORD number) {
    SYMBOL_INFO_PACKAGE symbol = {0};
    symbol.si.SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol.si.MaxNameLen = MAX_SYM_NAME;
    DWORD64 offset;
    CHECK(SymFromAddr(process, pc, &offset, &symbol.si));
    printf("%s+%llu\n", symbol.si.Name, (unsigned long long)offset);
    CHECK(symbol.si.ModBase == base && !strcmp(symbol.si.Name, name));
    IMAGEHLP_LINE64 line = {0};
    line.SizeOfStruct = sizeof(line);
    DWORD delta;
    CHECK(SymGetLineFromAddr64(process, pc, &delta, &line));
    check_line(&line, file, number);
}

// Query each address independently. DbgHelp numbers contexts from the
// innermost call outwards, with the physical procedure outside that list.
static void inlined(DWORD64 pc, DWORD depth, DWORD inner, DWORD outer) {
    DWORD count = SymAddrIncludeInlineTrace(process, pc);
    printf("RVA %llx has %lu inline frames\n", (unsigned long long)(pc - base), count);
    CHECK(count == depth);
    if (!count) return;
    DWORD context, index;
    CHECK(SymQueryInlineTrace(process, pc, 0, pc, pc, &context, &index));
    for (DWORD i = 0; i < count; ++i) {
        SYMBOL_INFO_PACKAGE symbol = {0};
        symbol.si.SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol.si.MaxNameLen = MAX_SYM_NAME;
        DWORD64 offset;
        CHECK(SymFromInlineContext(process, pc, context + i, &offset, &symbol.si));
        int nested = i + 1 < count;
        printf("  %s\n", symbol.si.Name);
        CHECK(!strcmp(symbol.si.Name, nested ? "accumulate" : "combine"));
        IMAGEHLP_LINE64 line = {0};
        line.SizeOfStruct = sizeof(line);
        DWORD delta;
        CHECK(SymGetLineFromInlineContext(process, pc, context + i, base, &delta, &line));
        check_line(&line, "windows_inline.coil", nested ? inner : outer);
    }
}

typedef int64_t (*unary)(int64_t);
typedef int64_t (*five)(int64_t, int64_t, int64_t, int64_t, int64_t);

int main(void) {
    HMODULE dll = LoadLibraryA(".\\target\\armature-debug.dll");
    CHECK(dll);
    unary twice = (unary)GetProcAddress(dll, "double_input");
    five sum = (five)GetProcAddress(dll, "sum_fifth");
    CHECK(twice && sum);
    CHECK(twice(21) == 42 && twice(-4) == -8);
    CHECK(sum(40, 1, 2, 3, 9) == 42);
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(dll, path, MAX_PATH);
    CHECK(length && length < MAX_PATH);
    process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_EXACT_SYMBOLS |
                  SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    CHECK(SymInitialize(process, ".\\target", FALSE));
    base = (DWORD64)(uintptr_t)dll;
    CHECK(SymLoadModuleEx(process, NULL, path, NULL, base, 0, NULL, 0) == base);
    DWORD64 start = (DWORD64)(uintptr_t)twice;
    physical((DWORD64)(uintptr_t)sum + 18, "sum_fifth", "windows_locals.coil", 3);
    physical(start, "double_input", "windows_inline.coil", 2);
    physical(start + 18, "double_input", "windows_inline.coil", 4);
    inlined(start, 0, 0, 0);
    inlined(start + 3, 1, 0, 5);
    inlined(start + 7, 2, 8, 6);
    inlined(start + 10, 2, 9, 6);
    inlined(start + 14, 1, 0, 7);
    inlined(start + 18, 0, 0, 0);
    CHECK(SymCleanup(process));
    CHECK(FreeLibrary(dll));
    puts("Win64 calls, DbgHelp PDB lookup and inline source lines passed");
    return 0;
}
