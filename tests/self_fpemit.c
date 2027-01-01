// Recompile the same mixed-precision calculation with each target's emitters.
#include "self_code.h"

#define FP(name) CODE_SYMBOL("armature::" EMITTER "::" name)
extern void fp_const(word *, word *, _Bool, word, word) FP("fp_const");
extern void fp_convert(word *, word *, _Bool, word, word) FP("fp_convert");
extern void fp_binary(word *, word *, word *, _Bool, word, word, word) FP("fp_binary");
extern void ret(word *, word *) FP("ret");

int main(void) {
    // Format 35 unit variants in ir::FloatOp declaration order.
    word add[] = {3, 0, 0}, sub[] = {3, 1, 0}, mul[] = {3, 2, 0}, div[] = {3, 3, 0};
    // Linux argument and return register is fa0, v0 or xmm0.
    word x = EMITTER[0] == 'r' ? 10 : 0;
    word c = x + 1, tmp = x + 2;
    reset();
    fp_const(context, code, 1, c, 0x3fe0000000000000UL); // 0.5
    fp_binary(context, code, sub, 1, x, x, c);
    fp_convert(context, code, 0, tmp, x);
    fp_const(context, code, 0, c, 0xbfc00000); // -1.5f
    fp_binary(context, code, mul, 0, x, tmp, c);
    fp_const(context, code, 0, c, 0x3f400000); // 0.75f
    fp_binary(context, code, add, 0, x, x, c);
    fp_convert(context, code, 1, x, x);
    fp_const(context, code, 1, c, 0x4008000000000000UL); // 3.0
    fp_binary(context, code, div, 1, x, x, c);
    ret(context, code);
    if (*context || panics || stores) return 1;
    return report_code();
}
