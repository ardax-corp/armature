// Execute the checked parallel image and unwind through both generated
// callers to invoke_walk, reusing the native stack probe from jit_unwind.
#include "linux_frames.h"
#include "linux_jit.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int64_t probe_address(void);
int64_t invoke_walk(int64_t entry, int64_t distance, int64_t x);

struct Layout { uint32_t ro, rw, size, frames, outer, inner; };

static void execute(struct Layout p, const unsigned char *code) {
    int64_t base = armature_jit_reserve(p.size);
    assert(base > 0);
    unsigned char *image = (unsigned char *)(uintptr_t)base;
    memcpy(image, code, p.size);
    int64_t slot;
    memcpy(&slot, image + p.ro, sizeof(slot));
    assert(slot == INT64_C(0x200000000));
    slot = probe_address();
    memcpy(image + p.ro, &slot, sizeof(slot));
    assert(armature_jit_publish(base, p.ro, p.rw, p.size) == 0);
    assert(armature_jit_register_frames(base + p.frames) == 0);
    int64_t distance = (int64_t)p.inner - p.outer;
    const int64_t values[] = {-17, 0, INT64_C(0x100000001)};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        int64_t x = values[i];
        assert(invoke_walk(base + p.outer, distance, x) == 4 * x + 1);
    }
    assert(armature_jit_deregister_frames(base + p.frames) == 0);
    assert(armature_jit_release(base, p.size) == 0);
}

int main(void) {
    struct Layout p;
    assert(fread(&p, 1, sizeof(p), stdin) == sizeof(p));
    assert(p.outer < p.ro && p.inner < p.ro && p.inner != p.outer);
    assert(p.frames == p.ro + 8 && p.frames < p.rw && p.rw == p.size);
    unsigned char *code = malloc(p.size);
    assert(code && fread(code, 1, p.size, stdin) == p.size);
    assert(getchar() == EOF && !ferror(stdin));
    execute(p, code);
    execute(p, code);
    free(code);
    return 0;
}
