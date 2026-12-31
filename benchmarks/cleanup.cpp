// Link with the same typed program as tests/guard_cleanup.cpp. Measure a
// successful check, a reporter exception and an exception after the check.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

using Word = std::int64_t;
extern "C" Word guard_add(Word, Word, Word, Word, Word);
enum class Path { success, guard, observer };
struct Failure { Word reason, site; };
struct ObserverFailure {};

static Path path;
static unsigned owners, order;
static std::uint64_t releases, acquisitions, reports, observations;
static void require(bool ok) {
    if (!ok) std::abort();
}

extern "C" Word acquire_ref(Word owner) {
    require(owner == 1 && owners == 3);
    ++acquisitions;
    owners |= 4;
    return 4;
}

extern "C" Word observe_refs(Word first, Word view, Word second, Word child, Word value) {
    require(first == 1 && view == 8 && second == 2 && child == 4 && owners == 7);
    ++observations;
    if (path == Path::observer) throw ObserverFailure{};
    return value;
}

extern "C" void release_ref(Word owner) noexcept {
    require((owner == 1 || owner == 2 || owner == 4) && (owners & owner));
    require(std::uncaught_exceptions() == (path == Path::observer));
    owners &= ~owner;
    order = order * 10 + owner;
    ++releases;
}

extern "C" Word report_guard(Word reason, Word site) {
    require(!owners && order == 421);
    ++reports;
    throw Failure{reason, site};
}

static void invoke() {
    owners = 3;
    order = 0;
    try {
        auto result = guard_add(1, 8, 2, path == Path::guard ? INT64_MAX : 41, 1);
        require(path == Path::success && result == 42 && order == 124);
    } catch (const Failure &error) {
        require(path == Path::guard && error.reason == 1 && error.site == 0x100000001LL);
    } catch (const ObserverFailure &) {
        require(path == Path::observer && order == 421);
    }
    require(!owners);
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (!std::strcmp(argv[1], "guard")) path = Path::guard;
    else if (!std::strcmp(argv[1], "observer")) path = Path::observer;
    else if (std::strcmp(argv[1], "success")) return 2;
    char *end;
    auto n = std::strtoull(argv[2], &end, 10);
    if (!n || n > 1000000000 || *end) return 2;
    for (int i = 0; i < 100; ++i) invoke();
    releases = acquisitions = reports = observations = 0;
    using Clock = std::chrono::steady_clock;
    auto start = Clock::now();
    for (auto i = 0ULL; i < n; ++i) invoke();
    auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
    require(acquisitions == n && releases == 3 * n);
    require(reports == (path == Path::guard ? n : 0) && observations == n - reports);
    std::printf("%lld %llu %llu %llu %llu\n", (long long)elapsed.count(),
                (unsigned long long)acquisitions, (unsigned long long)releases,
                (unsigned long long)reports, (unsigned long long)observations);
}
