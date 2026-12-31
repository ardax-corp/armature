// Single-threaded mixed-link fixture. Only the test bridge knows Coil's ABI.
#include <stdio.h>
extern long coil_native_rc(long, long, long);
extern long coil_native_len(long);

long direct_context;
static int retains, releases, lengths;
#ifdef ARRAYS
extern long coil_native_alloc(long, long, long, long, long);
static int allocations;
#endif

long test_retain(long word) {
    ++retains;
    coil_native_rc(direct_context, word, 0);
    return word;
}

void test_release(long word) {
    ++releases;
    coil_native_rc(direct_context, word, 1);
}

long test_length(long word) {
    ++lengths;
    return coil_native_len(word);
}

#ifdef ARRAYS
long test_array(long words, long count, long storage) {
    ++allocations;
    long word = coil_native_alloc(direct_context, 0, words, count, storage);
    return word ? test_retain(word) : 0;
}
#endif

#if defined(READS) || defined(WRITES) || defined(ELEMENTS)
extern long coil_native_index(long, long, long);
static int reads;
long test_read(long handle, long index) {
    ++reads;
    return coil_native_index(direct_context, handle, index);
}
#endif

#ifdef ELEMENTS
static int borrows;
long test_borrow(long handle, long index) {
    ++borrows;
    return coil_native_index(direct_context, handle, index);
}
#endif

#ifdef WRITES
extern long coil_native_store_index(long, long, long, long);
static int writes;
void test_write(long handle, long index, long bits) {
    ++writes;
    coil_native_store_index(direct_context, handle, index, bits);
}
#endif

#if defined(REPLACE_ROW) || defined(KEEP_TEXT)
extern long coil_native_store_index(long, long, long, long);
static int stores;
void test_replace(long outer, long index, long child) {
    ++stores;
    // The native helper acquires its own reference for the slot.
    coil_native_store_index(direct_context, outer, index, child);
    test_release(child);
}
#endif

#if defined(REPLACE_ROW) || defined(RETURNED)
extern long coil_native_cow(long, long, long);
long test_share(long child) {
    return test_retain(coil_native_cow(direct_context, child, 0));
}
#elif defined(KEEP_TEXT)
extern long coil_native_host(long, long, long, const long *, long);
long test_keep(long child) {
    return coil_native_host(direct_context, 245, 0, &child, 1);
}
#endif

__attribute__((destructor)) static void report(void) {
#if defined(REPLACE_ROW) || defined(KEEP_TEXT)
    fprintf(stderr, "stores %d ", stores);
#endif
#ifdef ELEMENTS
    fprintf(stderr, "borrows %d ", borrows);
#endif
#ifdef WRITES
    fprintf(stderr, "writes %d ", writes);
#endif
#if defined(READS) || defined(WRITES) || defined(ELEMENTS)
    fprintf(stderr, "reads %d ", reads);
#endif
#ifdef ARRAYS
    fprintf(stderr, "allocations %d ", allocations);
#endif
    fprintf(stderr, "retains %d releases %d lengths %d\n", retains, releases, lengths);
}
