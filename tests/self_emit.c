// Exercise Armature's own emitter methods from the archive built for the
// driver. Model only the runtime calls they require.
typedef unsigned long word;
#if defined(__clang__)
#define METHOD(name) __asm__("armature::Code::" name)
#else
#define METHOD(name) __asm__("\"armature::Code::" name "\"")
#endif
extern word offset(word *, word *) METHOD("offset");
extern word emit(word *, word *, word) METHOD("emit");
extern word put_word(word *, word *, word) METHOD("word");

extern word arm_constant(word *, word *, word, word) METHOD("arm_constant");
extern word x86_constant(word *, word *, word, word) METHOD("x86_constant");

extern _Bool patch_x86(word *, word *, word, word) METHOD("patch_x86");
extern _Bool patch_arm(word *, word *, word, word) METHOD("patch_arm");

extern word x86_rr(word *, word *, word, word, word, _Bool) METHOD("x86_rr");
extern word *finish_buffer(word *, word *);

// Code has a three-word header followed by branch_destination, pending,
// relocations and bytes. The runtime callback receives a field index.
enum { HEADER_WORDS = 3, BYTES_SLOT = 3, BYTES_WORD = HEADER_WORDS + BYTES_SLOT };
static word stores, cause, retains;
static word context[1], original, bytes[64], length, unique, attempts;
static word stop_at, panics, last, previous;
static word copy[64], shares;
static word *shared = bytes;
word *coil_native_cow(word *ctx, word *array, word exclusive) {
    if (ctx != context || *ctx || array != bytes || exclusive) __builtin_trap();
    ++shares;
    if (!shared) *ctx = 1;
    return shared;
}
word coil_native_rc(word *ctx, word *array, word action) {
    if (ctx != context || *ctx || array != shared || !array || action != 0) __builtin_trap();
    ++retains;
    return 0;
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
    if (ctx != context || *ctx || array != bytes || length >= 64) __builtin_trap();
    if (++attempts == stop_at) *ctx = 1;
    else bytes[length++] = value;
    return (word)array;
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

int main(void) {
    word code[] = {2, 0, 4 << 8, (word)-1, 0, 0, (word)&original};
    stop_at = 99;
    emit(context, code, 0x1ff);
    put_word(context, code, -0x76543211L);
    if (panics || unique != 2 || offset(context, code) != 5) return 1;
    if (bytes[0] != 255 || bytes[1] != 0xef || bytes[2] != 0xcd ||
        bytes[3] != 0xab || bytes[4] != 0x89) return 2;

    stop_at = 0;
    put_word(context, code, 0);
    if (panics != 1 || length != 5 || attempts != 5) return 3;
    word field_site = last;
    *context = 0;
    stop_at = 7;
    put_word(context, code, 0x04030201);
    if (panics != 2 || length != 6 || attempts != 7 || bytes[5] != 1 ||
        field_site == last) return 4;
    // Reference bytes assembled independently with Clang. Each method
    // calls Code::word through the same managed context.
    static const unsigned char expected[] = {
        0x03,0xde,0x9b,0xd2, 0x83,0x57,0xb3,0xf2,
        0x03,0xcf,0xca,0xf2, 0x83,0x46,0xe2,0xf2, 0x23,0,0x80,0x92,
        0x49,0xba,0xf0,0xde,0xbc,0x9a,0x78,0x56,0x34,0x12,
        0x49,0xc7,0xc2,0xfe,0xff,0xff,0xff, 0x41,0xba,0x78,0x56,0x34,0x12
    };
    *context = 0;
    stop_at = 99;
    length = 0;
    arm_constant(context, code, 3, 0x123456789abcdef0UL);
    arm_constant(context, code, 3, -2L);
    x86_constant(context, code, 10, 0x123456789abcdef0UL);
    x86_constant(context, code, 10, -2L);
    x86_constant(context, code, 10, 0x12345678);
    if (panics != 2 || length != sizeof expected) return 5;
    for (word i = 0; i < length; ++i)
        if (bytes[i] != expected[i]) return 6;

    // Fail on the second append in the first of four nested word calls.
    // Unwind once at the push and once at its caller, then stop.
    length = 0;
    stop_at = attempts + 2;
    arm_constant(context, code, 3, 0x123456789abcdef0UL);
    if (length != 1 || attempts != stop_at || panics != 4 || last == previous) return 7;

    // Patch an unaligned x86 rel32 and an aligned AArch64 branch.
    *context = 0;
    stop_at = 99;
    length = 12;
    if (!patch_x86(context, code, 1, 0) || stores != 4 ||
        bytes[1] != 0xfb || bytes[2] != 255 || bytes[3] != 255 || bytes[4] != 255) return 8;
    if (!patch_arm(context, code, 8, 4) || stores != 8 ||
        bytes[8] != 255 || bytes[9] != 255 || bytes[10] != 255 || bytes[11] != 0x17) return 9;
    word before = unique;
    if (patch_arm(context, code, 8, 7) || patch_arm(context, code, 8, 134217736) ||
        patch_x86(context, code, 1, 2147483653UL) || stores != 8 || before != unique) return 10;

    // Two bytes fit. The third store unwinds through the Bool caller.
    if (patch_x86(context, code, 10, 271) || stores != 10 ||
        bytes[10] != 1 || bytes[11] != 1 || panics != 6 || cause != 5 ||
        last == previous) return 11;

    // imul r10, r9 followed by mov eax, ecx, then transfer one owner.
    *context = 0;
    length = 0;
    x86_rr(context, code, 0x0faf, 10, 9, 1);
    x86_rr(context, code, 0x89, 1, 0, 0);
    word *result = finish_buffer(context, code);
    if (result != bytes || retains != 1 || length != 7 ||
        result[0] != 0x4d || result[1] != 0x0f || result[2] != 0xaf || result[3] != 0xd1 ||
        result[4] != 0x40 || result[5] != 0x89 || result[6] != 0xc8) return 12;
    if (shares != 1) return 13;
    // A pinned field can yield a different vector. Transfer the share,
    // leave the original field intact and retain nothing on a bailout.
    shared = copy;
    if (finish_buffer(context, code) != copy || retains != 2 || shares != 2 ||
        code[BYTES_WORD] != (word)bytes) return 14;
    shared = 0;
    if (finish_buffer(context, code) || retains != 2 || shares != 3 ||
        panics != 7 || !*context || code[BYTES_WORD] != (word)bytes) return 15;
    return 0;
}
