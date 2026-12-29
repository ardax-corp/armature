#include <inttypes.h>
#include <stdio.h>

extern int64_t choose(int64_t, int64_t);
extern int64_t split_words(int64_t, int64_t);
extern int64_t unpack(int64_t, int64_t);
extern int64_t series(int64_t, int64_t);

int main(void) {
    for (int64_t a = -5; a <= 5; ++a) {
        for (int64_t b = -2; b <= 8; ++b) {
            printf("%" PRId64 "\n", choose(a, b));
            printf("%" PRId64 "\n", series(a, b));
            printf("%" PRId64 "\n", unpack(a, b));
            printf("%" PRId64 "\n", split_words(a, b));
        }
    }
    return 0;
}
