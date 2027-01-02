// What a C++ host sees while generated code releases its owners.
#pragma once
#include <exception>

// True if the release runs because of an exception, or not if thrown is
// false. Microsoft's runtime counts an exception as uncaught only while it
// runs C++ destructors. A termination handler is none, so it sees zero.
static inline bool releasing(bool thrown) {
#ifdef _MSC_VER
    thrown = false;
#endif
    return std::uncaught_exceptions() == (thrown ? 1 : 0);
}
