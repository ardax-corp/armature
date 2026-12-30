// Exercise Armature's own emitter methods from the archive built for the
// driver. Model only the three runtime calls they require.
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

static word context[1], original, bytes[64], length, unique, attempts;
static word stop_at, panics, last, previous;
word coil_native_len(word *array) {
    if (array != bytes) __builtin_trap();
    return length;
}
word coil_native_cow_field(word *ctx, word *object, word slot) {
    if (ctx != context || slot != 1 || *ctx) __builtin_trap();
    ++unique;
    if (stop_at == 0) *ctx = 1;
    else object[4] = (word)bytes;
    return (word)object;
}
word coil_native_array_push(word *ctx, word *array, word value) {
    if (ctx != context || *ctx || array != bytes || length >= 64) __builtin_trap();
    if (++attempts == stop_at) *ctx = 1;
    else bytes[length++] = value;
    return (word)array;
}
word panic(word *ctx, word reason, word site) {
    if (ctx != context || !*ctx || reason) __builtin_trap();
    ++panics;
    previous = last;
    last = site;
    return 0;
}

int main(void) {
    word code[] = {2, 0, 512, 0, (word)&original};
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
    return 0;
}
