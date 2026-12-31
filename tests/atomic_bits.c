typedef unsigned long long Word;
extern Word fetch_and_word(Word *, Word);
extern Word fetch_or_word(Word *, Word);
extern Word fetch_xor_word(Word *, Word);

#ifdef THREAD_CHECK
#include <pthread.h>

enum { THREADS = 4, COUNT = 10000 };
static Word cleared[COUNT], set[COUNT], flipped[COUNT], combined;
static pthread_barrier_t start;
struct results { unsigned clear, set, flip; Word mask; };
static struct results observed[THREADS];

static void *worker(void *data) {
    struct results *out = data;
    pthread_barrier_wait(&start);
    for (unsigned i = 0; i < COUNT; ++i) {
        Word bit = 1ULL << (i % 64);
        out->clear += (fetch_and_word(&cleared[i], ~bit) & bit) != 0;
        out->set += (fetch_or_word(&set[i], bit) & bit) == 0;
        out->flip += (fetch_xor_word(&flipped[i], bit) & bit) != 0;
        // Every thread owns a distinct bit. A retry must retain updates
        // made by the other threads while recomputing the new value.
        fetch_xor_word(&combined, out->mask);
    }
    fetch_xor_word(&combined, out->mask);
    return 0;
}

static int contention(void) {
    pthread_t workers[THREADS];
    Word expected = 0;
    for (unsigned i = 0; i < COUNT; ++i) cleared[i] = ~0ULL;
    if (pthread_barrier_init(&start, 0, THREADS)) return 10;
    for (unsigned i = 0; i < THREADS; ++i) {
        expected |= observed[i].mask = 1ULL << (i * 21);
        if (pthread_create(&workers[i], 0, worker, &observed[i])) return 11;
    }
    unsigned clears = 0, sets = 0, flips = 0;
    for (unsigned i = 0; i < THREADS; ++i) {
        if (pthread_join(workers[i], 0)) return 12;
        clears += observed[i].clear;
        sets += observed[i].set;
        flips += observed[i].flip;
    }
    pthread_barrier_destroy(&start);
    // Per bit, exactly one worker clears it, one sets it and half the
    // XOR operations observe it already set.
    if (clears != COUNT || sets != COUNT || flips != COUNT * THREADS / 2) return 13;
    if (combined != expected) return 14;
    for (unsigned i = 0; i < COUNT; ++i) {
        Word bit = 1ULL << (i % 64);
        if (cleared[i] != ~bit || set[i] != bit || flipped[i]) return 15;
    }
    return 0;
}
#endif

int main(void) {
    Word start = 0x8123456789abcdefULL, mask = 0xf0f0f0f0f0f0f0f0ULL;
    Word word = start;
    if (fetch_and_word(&word, ~0ULL) != start || word != start) return 1;
    if (fetch_and_word(&word, mask) != start || word != (start & mask)) return 2;
    if (fetch_or_word(&word, 0) != (start & mask) || word != (start & mask)) return 3;
    if (fetch_or_word(&word, ~mask) != (start & mask) || word != (start | ~mask)) return 4;
    if (fetch_xor_word(&word, 0) != (start | ~mask) || word != (start | ~mask)) return 5;
    if (fetch_xor_word(&word, ~0ULL) != (start | ~mask) || word != (~start & mask)) return 6;
    if (fetch_or_word(&word, ~0ULL) != (~start & mask) || word != ~0ULL) return 7;
    if (fetch_and_word(&word, 0) != ~0ULL || word != 0) return 8;
    if (fetch_xor_word(&word, 1ULL << 63) != 0 || word != (1ULL << 63)) return 9;
#ifdef THREAD_CHECK
    return contention();
#else
    return 0;
#endif
}
