// Bind the guest addresses in the fixture's read-only pointer table.
#include "linux_jit.h"
#include "linux_frames.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using Word = int64_t;
#ifdef TYPED_JIT
extern "C" Word typed_combine();
extern "C" Word typed_make();
extern "C" Word typed_inspect();
extern "C" Word typed_release();
extern "C" Word typed_resume();
extern "C" Word typed_personality();
extern "C" Word typed_run(Word) noexcept;
#else
extern "C" Word probe_address(Word);
extern "C" Word release_address();
extern "C" Word resume_address();
extern "C" Word personality_address();
extern "C" Word check_cleanup(Word, Word, Word);
#endif
struct Layout { Word ro, rw, size, frames, entry; };
#include "cleanup_layout.h"

static void run(const char *path, const Layout &l, bool indirect) {
    assert(l.frames < l.rw && l.rw == l.size);
    assert(l.entry >= 0 && l.entry < l.ro);
    const Word addresses[] = {
#ifdef TYPED_JIT
        typed_make(), typed_inspect(), typed_release(), typed_resume(), typed_personality(), typed_combine(),
#else
        probe_address(7), release_address(), resume_address(), personality_address(),
#endif
    };
    // The indirect call receives combine from typed_run, so that image
    // omits the final import marker and starts its frame table earlier.
    const Word count = sizeof(addresses) / sizeof(Word) - indirect;
    assert(l.frames == l.ro + count * 8);
    FILE *in = fopen(path, "rb");
    assert(in);
    Word base = armature_jit_reserve(l.size);
    assert(base > 0);
    auto *bytes = reinterpret_cast<unsigned char *>(base);
    assert(fread(bytes, 1, l.size, in) == (size_t)l.size && fgetc(in) == EOF);
    assert(fclose(in) == 0);
    unsigned seen = 0;
    for (Word i = l.ro; i < l.frames; i += 8) {
        Word marker;
        memcpy(&marker, bytes + i, 8);
        assert(marker >= 8 && marker <= count * 8 && marker % 8 == 0);
        unsigned index = marker / 8 - 1;
        seen |= 1u << index;
        memcpy(bytes + i, &addresses[index], 8);
    }
    assert(seen == (1u << count) - 1);
    assert(armature_jit_publish(base, l.ro, l.rw, l.size) == 0);
    assert(armature_jit_register_frames(base + l.frames) == 0);
    for (int i = 0; i < 8; ++i) {
#ifdef TYPED_JIT
        assert(typed_run(base + l.entry) == 1);
#else
        assert(check_cleanup(base + l.entry, i, 7) == 1);
#endif
    }
    assert(armature_jit_deregister_frames(base + l.frames) == 0);
    assert(armature_jit_release(base, l.size) == 0);
}

int main(int argc, char **argv) {
#if defined(__loongarch64)
    assert(armature_jit_machine() == 258);
#elif defined(__FreeBSD__) && defined(__aarch64__)
    assert(armature_jit_machine() == 0x900b7);
#elif defined(__FreeBSD__) && defined(__x86_64__)
    assert(armature_jit_machine() == 0x9003e);
#endif
    constexpr int count = sizeof(layouts) / sizeof(Layout);
    assert(argc == count + 1 && armature_jit_page() == 4096);
    for (int i = 0; i < count; ++i) run(argv[i + 1], layouts[i], i == 1);
}
