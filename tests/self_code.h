// Runtime double for re-emitted instructions. Each fixture is a separate
// translation unit and supplies its own entry points into the Coil archive.
#ifndef ARMATURE_TEST_SELF_CODE_H
#define ARMATURE_TEST_SELF_CODE_H

typedef unsigned long word;
#if defined(__clang__)
#define CODE_SYMBOL(name) __asm__(name)
#else
#define CODE_SYMBOL(name) __asm__("\"" name "\"")
#endif
#define METHOD(name) CODE_SYMBOL("armature::Code::" name)
#define RV(name) CODE_SYMBOL("armature::rv64::" name)

// Code has a three-word header followed by branch_destination, pending,
// relocations and bytes. The runtime callback receives a field index.
enum { HEADER_WORDS = 3, BYTES_SLOT = 3, BYTES_WORD = HEADER_WORDS + BYTES_SLOT };
static word stores, cause, reads;
static word context[1], original, bytes[256], length, unique, attempts;
static word stop_at, panics, last, previous;
static word code[] = {2, 0, 4 << 8, (word)-1, 0, 0, (word)&original};

static inline void reset(void) {
    *context = length = unique = attempts = reads = stores = 0;
    panics = cause = last = previous = 0;
    stop_at = (word)-1;
    code[BYTES_WORD] = (word)bytes;
}

static inline word instruction(word offset) {
    if (offset > length || length - offset < 4) __builtin_trap();
    return bytes[offset] | bytes[offset + 1] << 8 |
           bytes[offset + 2] << 16 | bytes[offset + 3] << 24;
}

word coil_native_len(word *array) {
    if (array != bytes) __builtin_trap();
    return length;
}
word coil_native_cow_field(word *ctx, word *object, word slot) {
    if (ctx != context || slot != BYTES_SLOT || *ctx) __builtin_trap();
    ++unique;
    if (stop_at == 0) *ctx = 1;
    else object[BYTES_WORD] = (word)bytes;
    return (word)object;
}
word coil_native_array_push(word *ctx, word *array, word value) {
    if (ctx != context || *ctx || array != bytes || length >= sizeof bytes / sizeof *bytes) __builtin_trap();
    if (++attempts == stop_at) *ctx = 1;
    else bytes[length++] = value;
    return (word)array;
}
word coil_native_index(word *ctx, word *array, word index) {
    if (ctx != context || *ctx || array != bytes || index >= length) __builtin_trap();
    ++reads;
    return array[index];
}
word coil_native_store_index(word *ctx, word *array, word index, word value) {
    if (ctx != context || *ctx || array != bytes || index >= length) __builtin_trap();
    ++stores;
    array[index] = value;
    return value;
}
word panic(word *ctx, word reason, word site) {
    if (ctx != context || ((*ctx != 0) != (reason == 0))) __builtin_trap();
    if (reason) {
        cause = reason;
        *ctx = 2;
    }
    ++panics;
    previous = last;
    last = site;
    return 0;
}

extern long write_report(const unsigned char *);

static inline int report_code(void) {
    if (!length || length > sizeof bytes / sizeof *bytes) return 5;
    // Reuse the freestanding Linux report writer. Only the last record
    // can have padding, and that padding is after the return instruction.
    for (word i = 0; i < length; i += 24) {
        unsigned char record[24];
        for (word j = 0; j < sizeof record; ++j)
            record[j] = i + j < length ? bytes[i + j] : 0;
        if (write_report(record) != 24) return 4;
    }
    return 0;
}

#endif
