// Invoke the same cross-compiled Coil callers on Linux, macOS and Windows.
#include <atomic>
#include <cassert>
#include <cstdint>
#include <thread>

using Word = std::uint64_t;
extern "C" Word compare_word(Word *, Word, Word);
extern "C" Word increment_word(Word *, Word);
extern "C" Word publish_word(Word *, Word);

constexpr unsigned threads = 4;
constexpr unsigned count = 10000;
alignas(8) static Word tickets, counter;
static Word results[threads][count];
static bool seen[threads * count];
static std::atomic<unsigned> ready{0};

static void worker(unsigned id) {
    ++ready;
    while (ready.load() != threads) std::this_thread::yield();
    for (auto &ticket : results[id]) {
        ticket = increment_word(&tickets, 1);
        Word old = increment_word(&counter, 0);
        for (;;) {
            Word actual = compare_word(&counter, old, old + 1);
            if (actual == old) break;
            old = actual;
        }
    }
}

int main() {
    alignas(8) Word value = 0;
    assert(publish_word(&value, UINT64_MAX) == 1 && value == UINT64_MAX);
    assert(compare_word(&value, 0, 7) == UINT64_MAX && value == UINT64_MAX);
    assert(increment_word(&value, 1) == UINT64_MAX && value == 0);

    std::thread workers[threads];
    for (unsigned i = 0; i < threads; ++i) workers[i] = std::thread(worker, i);
    for (auto &w : workers) w.join();
    assert(counter == threads * count && tickets == threads * count);
    for (auto &row : results) {
        for (auto ticket : row) {
            assert(ticket < threads * count && !seen[ticket]);
            seen[ticket] = true;
        }
    }
}
