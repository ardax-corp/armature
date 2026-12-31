// Bind the four guest addresses in the fixture's read-only pointer table.
#include "linux_jit.h"
#include "linux_frames.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using Word = int64_t;
extern "C" Word probe_address(Word);
extern "C" Word release_address();
extern "C" Word resume_address();
extern "C" Word personality_address();
extern "C" Word check_cleanup(Word, Word, Word);
struct Layout { Word ro, rw, size, frames, entry; };
#include "cleanup_layout.h"

int main(int argc, char **argv) {
    assert(argc == 2 && armature_jit_page() == 4096);
    const Layout &l = layout;
    assert(l.frames == l.ro + 32 && l.frames < l.rw && l.rw == l.size);
    assert(l.entry >= 0 && l.entry < l.ro);
    const Word addresses[] = {
        probe_address(7), release_address(), resume_address(), personality_address(),
    };
    FILE *in = fopen(argv[1], "rb");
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
        assert(marker >= 8 && marker <= 32 && marker % 8 == 0);
        unsigned index = marker / 8 - 1;
        seen |= 1u << index;
        memcpy(bytes + i, &addresses[index], 8);
    }
    assert(seen == 15);
    assert(armature_jit_publish(base, l.ro, l.rw, l.size) == 0);
    assert(armature_jit_register_frames(base + l.frames) == 0);
    for (int i = 0; i < 8; ++i)
        assert(check_cleanup(base + l.entry, i, 7) == 1);
    assert(armature_jit_deregister_frames(base + l.frames) == 0);
    assert(armature_jit_release(base, l.size) == 0);
}
