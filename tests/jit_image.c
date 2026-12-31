// Test only examples/image.coil. Two static links identify this fixture's
// local GOT slots without duplicating the backend's instruction fixups.
#include "linux_jit.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int64_t Word;
typedef Word (*Step)(Word);
typedef Word (*Address)(void);
struct Layout {
    Word base, host, delta, ro, rw, size, entry, getter, step, counter, last;
};
#include "image_layout.h"

static Word delta_a, delta_b;
static Word scale_a(Word value) { delta_a += 7; return value * 3; }
static Word scale_b(Word value) { delta_b -= 5; return value * -2; }

static unsigned char *read_image(const char *name) {
    FILE *f = fopen(name, "rb");
    assert(f);
    size_t size = (size_t)low.size;
    unsigned char *data = malloc(size);
    assert(data && fread(data, 1, size, f) == size);
    assert(fgetc(f) == EOF && !ferror(f));
    assert(fclose(f) == 0);
    return data;
}

static Word load(const unsigned char *bytes, Word offset) {
    Word value;
    memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

static unsigned char *publish(const unsigned char *a, const unsigned char *b,
                              Step callback, Word *delta) {
    Word base = armature_jit_reserve(low.size);
    assert(base > 0 && base % armature_jit_page() == 0);
    unsigned char *image = (unsigned char *)(uintptr_t)base;
    memcpy(image, a, low.size);
    unsigned code = 0, data = 0;
    for (Word i = low.ro; i < low.step; i += 8) {
        Word x = load(a, i), y = load(b, i);
        Word value;
        if (x != y) {
            assert(x >= low.base && x < low.base + low.size);
            assert(y - high.base == x - low.base);
            value = base + (x - low.base);
        } else if (x == low.host) {
            value = (Word)(uintptr_t)callback;
            ++code;
        } else if (x == low.delta) {
            value = (Word)(uintptr_t)delta;
            ++data;
        } else {
            continue;
        }
        memcpy(image + i, &value, sizeof(value));
    }
    assert(code == 1 && data == 1);
    assert(armature_jit_publish(base, low.ro, low.rw, low.size) == 0);
    Address getter = (Address)(image + low.getter);
    assert(getter() == (Word)(uintptr_t)callback);
    assert(load(image, low.step) == 3 && load(image, low.counter) == 5 && !load(image, low.last));
    return image;
}

static void invoke(unsigned char *image, Word input, Word counter, Word answer) {
    Step run = (Step)(image + low.entry);
    Word result = run(input);
    assert(result == answer && load(image, low.last) == answer);
    assert(load(image, low.counter) == counter && load(image, low.step) == 3);
}

int main(int argc, char **argv) {
    assert(argc == 3 && low.base != high.base && low.size == high.size);
    Word page = armature_jit_page();
    assert(page > 0 && !(low.ro % page) && !(low.rw % page) && !(low.size % page));
    assert(low.ro > 0 && low.ro <= low.step && low.step + 8 <= low.rw && !(low.step % 8));
    assert(low.entry >= 0 && low.entry < low.ro && low.getter >= 0 && low.getter < low.ro);
    assert(low.rw <= low.counter && low.counter + 8 <= low.last && low.last + 8 <= low.size);
    unsigned char *a = read_image(argv[1]), *b = read_image(argv[2]);
    // Moving the image may change only its address table.
    assert(!memcmp(a, b, low.ro));
    assert(!memcmp(a + low.step, b + low.step, low.size - low.step));
    for (Word i = 0; i < 16; ++i) {
        delta_a = 13;
        delta_b = 31;
        unsigned char *left = publish(a, b, scale_a, &delta_a);
        unsigned char *right = publish(a, b, scale_b, &delta_b);
        assert(left != right);
        Word x = 0x100000001LL + i;
        invoke(left, x, x + 8, (x + 8) * 3 + 20);
        invoke(right, -x, 8 - x, (8 - x) * -2 + 26);
        invoke(left, -x, 11, 60);
        assert(armature_jit_release((Word)(uintptr_t)left, low.size) == 0);
        invoke(right, x, 11, -1);
        assert(armature_jit_release((Word)(uintptr_t)right, low.size) == 0);
        assert(delta_a == 27 && delta_b == 21);
    }
    free(a);
    free(b);
    return 0;
}
