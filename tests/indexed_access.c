#include <stdint.h>
#include <string.h>

#define DECL(name, type) \
    extern type read_##name(void *, int64_t); \
    extern type write_##name(void *, int64_t, type)

DECL(flag, _Bool);
DECL(byte, int64_t);
DECL(half, int32_t);
DECL(tag, uint32_t);
DECL(count, uint64_t);
DECL(int, uint32_t);
DECL(word, uint64_t);
DECL(float, float);
DECL(double, double);
DECL(record, uint64_t);
DECL(field, double);
DECL(far, float);
DECL(wide, uint64_t);
extern uint64_t write_pressure(const uint64_t *);

static _Alignas(16) unsigned char memory[16384], expected[16384];

// Check every byte after each store. A load from the same bogus address
// could otherwise hide a wrong scale or a lost displacement.
#define CHECK(name, scale, off, storage, input, stored, loaded) do { \
    storage cell = (storage)(input); \
    memcpy(expected + (8192 + index * (scale) + (off)), &cell, sizeof cell); \
    if (write_##name(base, index, input) != (stored)) return __LINE__; \
    if (memcmp(memory, expected, sizeof memory) != 0) return __LINE__; \
    if (read_##name(base, index) != (loaded)) return __LINE__; \
} while (0)

int main(void) {
    void *base = memory + 8192;
    memset(memory, 0xa5, sizeof memory);
    memset(expected, 0xa5, sizeof expected);
    for (int64_t index = -131; index <= 131; ++index) {
        int64_t b = 0x7654321080LL + index;
        int32_t h = 0x12348000 + (int32_t)index;
        uint32_t tag = (uint32_t)b;
        uint64_t count = 0xfeed123400008000ULL + (uint64_t)index;
        uint32_t i = 0x80000101U ^ tag;
        uint64_t w = 0x9182736455aa1122ULL ^ (uint64_t)index;
        uint64_t live = w ^ (uintptr_t)base ^ (uint64_t)index;
        float f = (float)index * 0.25f + 0.125f;
        double d = (double)index * 0.25 + 0x1p-34;

        _Bool flag = (index & 1) != 0;
        CHECK(flag, 1, 0, uint8_t, flag, flag, flag);
        CHECK(byte, 1, 0, uint8_t, b, b, ((b & 255) ^ 128) - 128);
        CHECK(half, 2, 0, uint16_t, h, h, ((h & 65535) ^ 32768) - 32768);
        CHECK(tag, 8, 127, uint8_t, tag, tag, tag & 255);
        CHECK(count, 4, -128, uint16_t, count, count, count & 65535);
        CHECK(int, 4, 0, uint32_t, i, i, i);
        CHECK(word, 8, 0, uint64_t, w, live, live);
        CHECK(float, 4, 0, float, f, f, f);
        CHECK(double, 8, 0, double, d, d, d);
        CHECK(record, 8, 128, uint64_t, w, live, live);
        CHECK(field, 8, -136, double, d, d, d);
        CHECK(far, 4, 4096, float, f, f, f);
        CHECK(wide, 16, -4096, uint64_t, w, live, live);

        uint64_t args[43], sum = w ^ (uintptr_t)args;
        for (unsigned j = 0; j < 40; ++j) {
            args[j] = w ^ j;
            sum += args[j];
        }
        args[40] = (uintptr_t)base;
        args[41] = (uint64_t)index;
        args[42] = w;
        memcpy(expected + (8192 + index * 8 + 8), &w, sizeof w);
        if (write_pressure(args) != sum) return __LINE__;
        if (memcmp(memory, expected, sizeof memory) != 0) return __LINE__;
    }
    return 0;
}
