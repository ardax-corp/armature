// Keep the owner live through a variadic call and release it exactly once.
#include <stdarg.h>
#include <stdint.h>

typedef struct { int64_t value; } Object;
typedef int64_t Probe(int, ...);
typedef int64_t Wrapper(Object *, Probe *, int, double);
extern Wrapper managed_direct, managed_indirect;

static Object object;
static unsigned step, errors;
static int expected_tag;
static double expected_double;

int64_t read_value(Object *input) {
    if (input != &object || (step != 0 && step != 2)) ++errors;
    ++step;
    return object.value;
}

void release_value(Object *input) {
    if (input != &object || step != 3) ++errors;
    ++step;
    object.value = 0;
}

static void check(int tag, va_list args) {
    if (step != 1 || tag != expected_tag || va_arg(args, int64_t) != object.value ||
        va_arg(args, double) != expected_double) ++errors;
    ++step;
    object.value ^= 123;
}

int64_t inspect_value(int tag, ...) {
    va_list args;
    va_start(args, tag);
    check(tag, args);
    va_end(args);
    return 17;
}

static int64_t alternate(int tag, ...) {
    va_list args;
    va_start(args, tag);
    check(tag, args);
    va_end(args);
    return 29;
}

int main(void) {
    Wrapper *paths[] = {managed_direct, managed_indirect, managed_indirect};
    for (int i = 0; i < 3; ++i) {
        step = 0;
        object.value = i == 1 ? INT64_MAX : INT64_MIN;
        expected_tag = i == 1 ? INT32_MAX : INT32_MIN;
        expected_double = i == 1 ? -3.75 : 0x1.0000000000001p0;
        int64_t expected = object.value ^ 123 ^ (i == 2 ? 29 : 17);
        int64_t actual = paths[i](&object, i == 1 ? inspect_value : alternate,
                                  expected_tag, expected_double);
        if (actual != expected || errors || step != 4 || object.value != 0) return i + 1;
    }
    return 0;
}
