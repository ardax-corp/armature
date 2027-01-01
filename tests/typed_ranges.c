// Random chains of checked and wrapping operations in one block. Interval
// proofs may remove checks along a chain. The compiled functions must still
// return the same value or the same first failure as this interpreter.
#include "armature.h"
#include "linux_jit.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

enum { FUNCTIONS = 64, PARAMS = 3, STEPS = 24, INPUTS = 48 };
typedef struct { int64_t low, reason; } Status;
typedef Status (*Entry)(int64_t, int64_t, int64_t);

// op is a typed opcode. checked selects ARM_CHECKED. wide is the I64 result.
typedef struct { int64_t op, a, b, c; int checked, wide; } Step;

static uint64_t seed;
static uint64_t next(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static int64_t literal(int wide) {
    static const int64_t edges[] = {
        0, 1, -1, 2, 3, 7, 31, 32, 63, 64, 77, 150, 255, 256, 4095, 65535, -256, -8,
        INT32_MAX, INT32_MIN, 1LL << 30, 1LL << 31, 3037000499LL, 1LL << 62, INT64_MAX, INT64_MIN,
    };
    int64_t n = next() % 8 ? edges[next() % (sizeof edges / sizeof edges[0])] : (int64_t)next();
    return wide ? n : (int32_t)n;
}

static int pick(const int *wide, int count, int want) {
    for (;;) {
        // Prefer recent values to build long chains.
        int id = next() % 2 && count > 4 ? count - 1 - (int)(next() % 4) : (int)(next() % count);
        if (wide[id] == want) return id;
    }
}

static void generate(Step *steps, int *wide) {
    static const int checked[] = {ARM_ADD, ARM_SUB, ARM_MUL, ARM_SDIV, ARM_SREM, ARM_SHL, ARM_ASHR, ARM_BOUNDS};
    static const int wrapping[] = {ARM_AND, ARM_AND, ARM_AND, ARM_OR, ARM_XOR, ARM_ADD, ARM_SUB, ARM_MUL,
                                   ARM_ASHR, ARM_LSHR, ARM_SHL, ARM_SREM, ARM_SDIV};
    int count = 0;
    while (count < PARAMS) wide[count++] = 1;
    for (int i = 0; i < STEPS; ++i) {
        Step s = {0};
        s.wide = 1;
        // Two literals and one value of each width come first.
        unsigned kind = i < 2 ? 0 : i == 2 ? 2 : next() % 16;
        if (kind < 3 && i != 2) {
            s.op = ARM_CONST;
            s.wide = i == 0 ? 0 : i == 1 ? 1 : (int)(next() % 2);
            s.a = literal(s.wide);
        } else if (kind == 2) {
            s.op = ARM_TRUNC;
            s.wide = 0;
            s.a = pick(wide, count, 1);
        } else if (kind == 3) {
            s.op = next() % 2 ? ARM_SEXT : ARM_ZEXT;
            s.a = pick(wide, count, 0);
        } else if (kind == 4) {
            s.op = ARM_SELECT;
            s.wide = next() % 2;
            s.a = pick(wide, count, 0);
            s.b = pick(wide, count, s.wide);
            s.c = pick(wide, count, s.wide);
        } else {
            s.checked = kind < 11;
            s.op = s.checked ? checked[next() % 8] : wrapping[next() % 13];
            s.wide = s.op == ARM_BOUNDS || next() % 4 != 0;
            s.a = pick(wide, count, s.wide);
            s.b = pick(wide, count, s.wide);
        }
        steps[i] = s;
        wide[count++] = s.wide;
    }
}

// Armature's ordinary operations are total. Shift counts use the low bits.
static int64_t total(int64_t op, int64_t a, int64_t b, int wide) {
    int bits = wide ? 64 : 32;
    uint64_t x = wide ? (uint64_t)a : (uint32_t)a, y = (uint64_t)b, r;
    switch (op) {
    case ARM_ADD: r = x + y; break;
    case ARM_SUB: r = x - y; break;
    case ARM_MUL: r = x * y; break;
    case ARM_AND: r = x & y; break;
    case ARM_OR: r = x | y; break;
    case ARM_XOR: r = x ^ y; break;
    case ARM_SHL: r = x << (y & (bits - 1)); break;
    case ARM_LSHR: r = x >> (y & (bits - 1)); break;
    case ARM_ASHR: r = (uint64_t)(a >> (y & (bits - 1))); break;
    case ARM_SDIV: r = b == 0 ? UINT64_MAX : b == -1 ? 0 - x : (uint64_t)(a / b); break;
    case ARM_SREM: r = b == 0 ? (uint64_t)a : b == -1 ? 0 : (uint64_t)(a % b); break;
    default: abort();
    }
    return wide ? (int64_t)r : (int32_t)r;
}

static int64_t failure(int64_t op, int64_t a, int64_t b, int wide) {
    int64_t r, min = wide ? INT64_MIN : INT32_MIN, max = wide ? INT64_MAX : INT32_MAX;
    int overflow = 0;
    switch (op) {
    case ARM_ADD: overflow = __builtin_add_overflow(a, b, &r); break;
    case ARM_SUB: overflow = __builtin_sub_overflow(a, b, &r); break;
    case ARM_MUL: overflow = __builtin_mul_overflow(a, b, &r); break;
    case ARM_SDIV: return b == 0 ? 2 : a == min && b == -1;
    case ARM_SREM: return b == 0 ? 2 : 0;
    case ARM_BOUNDS: return (uint64_t)a >= (uint64_t)b ? 5 : 0;
    default: return b < 0 || b >= (wide ? 64 : 32) ? 4 : 0;
    }
    return overflow || r < min || r > max;
}

static Status interpret(const Step *steps, const int64_t *input) {
    int64_t v[PARAMS + STEPS];
    int n = 0;
    for (; n < PARAMS; ++n) v[n] = input[n];
    for (int i = 0; i < STEPS; ++i, ++n) {
        const Step *s = steps + i;
        switch (s->op) {
        case ARM_CONST: v[n] = s->a; break;
        case ARM_TRUNC: v[n] = (int32_t)v[s->a]; break;
        case ARM_SEXT: v[n] = v[s->a]; break;
        case ARM_ZEXT: v[n] = (uint32_t)v[s->a]; break;
        case ARM_SELECT: v[n] = v[s->a] ? v[s->b] : v[s->c]; break;
        default:
            if (s->checked) {
                int64_t reason = failure(s->op, v[s->a], v[s->b], s->wide);
                if (reason) return (Status){1000 + i, reason};
            }
            v[n] = s->op == ARM_BOUNDS ? v[s->a] : total(s->op, v[s->a], v[s->b], s->wide);
        }
    }
    int64_t sum = 0;
    for (int i = 0; i < n; ++i) sum = (int64_t)((uint64_t)sum * 31 + (uint64_t)v[i]);
    return (Status){sum, 0};
}

static int64_t words[1 << 18];
static int64_t at;
static void word(int64_t n) {
    assert(at < (int64_t)(sizeof words / sizeof words[0]));
    words[at++] = n;
}

static void encode(const Step *steps, const int *wide) {
    word(1);
    int64_t *count = &words[at];
    word(0);
    int64_t id = PARAMS;
#define NODE(...) do { \
        const int64_t list[] = {__VA_ARGS__}; \
        for (size_t k = 0; k < sizeof list / sizeof list[0]; ++k) word(list[k]); \
        ++id; \
    } while (0)
    for (int i = 0; i < STEPS; ++i) {
        const Step *s = steps + i;
        if (s->op == ARM_CONST) NODE(ARM_CONST, s->wide ? ARM_I64 : ARM_I32, s->a);
        else if (s->op == ARM_SELECT) NODE(ARM_SELECT, s->a, s->b, s->c);
        else if (s->op == ARM_TRUNC || s->op == ARM_SEXT || s->op == ARM_ZEXT) NODE(s->op, s->a);
        else if (s->checked) NODE(ARM_CHECKED, s->op, s->a, s->b, 1000 + i, ARM_GUARD_STATUS);
        else NODE(s->op, s->a, s->b);
    }
    // Use every value, so that none of them is dead.
    int values = (int)id;
    int64_t factor = id;
    NODE(ARM_CONST, ARM_I64, 31);
    int64_t sum = id;
    NODE(ARM_CONST, ARM_I64, 0);
    for (int i = 0; i < values; ++i) {
        int64_t value = i;
        if (!wide[i]) {
            value = id;
            NODE(ARM_SEXT, i);
        }
        int64_t product = id;
        NODE(ARM_MUL, sum, factor);
        sum = id;
        NODE(ARM_ADD, product, value);
    }
    int64_t zero = id;
    NODE(ARM_CONST, ARM_I64, 0);
    int64_t pair = id;
    NODE(ARM_MAKE_PAIR, sum, zero);
    *count = id - PARAMS;
    word(ARM_RETURN);
    word(pair);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    unsigned first = (unsigned)atoi(argv[1]), rounds = (unsigned)atoi(argv[2]);
    int64_t page = armature_jit_page(), failures = 0, returns = 0;
    assert(page > 0);
    char names[FUNCTIONS * 8], *p = names;
    for (int f = 0; f < FUNCTIONS; ++f) p += sprintf(p, f ? ",f%d" : "f%d", f);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    for (unsigned round = first; round < first + rounds; ++round) {
        static Step steps[FUNCTIONS][STEPS];
        static int wide[FUNCTIONS][PARAMS + STEPS];
        seed = 0x9e3779b97f4a7c15u * (round + 1);
        at = 0;
        const int64_t head[] = {
            0x41524d54, 1, 28,
            ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_PAIRS | ARM_FEATURE_CHECKED | ARM_FEATURE_BOUNDS |
                ARM_FEATURE_I128 | ARM_FEATURE_CHECKED_WIDTHS | ARM_FEATURE_SELECT | ARM_FEATURE_GUARD_STATUS,
            0, FUNCTIONS, 0,
        };
        for (size_t i = 0; i < sizeof head / sizeof head[0]; ++i) word(head[i]);
        for (int f = 0; f < FUNCTIONS; ++f) {
            const int64_t signature[] = {ARM_PAIR(ARM_I64, ARM_I64), PARAMS, ARM_I64, ARM_I64, ARM_I64};
            for (size_t i = 0; i < sizeof signature / sizeof signature[0]; ++i) word(signature[i]);
        }
        for (int f = 0; f < FUNCTIONS; ++f) {
            generate(steps[f], wide[f]);
            encode(steps[f], wide[f]);
        }
        for (int flags = 0; flags < 2; ++flags) {
            coil_handle result = armature_compile_typed_group_v1("x86_64", names, words, at, flags);
            assert(result);
            int64_t bytes = armature_size_v1(result);
            if (bytes <= 0) {
                const char *error = armature_error_v1(result);
                fprintf(stderr, "round %u: %s\n", round, error ? error : "compilation failed");
                return 1;
            }
            int64_t size = (bytes + page - 1) & -page, base = armature_jit_reserve(size);
            assert(base > 0);
            assert(armature_copy_v1(result, (void *)(uintptr_t)base, bytes) == bytes);
            assert(armature_jit_publish(base, size, size, size) == 0);
            for (int f = 0; f < FUNCTIONS; ++f) {
                Entry run = (Entry)(uintptr_t)(base + armature_entry_offset_v1(result, f));
                for (int i = 0; i < INPUTS; ++i) {
                    int64_t input[PARAMS];
                    for (int k = 0; k < PARAMS; ++k) input[k] = literal(1);
                    Status want = interpret(steps[f], input), got = run(input[0], input[1], input[2]);
                    if (want.reason) ++failures; else ++returns;
                    if (got.low != want.low || got.reason != want.reason) {
                        fprintf(stderr, "round %u function %d flags %d: (%lld, %lld, %lld) gave (%lld, %lld), "
                                "expected (%lld, %lld)\n", round, f, flags, (long long)input[0],
                                (long long)input[1], (long long)input[2], (long long)got.low,
                                (long long)got.reason, (long long)want.low, (long long)want.reason);
                        return 1;
                    }
                }
            }
            assert(armature_jit_release(base, size) == 0);
            coil_handle_release(result);
        }
    }
    coil_runtime_free(runtime);
    assert(failures > 0 && returns > 0);
    printf("%u groups of checked chains match (%lld returns, %lld failures)\n", rounds,
           (long long)returns, (long long)failures);
    return 0;
}
