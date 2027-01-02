// Each C file computes the same result as the workload of the same name in
// testing/cost_cases.coil. Functions stay separate where the graphs do.
#include <stdint.h>
#include <string.h>

typedef int64_t I;
typedef uint64_t U;
#define SEPARATE __attribute__((noinline))

U run(void *data, I count);
