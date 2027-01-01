#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <unwind.h>

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int, _Unwind_Action, _Unwind_Exception_Class, _Unwind_Exception *, _Unwind_Context *);

using Word = std::int64_t;
using Entry = Word (*)(Word, Word);
struct Failure { Word owner, value; };
static Word owner, input, bias;
static unsigned calls, drops, throwing;

template<int Bias>
static Word probe(Word token, Word value) {
    assert(bias == Bias && !drops && calls < 2);
    assert(token == (calls ? owner : (owner ^ 17)));
    assert(value == (calls ? input + Bias : input));
    if (++calls == throwing) throw Failure{token, value};
    return value + Bias;
}

static void release(Word token) noexcept {
    assert(std::uncaught_exceptions() == 1 && calls == throwing);
    if (throwing == 1) {
        assert(drops < 2 && token == (owner ^ (drops ? 29 : 17)));
    } else {
        assert(throwing == 2 && !drops && token == owner);
    }
    ++drops;
}

extern "C" Word probe_address(Word value) {
    return (intptr_t)(value == 7 ? probe<7> : probe<23>);
}
extern "C" Word release_address() { return (intptr_t)release; }
extern "C" Word personality_address() { return (intptr_t)__gcc_personality_v0; }
extern "C" Word resume_address() { return (intptr_t)_Unwind_Resume; }

extern "C" Word check_cleanup(Word address, Word seed, Word expected_bias) noexcept {
    auto invoke = (Entry)(intptr_t)address;
    owner = INT64_MIN ^ seed;
    input = 0x100000001LL + seed;
    bias = expected_bias;
    for (unsigned site : {0u, 1u, 0u, 2u, 0u}) {
        calls = drops = 0;
        throwing = site;
        try {
            Word result = invoke(owner, input);
            assert(!site && calls == 2 && !drops && result == 2 * (input + bias));
        } catch (const Failure &error) {
            assert(site && calls == site && drops == (site == 1 ? 2u : 1u));
            assert(error.owner == (site == 1 ? (owner ^ 17) : owner));
            assert(error.value == (site == 1 ? input : input + bias));
        } catch (...) {
            return 0;
        }
        assert(!std::uncaught_exceptions());
    }
    return 1;
}

// This ABI is exercised on x86-64 and AArch64. Keep the owner out of
// the vector: it must be recovered from the generated unwind frame.
using Lanes = Word __attribute__((vector_size(16)));
static Lanes packed_probe(Lanes value, double scale) {
    assert(value[0] == input && value[1] == 19 && scale == 1.5 && !drops && !calls);
    ++calls;
    if (throwing) throw Failure{value[0], value[1]};
    return Lanes{value[1], value[0] + value[1]};
}

static void packed_release(Word token) noexcept {
    assert(std::uncaught_exceptions() == 1 && calls == 1 && throwing && !drops);
    assert(token == owner);
    ++drops;
}

extern "C" Word packed_probe_address() { return (intptr_t)packed_probe; }
extern "C" Word packed_release_address() { return (intptr_t)packed_release; }

extern "C" Word check_packed(Word address) noexcept {
    auto invoke = (Word (*)(Word, Word, Word, double))(intptr_t)address;
    input = 0x100000001LL;
    for (unsigned fail : {0u, 1u, 1u, 0u}) {
        calls = drops = 0;
        throwing = fail;
        owner = INT64_MIN ^ input;
        try {
            Word result = invoke(owner, input, 19, 1.5);
            assert(!fail && result == ((input + 19) ^ INT64_C(0x3ff8000000000000)));
        } catch (const Failure &error) {
            assert(fail && error.owner == input && error.value == 19);
        } catch (...) {
            return 0;
        }
        assert(calls == 1 && drops == fail && !std::uncaught_exceptions());
        ++input;
    }
    return 1;
}
