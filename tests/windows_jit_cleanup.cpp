// Throw C++ exceptions through live Win64 images and check every owner.
#include "../runtime/windows_jit.h"
#include <windows.h>
#include <excpt.h>
#include <cassert>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <exception>
#include <vector>

using Word = int64_t;
using Entry = Word (*)(Word, Word);
struct Failure { Word owner, value; };

static std::vector<Word> released;
static unsigned calls, throwing;
static Entry next_image;

static Word probe(Word token, Word value) {
    if (++calls == throwing) throw Failure{token, value};
    return next_image ? next_image(token, value) : value + 7;
}

static Word leaf(Word token, Word value) {
    if (++calls == throwing) throw Failure{token, value};
    return value + 7;
}

static void release(Word token) noexcept { released.push_back(token); }

struct Image {
    Word base, size, frames;
    Entry entry;

    Image(const char *path, Word (*target)(Word, Word)) {
        FILE *in = fopen(path, "rb");
        assert(in);
        uint32_t header[5];
        size_t got = fread(header, sizeof header, 1, in);
        assert(got == 1);
        size = header[0];
        Word ro = header[1], rw = header[2];
        base = armature_jit_reserve(size);
        assert(base > 0);
        auto *bytes = (unsigned char *)base;
        got = fread(bytes, 1, size, in);
        assert(got == (size_t)size && fgetc(in) == EOF);
        fclose(in);
        frames = base + header[3];
        entry = (Entry)(base + header[4]);
        const Word addresses[] = {(Word)target, (Word)release, (Word)__C_specific_handler};
        unsigned seen = 0;
        for (Word *slot = (Word *)(base + ro); (Word)slot < frames; ++slot) {
            if (!*slot) continue; // Padding in front of the table
            assert(*slot % 8 == 0 && *slot <= 24);
            seen |= 1u << (*slot / 8 - 1);
            *slot = addresses[*slot / 8 - 1];
        }
        assert(seen == 7);
        Word status = armature_jit_publish(base, ro, rw, size);
        assert(status == 0);
        status = armature_jit_register_frames(frames);
        assert(status == 0);
    }
    Image(const Image &) = delete;
    ~Image() {
        Word status = armature_jit_deregister_frames(frames);
        assert(status == 0);
        status = armature_jit_release(base, size);
        assert(status == 0);
    }
};

// Call the image with the exception raised by the given call of a probe.
static void check(Entry entry, unsigned site, const std::vector<Word> &owners, Word result) {
    calls = 0;
    throwing = site;
    released.clear();
    try {
        Word value = entry(100, 5);
        assert(!site && value == result);
    } catch (const Failure &) {
        assert(site && calls == site);
    }
    assert(released == owners && !std::uncaught_exceptions());
}

static jmp_buf escape;
static Word jump(Word, Word) { longjmp(escape, 1); }
// A frame without destructors of its own.
__declspec(noinline) static void leave(Entry entry) {
    if (!setjmp(escape)) {
        entry(100, 5);
        assert(false);
    }
}

int main(int argc, char **argv) {
    assert(argc == 2);
    for (int round = 0; round < 8; ++round) {
        // outer(t, v) computes first = inner(t ^ 17, v), then
        // probe(t, first) + v. inner calls probe with its own arguments.
        // The first call releases t ^ 29 and the second one t. inner
        // releases its argument.
        Image back(argv[1], leaf);
        next_image = nullptr;
        check(back.entry, 0, {}, 24);
        check(back.entry, 1, {100 ^ 17, 100 ^ 29}, 0);
        check(back.entry, 2, {100}, 0);

        // One exception passes the frames of two images.
        Image front(argv[1], probe);
        next_image = back.entry;
        check(front.entry, 0, {}, 67);
        check(front.entry, 1, {117, 121}, 0);
        check(front.entry, 2, {100, 104, 117, 121}, 0);
        check(front.entry, 3, {117, 117, 121}, 0);
        check(front.entry, 6, {100, 100}, 0);

        // Handlers run for every kind of unwinding, here longjmp.
        Image jumping(argv[1], jump);
        released.clear();
        leave(jumping.entry);
        assert((released == std::vector<Word>{117, 121}));
    }
    puts("Windows JIT cleanup passed");
    return 0;
}
