// Freestanding C oracle for the typed calls. The fixed float and Bool stay
// narrow. Their repeated variadic copies must arrive as double and int.
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

typedef int64_t Probe(float, bool, int, ...);
typedef int64_t Wrapper(Probe *, float, bool, int, int64_t, double);
extern Wrapper var_direct, var_indirect;
extern int64_t var_empty(int);
extern int64_t var_word(int, int64_t);

static int calls;
static int64_t expected_word;
static double expected_double;
static float expected_float;
static bool expected_bool;
static int expected_tag;

static int64_t check(float f, bool b, int tag, va_list ap, int64_t result) {
    ++calls;
    if (f != expected_float || b != expected_bool || tag != expected_tag) return 0;
    for (int i = 0; i < 4; ++i) {
        if (va_arg(ap, double) != expected_float || va_arg(ap, int) != (int)expected_bool ||
            va_arg(ap, int64_t) != expected_word || va_arg(ap, double) != expected_double ||
            va_arg(ap, int) != expected_tag) return 0;
    }
    return result;
}

int64_t var_probe(float f, bool b, int tag, ...) {
    va_list ap;
    va_start(ap, tag);
    int64_t result = check(f, b, tag, ap, 17);
    va_end(ap);
    return result;
}

static int64_t alternate(float f, bool b, int tag, ...) {
    va_list ap;
    va_start(ap, tag);
    int64_t result = check(f, b, tag, ap, 29);
    va_end(ap);
    return result;
}

int64_t var_count(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int64_t result = n == 0 ? 71 : n == 1 ? va_arg(ap, int64_t) : 0;
    va_end(ap);
    return result;
}

int main(void) {
    if (var_empty(0) != 71 || var_word(1, INT64_MIN) != INT64_MIN) return 1;
    for (int i = 0; i < 2; ++i) {
        expected_float = i ? -3.25f : 9.75f;
        expected_bool = i != 0;
        expected_tag = i ? INT32_MAX : INT32_MIN;
        expected_word = i ? INT64_MAX : INT64_MIN;
        expected_double = i ? 0x1.0000000000001p0 : -1.5;
        Wrapper *paths[] = {var_direct, var_indirect, var_indirect};
        for (int j = 0; j < 3; ++j) {
            calls = 0;
            int64_t result = paths[j](j == 1 ? var_probe : alternate, expected_float,
                                     expected_bool, expected_tag, expected_word, expected_double);
            if (calls != 1 || result != (expected_word ^ (j == 2 ? 29 : 17))) return 2 + j;
        }
    }
    return 0;
}
