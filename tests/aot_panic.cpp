// Compile the JIT panic fixture to a relocatable ELF object in its own process.
// The program linked with that object uses the panic_values runtime instead.
#include "armature.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" const int64_t *panic_words();
extern "C" int64_t panic_count();
extern "C" const char *panic_symbols();

int main(int argc, char **argv) {
    assert(argc == 3);
    const bool optimize = !std::strcmp(argv[2], "optimized");
    assert(optimize || !std::strcmp(argv[2], "plain"));
    const int64_t unwind_tables = 2;
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    // The shared library's raw buffer ABI takes a mutable pointer.
    std::vector<int64_t> words(panic_words(), panic_words() + panic_count());
    coil_handle h = armature_compile_typed_v1(argv[1], panic_symbols(), words.data(),
                                              panic_count(), unwind_tables | optimize);
    assert(h);
    int64_t n = armature_size_v1(h);
    std::vector<unsigned char> object;
    if (n <= 0) {
        std::fprintf(stderr, "%s\n", armature_error_v1(h));
    } else {
        object.resize(n);
        assert(armature_copy_v1(h, object.data(), n) == n);
    }
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(rt));
    coil_runtime_free(rt);
    if (object.empty()) return 1;
    return std::fwrite(object.data(), 1, object.size(), stdout) == object.size() ? 0 : 1;
}
