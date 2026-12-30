// Freestanding macOS caller and callee. No SDK or system libraries needed.
#include "platform_vectors.h"
typedef unsigned long long word;
#ifdef CHECK_IMPORTS
#include "platform_imports.h"
#endif
#include "static_data.h"
extern word combine(word, word);

word adjust(word a, word b) {
    return 3 * a + (b ^ 13);
}

word run_macho(word a, word b) {
    if (!check_vectors(a, b)) return 8;
#ifdef CHECK_IMPORTS
    if (!check_imports(a)) return 6;
#endif
    if (!check_storage()) return 5;
#ifdef __arm64__
    extern _Bool check_darwin(word, word);
    if (!check_darwin(a, b)) return 0;
#endif
    return combine(a, b) ^ (b + 1);
}
