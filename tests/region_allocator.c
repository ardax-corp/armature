// Exercise the generated allocator without a Coil runtime or target libc.
#include "../adapters/region.h"
typedef uintptr_t word;

enum { base = 72 / sizeof(word), limit = 16, capacity = base + limit };
_Static_assert(sizeof(word) == 8, "Coil native handles are 64 bits");
static const word guard = 0x5ca7a55a55a77ac5UL;
static word area[capacity + 2], args[limit];

static void poison(void) {
    for (word i = 0; i < capacity + 2; ++i) area[i] = guard;
}

typedef word *allocator(struct arm_region *, word, const word *, word, word);

static int rejects(allocator *allocate, word next, word end, word kind, const word *fields, word n) {
    struct arm_region a = {next, end};
    if (allocate(&a, kind, fields, n, 0) || a.next != next || a.end != end)
        return 0;
    for (word i = 0; i < capacity + 2; ++i)
        if (area[i] != guard) return 0;
    return 1;
}

static int refused(word next, word end, word kind, const word *fields, word n) {
    return rejects(arm_region_enum, next, end, kind, fields, n);
}

static int instances(word start, word end) {
    poison();
    if (arm_region_instance(0, 3, 0, 1, 0) ||
        !rejects(arm_region_instance, 0, end, 3, 0, 1) ||
        !rejects(arm_region_instance, start + 1, end, 3, 0, 1) ||
        !rejects(arm_region_instance, start, start - 8, 3, 0, 1) ||
        !rejects(arm_region_instance, UINTPTR_MAX - 127, UINTPTR_MAX, 3, 0, 5)) return 13;
    if (!rejects(arm_region_instance, start, end, 2, 0, 0) ||
        !rejects(arm_region_instance, start, end, 3, args, 0) ||
        !rejects(arm_region_instance, start, end, 3, args, 1) ||
        // Include the last guard word so space alone would allow 17 fields.
        !rejects(arm_region_instance, start, end + sizeof(word), 3, 0, limit + 1) ||
        !rejects(arm_region_instance, start, end, 3, 0, UINTPTR_MAX)) return 14;

    for (word n = 0; n <= limit; ++n) {
        // A wide instance owns a fixed-size tail at byte 56, identified
        // by capacity zero. Larger spills follow the 72-byte object.
        word size = n <= 4 ? base : n <= 8 ? 136 / sizeof(word) : base + n;
        word last = start + size * sizeof(word);
        word kinds = 0x99999999UL >> (2 * (limit - n));
        word type = 0x80000000UL | n;
        poison();
        if (!rejects(arm_region_instance, start, last - 1, 3, 0, n)) return 15;
        struct arm_region a = {start, last};
        word *p = arm_region_instance(&a, 3, 0, n, (kinds << 32) | type);
        if ((word)p != start || a.next != last || a.end != last) return 16;
        if (arm_region_instance(&a, 3, 0, 0, 0) || a.next != last || a.end != last) return 17;
        if (p[0] != 0xffffffff00000002UL || p[1] != type) return 18;
        if (n <= 4) {
            if (p[2] != ((kinds << 32) | (n << 8))) return 19;
            for (word i = 0; i < 4; ++i)
                if (p[3 + i]) return 20;
        } else {
            word *slots = p + (n <= 8 ? 56 / sizeof(word) : base);
            if (p[2] != 1 || p[3] != (word)slots || p[4] != n ||
                p[5] != (n <= 8 ? 0 : n) || (uint32_t)p[6] != kinds) return 21;
            for (word i = 0; i < n; ++i)
                if (slots[i]) return 22;
        }
        if (area[0] != guard) return 23;
        for (word i = size + 1; i < capacity + 2; ++i)
            if (area[i] != guard) return 24;
    }
    return 0;
}

static word value(word i) {
    return 0xfedcba9876543210UL ^ (0x123456789abcdefUL * i);
}

static int matches(const word *p, word tag, word n, word kinds) {
    if (p[0] != 0xffffffff00000003UL || p[1] != tag) return 0;
    if (n <= 4) {
        if (p[2] != ((kinds << 32) | (n << 8))) return 0;
        for (word i = n; i < 4; ++i)
            if (p[3 + i]) return 0;
    } else {
        if (p[2] != 1 || p[3] != (word)(p + base) || p[4] != n ||
            p[5] != n || (uint32_t)p[6] != kinds) return 0;
    }
    const word *slots = p + (n <= 4 ? 3 : base);
    for (word i = 0; i < n; ++i)
        if (slots[i] != value(i)) return 0;
    return 1;
}

int main(void) {
    word start = (word)(area + 1), end = start + capacity * sizeof(word);
    struct arm_region test = arm_region_init(area + 1, capacity * sizeof(word));
    if (test.next != start || test.end != end ||
        arm_region_init((void *)(start + 1), 8).next ||
        arm_region_init(area, UINTPTR_MAX).next ||
        arm_region_init(0, 8).next) return 12;
    poison();
    if (arm_region_enum(0, 2, args, 1, 0) ||
        !refused(0, end, 2, args, 1) || !refused(start + 1, end, 2, args, 1) ||
        !refused(start, end, 2, (const word *)((word)args + 1), 1) ||
        !refused(start, end, 2, 0, 1)) return 1;
    // A wrapping candidate end must never look like a small valid address.
    if (!refused(start, start - 8, 2, 0, 0) ||
        !refused(UINTPTR_MAX - 63, UINTPTR_MAX, 2, 0, 0) ||
        !refused(UINTPTR_MAX - 127, UINTPTR_MAX, 2, args, limit)) return 2;
    if (!refused(start, end, 3, args, 1) || !refused(start, end, 2, args, limit + 1) ||
        !refused(start, end, 2, args, UINTPTR_MAX)) return 3;

    for (word n = 0; n <= limit; ++n) {
        word size = base + (n <= 4 ? 0 : n);
        word last = start + size * sizeof(word);
        word kinds = 0xaaaaaaaaUL >> (2 * (limit - n));
        word tag = 0x80000000UL | n;
        const word *fields = n ? args : 0;
        for (word i = 0; i < n; ++i) args[i] = value(i);
        poison();
        if (!refused(start, last - 1, 2, fields, n)) return 4;
        struct arm_region a = {start, last};
        word *p = arm_region_enum(&a, 2, fields, n, (kinds << 32) | tag);
        if ((word)p != start || a.next != last || a.end != last) return 5;
        if (arm_region_enum(&a, 2, 0, 0, 0) || a.next != last || a.end != last) return 6;
        for (word i = 0; i < n; ++i) {
            if (args[i] != value(i)) return 7;
            args[i] = 0;
        }
        if (!matches(p, tag, n, kinds) || area[0] != guard) return 8;
        for (word i = size + 1; i < capacity + 2; ++i)
            if (area[i] != guard) return 9;
    }

    // Fill one arena exactly with adjacent inline and spilled objects.
    // Rewind onto dirty storage and verify inactive slots get cleared.
    struct arm_region a = {start, end};
    for (word i = 0; i < 7; ++i) args[i] = value(i);
    word *first = arm_region_enum(&a, 2, args, 4, (0x55UL << 32) | 1);
    word *second = arm_region_enum(&a, 2, args, 7, (0x1555UL << 32) | 2);
    if ((word)first != start || second != first + base || a.next != end ||
        !matches(first, 1, 4, 0x55) || !matches(second, 2, 7, 0x1555)) return 10;
    a.next = start;
    if (arm_region_enum(&a, 2, 0, 0, 0) != first || a.next != (word)second ||
        !matches(first, 0, 0, 0) || !matches(second, 2, 7, 0x1555) ||
        area[0] != guard || area[capacity + 1] != guard) return 11;
    return instances(start, end);
}
