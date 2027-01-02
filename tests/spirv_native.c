/* What the operations of shaders mean for one thread that runs the
 * invocations of a workgroup in turn. Linked to the native reference. */
#include <stdint.h>

/* Set by tests/spirv_run.c. Lets the other invocations catch up. */
__attribute__((visibility("default"))) void (*next_invocation)(void);

void shader_barrier(void) { next_invocation(); }

#define CHANGE(name, bits, type, result)                     \
    type shader_##name##_##bits(type *p, type value) {       \
        type old = *p;                                       \
        *p = result;                                         \
        return old;                                          \
    }
#define WIDTH(bits, type, sign)                                                        \
    type shader_load_##bits(type *p) { return *p; }                                    \
    void shader_store_##bits(type *p, type value) { *p = value; }                      \
    type shader_replace_##bits(type *p, type expected, type value) {                   \
        type old = *p;                                                                 \
        if (old == expected) *p = value;                                               \
        return old;                                                                    \
    }                                                                                  \
    CHANGE(exchange, bits, type, value)                                                \
    CHANGE(add, bits, type, old + value)                                               \
    CHANGE(and, bits, type, old & value)                                               \
    CHANGE(or, bits, type, old | value)                                                \
    CHANGE(xor, bits, type, old ^ value)                                               \
    CHANGE(min_s, bits, type, (sign)old < (sign)value ? old : value)                   \
    CHANGE(min_u, bits, type, old < value ? old : value)                               \
    CHANGE(max_s, bits, type, (sign)old > (sign)value ? old : value)                   \
    CHANGE(max_u, bits, type, old > value ? old : value)

WIDTH(32, uint32_t, int32_t)
WIDTH(64, uint64_t, int64_t)
