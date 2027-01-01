// Compare the native C compiler's argument placement with both Armature paths.
#include <limits.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    double first;
    int small;
    double second;
    long long large;
} Record;
_Static_assert(sizeof(Record) == 32 && offsetof(Record, small) == 8 &&
               offsetof(Record, second) == 16 && offsetof(Record, large) == 24, "record layout");

typedef int Print(char *, size_t, const char *, ...);
typedef int Format(char *, size_t, const char *, const Record *, Print *);
extern Format format_direct, format_indirect;

static int forwards;
static int forward(char *out, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int result = vsnprintf(out, size, fmt, ap);
    va_end(ap);
    ++forwards;
    return result;
}

#define FIELD "%.2f:%d:%.2f:%lld;"
#define ARGS(i) r[i].first, r[i].small, r[i].second, r[i].large

static int check(const Record *r, size_t limit) {
    const char fmt[] = FIELD FIELD FIELD FIELD FIELD FIELD;
    char expected[512], actual[512];
    memset(expected, 0x55, sizeof expected);
    int n = snprintf(expected, limit, fmt, ARGS(0), ARGS(1), ARGS(2), ARGS(3), ARGS(4), ARGS(5));
    if (n < 0 || (size_t)n >= sizeof expected) return 1;
    // Different pointers detect a direct call accidentally using the pointer
    // parameter or an indirect call accidentally hardwired to snprintf.
    for (int i = 0; i < 3; ++i) {
        memset(actual, 0x55, sizeof actual);
        forwards = 0;
        Format *fn = i == 0 ? format_direct : format_indirect;
        int result = fn(actual, limit, fmt, r, i == 1 ? snprintf : forward);
        if (result != n || forwards != (i == 2) || memcmp(expected, actual, sizeof actual)) {
            fprintf(stderr, "variadic case %d at size %llu returned %d, expected %d\n", i, (unsigned long long)limit, result, n);
            return 2 + i;
        }
    }
    return 0;
}

#if defined(__linux__) && defined(__x86_64__)
// Read AL at entry, before even a C prologue can change the register.
typedef int ReadAL(int, ...);
extern ReadAL read_al;
__asm__(".text\n.globl read_al\nread_al:\nmovzbl %al, %eax\nret\n");
typedef int IntegerProbe(ReadAL *, int);
extern IntegerProbe probe_direct0, probe_indirect0;
typedef int Probe(ReadAL *, int, double);
extern Probe probe_direct3, probe_direct10;
extern Probe probe_indirect3, probe_indirect10;
#endif

int main(void) {
#if defined(__linux__) && defined(__x86_64__)
    if (probe_direct0(read_al, 42) || probe_indirect0(read_al, 42)) return 9;
    Probe *probes[] = {probe_direct3, probe_direct10, probe_indirect3, probe_indirect10};
    int expected[] = {3, 8};
    for (int i = 0; i < 4; ++i) {
        if (probes[i](read_al, 42, -1.5) != expected[i % 2]) return 10 + i;
    }
#endif
    Record r[] = {
        {-0.0, INT_MIN, 1.25, LLONG_MAX}, {-2.5, INT_MAX, 3.75, LLONG_MIN},
        {4.0, -3, -5.5, 123456789012345LL}, {6.5, 7, 7.25, -98765432109LL},
        {-8.75, 123456, 9.5, 4294967297LL}, {10.5, -777, -11.25, -9223372036854775807LL}
    };
    size_t limits[] = {512, 35, 1, 0};
    for (size_t i = 0; i < sizeof limits / sizeof limits[0]; ++i) {
        int status = check(r, limits[i]);
        if (status) return status;
    }
    return 0;
}
