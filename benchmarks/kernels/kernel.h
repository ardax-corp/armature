// The C form of each kernel in testing/kernels. It gives the expected result
// and shows what GCC and Clang make of the same loop. A conditional value
// (?:) is a `Select` in the graph and an `if` statement is a branch. Names
// follow the graphs. `run_NAME` has the contract of `run` there.
#include <stdint.h>

typedef int64_t I;
typedef uint64_t U;
typedef uint32_t W;
typedef uint8_t B;
typedef float F;

// Callers must not learn anything about a kernel, nor the other way round.
#ifdef __clang__
#define KERNEL __attribute__((noinline))
#else
#define KERNEL __attribute__((noipa))
#endif
#define RUN(name) U run_##name(char *data, I n); U run_##name(char *data, I n)
#define AT(type, offset) ((type *)(data + (offset)))

static inline W bits(F x) {
    W word;
    __builtin_memcpy(&word, &x, 4);
    return word;
}
