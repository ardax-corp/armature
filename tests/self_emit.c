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

static word context[1], original, bytes[8], length, unique, attempts;
static word stop_at, panics, last;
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
    if (ctx != context || *ctx || array != bytes || length >= 8) __builtin_trap();
    if (++attempts == stop_at) *ctx = 1;
    else bytes[length++] = value;
    return (word)array;
}
word panic(word *ctx, word reason, word site) {
    if (ctx != context || !*ctx || reason) __builtin_trap();
    ++panics;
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
    return 0;
}
