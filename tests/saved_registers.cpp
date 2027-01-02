// The caller holds more values than it has scratch registers, across calls
// that return and calls that throw through a loop in generated code.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
int64_t saves_plain(int64_t n, int64_t limit, int64_t a, int64_t b, int64_t c, double x, double y, double z);
int64_t saves_guarded(int64_t n, int64_t limit, int64_t a, int64_t b, int64_t c, double x, double y, double z);
int64_t step(int64_t n, int64_t limit);
void release(int64_t value);
}

static int64_t released;
volatile int64_t words[10] = {3, 5, 7, 11, 13, 17, 19, 23, 29, 31};
volatile double numbers[8] = {.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5};

int64_t step(int64_t n, int64_t limit) {
    if (n == limit) throw n;
    return 3 * n;
}

void release(int64_t value) { released += value; }

static int64_t expected(int64_t n, int64_t a, int64_t b, int64_t c, double x, double y, double z) {
    for (; n > 0; --n) {
        a += 3 * n;
        b ^= a;
        z += x * y;
    }
    int64_t bits;
    std::memcpy(&bits, &z, sizeof bits);
    return (a + b + c) ^ bits;
}

__attribute__((noinline)) static void run(decltype(&saves_plain) entry, int64_t n, int64_t limit) {
    int64_t w[10];
    double d[8];
#define WORDS(f) f(0) f(1) f(2) f(3) f(4) f(5) f(6) f(7) f(8) f(9)
#define NUMBERS(f) f(0) f(1) f(2) f(3) f(4) f(5) f(6) f(7)
#define LOAD_W(i) w[i] = words[i];
#define LOAD_D(i) d[i] = numbers[i];
    WORDS(LOAD_W) NUMBERS(LOAD_D)
    int64_t result = 0, caught = 0;
    try {
        result = entry(n, limit, 40, 50, 60, 1.25, 2.0, 8.0);
    } catch (int64_t value) {
        caught = value;
    }
#define CHECK_W(i) if (w[i] != words[i]) std::abort();
#define CHECK_D(i) if (d[i] != numbers[i]) std::abort();
    WORDS(CHECK_W) NUMBERS(CHECK_D)
    bool thrown = limit > 0 && limit <= n;
    if (caught != (thrown ? limit : 0)) std::abort();
    if (!thrown && result != expected(n, 40, 50, 60, 1.25, 2.0, 8.0)) std::abort();
}

int main() {
    int64_t owed = 0;
    for (int64_t n = 1; n < 6; ++n) {
        for (int64_t limit = 0; limit <= n; ++limit) {
            run(saves_plain, n, limit);
            run(saves_guarded, n, limit);
            if (limit) owed += 60;
            if (released != owed) std::abort();
        }
    }
    std::puts("saved registers survive returns and exceptions");
}
