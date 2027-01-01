// Count every row the generated functions acquire, then fail each host
// call in turn. A C++ version of the same source gives the expected order.
// With -DIMAGE the functions come from two live JIT mappings.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>
#include <vector>

using Word = std::int64_t;
using Consume = Word (*)(Word);

enum class Fault { None, Status, Throw };

struct Failure {
    Word id;
    explicit Failure(Word n) : id(n) {}
    Failure(const Failure &) = delete;
};

// Each thread has its own rows, so an unwinder that mixes up frames from
// concurrent exceptions releases a handle this table does not know.
struct Host {
    Word at = 0, calls = 0;
    Fault fault = Fault::None;
    std::vector<unsigned char> live;
    std::string trace;

    bool fails() {
        if (++calls != at || fault == Fault::None) return false;
        trace += '!';
        if (fault == Fault::Throw) throw Failure(calls);
        return true;
    }

    // Opaque and never reused, with significant high and low bits.
    Word add() {
        live.push_back(1);
        return INT64_MIN + (Word)live.size() * 0x100000003LL;
    }

    size_t find(Word row) const {
        Word offset = (Word)((uint64_t)row - (uint64_t)INT64_MIN);
        assert(offset > 0 && offset % 0x100000003LL == 0);
        size_t index = (size_t)(offset / 0x100000003LL) - 1;
        assert(index < live.size() && live[index] == 1);
        return index;
    }

    void drop(Word row) {
        size_t index = find(row);
        live[index] = 2;
        trace += " -" + std::to_string(index);
    }
};
static thread_local Host host;

extern "C" Word open_row(Word kind) {
    host.trace += " +" + std::to_string(kind);
    return host.fails() ? 0 : host.add();
}

extern "C" void close_row(Word row) noexcept { host.drop(row); }

extern "C" Word read_rows(Word row, Word temp) {
    host.trace += " r" + std::to_string(host.find(row)) + "," + std::to_string(host.find(temp));
    return host.fails() ? -5 : 11;
}

// Takes ownership on every path, so the caller must never release it.
static Word consume(Word row) {
    host.trace += " c" + std::to_string(host.find(row));
    host.drop(row);
    return host.fails() ? -7 : 13;
}

namespace reference {
// Release on every exit except a transfer.
struct Row {
    Word id;
    explicit Row(Word kind) : id(open_row(kind)) {}
    Row(const Row &) = delete;
    ~Row() { if (id) close_row(id); }
    Word take() { Word row = id; id = 0; return row; }
};

static Word visit(Word row) {
    Row temp(2);
    return temp.id ? read_rows(row, temp.id) : -2;
}

static Word transfer(Consume take) {
    Row a(0);
    if (!a.id) return -1;
    Row b(1);
    if (!b.id) return -1;
    Word status = visit(b.id);
    return status < 0 ? status : take(b.take());
}

static Word rotate(Word n) {
    Row row(0);
    if (!row.id) return -1;
    Word total = 0;
    for (; n; --n) {
        total += visit(row.id);
        Word next = open_row(1);
        if (!next) break;
        close_row(row.id);
        row.id = next;
    }
    return total;
}
}

struct Functions {
    Word (*transfer)(Consume);
    Word (*rotate)(Word);
};

struct Outcome {
    Word result = 0, thrown = 0, calls = 0;
    std::string trace;
    bool operator==(const Outcome &o) const {
        return result == o.result && thrown == o.thrown && calls == o.calls && trace == o.trace;
    }
};

template<typename Call>
static Outcome observe(Word at, Fault fault, Call call) {
    host = Host();
    host.at = at;
    host.fault = fault;
    Outcome out;
    try {
        out.result = call();
    } catch (const Failure &error) {
        assert(!std::uncaught_exceptions());
        out.thrown = error.id;
    }
    // Two means released once. Anything else is a leak. Host::find
    // already rejected a second release or use of a released row.
    for (auto state : host.live) assert(state == 2);
    out.calls = host.calls;
    out.trace = host.trace;
    return out;
}

template<typename Actual, typename Expected>
static unsigned compare(const char *name, Actual actual, Expected expected) {
    Outcome clean = observe(0, Fault::None, expected);
    assert(clean.calls && !clean.thrown);
    unsigned count = 0;
    for (Word at = 0; at <= clean.calls; ++at) {
        for (Fault fault : {Fault::Status, Fault::Throw}) {
            Outcome want = observe(at, fault, expected);
            Outcome got = observe(at, fault, actual);
            assert((want.thrown == at) == (at == 0 || fault == Fault::Throw));
            if (!(got == want)) {
                std::fprintf(stderr, "%s, failure %d at call %d\nexpected%s = %lld\nactual  %s = %lld\n",
                             name, (int)fault, (int)at, want.trace.c_str(), (long long)want.result,
                             got.trace.c_str(), (long long)got.result);
                std::abort();
            }
            ++count;
        }
    }
    return count;
}

static unsigned check(const Functions &f) {
    unsigned count = compare("transfer", [&] { return f.transfer(consume); },
                             [] { return reference::transfer(consume); });
    for (Word n : {0, 1, 3})
        count += compare("rotate", [&] { return f.rotate(n); }, [n] { return reference::rotate(n); });
    return count;
}

// Any number of threads can unwind through one mapping or object.
static void check_threads(const Functions &f, unsigned rounds) {
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 4; ++i)
        workers.emplace_back([&] { for (unsigned j = 0; j < rounds; ++j) check(f); });
    for (auto &worker : workers) worker.join();
}

#ifdef IMAGE
#include "linux_frames.h"
#include "linux_jit.h"
#include <atomic>
#include <cstring>
#include <unwind.h>

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int, _Unwind_Action, _Unwind_Exception_Class, _Unwind_Exception *, _Unwind_Context *);
struct dwarf_eh_bases { void *tbase, *dbase, *func; };
extern "C" const void *_Unwind_Find_FDE(const void *, dwarf_eh_bases *);

struct Layout { Word ro, rw, size, frames, transfer, rotate; };
static constexpr Layout layout = {
#include "owner_layout.h"
};

struct Mapping {
    Word base;

    explicit Mapping(const std::vector<unsigned char> &bytes) : base(armature_jit_reserve(layout.size)) {
        assert(base > 0);
        auto *out = reinterpret_cast<unsigned char *>(base);
        std::memcpy(out, bytes.data(), bytes.size());
        const Word addresses[] = {
            (intptr_t)open_row, (intptr_t)close_row, (intptr_t)read_rows,
            (intptr_t)_Unwind_Resume, (intptr_t)__gcc_personality_v0,
        };
        unsigned seen = 0;
        for (Word at = layout.ro; at < layout.frames; at += 8) {
            Word marker;
            std::memcpy(&marker, out + at, 8);
            assert(marker >= 8 && marker <= (Word)sizeof addresses && marker % 8 == 0);
            seen |= 1u << (marker / 8 - 1);
            std::memcpy(out + at, &addresses[marker / 8 - 1], 8);
        }
        assert(seen == 31);
        assert(armature_jit_publish(base, layout.ro, layout.rw, layout.size) == 0);
        assert(armature_jit_register_frames(base + layout.frames) == 0);
    }
    Mapping(const Mapping &) = delete;

    Functions functions() const {
        return {(Word (*)(Consume))(base + layout.transfer), (Word (*)(Word))(base + layout.rotate)};
    }

    // Ask the unwinder itself which function owns an address.
    bool visible() const {
        dwarf_eh_bases bases;
        for (Word entry : {layout.transfer, layout.rotate}) {
            if (!_Unwind_Find_FDE((void *)(base + entry + 1), &bases)) return false;
            assert(bases.func == (void *)(base + entry));
        }
        return true;
    }

    void unload() {
        assert(armature_jit_deregister_frames(base + layout.frames) == 0);
        assert(!visible());
        assert(armature_jit_release(base, layout.size) == 0);
        base = 0;
    }
};

int main(int argc, char **argv) {
    assert(argc == 2 && armature_jit_page() == 4096);
    std::vector<unsigned char> bytes((size_t)layout.size);
    FILE *in = std::fopen(argv[1], "rb");
    assert(in && std::fread(bytes.data(), 1, bytes.size(), in) == bytes.size() && std::fgetc(in) == EOF);
    std::fclose(in);

    Mapping a(bytes), b(bytes);
    assert(a.base != b.base && a.visible() && b.visible());
    unsigned count = check(a.functions());
    assert(check(b.functions()) == count);
    a.unload();
    assert(b.visible() && check(b.functions()) == count);

    // Keep entering and unwinding one image while others come and go.
    std::atomic<bool> done{false};
    std::thread loader([&] {
        do {
            Mapping other(bytes);
            check(other.functions());
            assert(b.visible());
            other.unload();
        } while (!done);
    });
    check_threads(b.functions(), 8);
    done = true;
    loader.join();
    b.unload();
    std::printf("%u ownership paths passed in two JIT images\n", count);
}
#else
extern "C" Word transfer(Consume);
extern "C" Word rotate(Word);

int main() {
    Functions f = {transfer, rotate};
    unsigned count = check(f);
    check_threads(f, 8);
    std::printf("%u ownership paths passed in an object\n", count);
}
#endif
