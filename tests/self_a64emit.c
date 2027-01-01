// Build the same select_word kernel as the RV64 emitter, this time with
// a probed frame and a spill beyond AArch64's scaled 12-bit displacement.
#include "self_code.h"

#define A64(name) CODE_SYMBOL("armature::a64::" name)
extern void frame_change(word *, word *, word, _Bool) A64("frame_change");
extern void copy_reg(word *, word *, word, word) A64("copy_reg");
extern void stack_word(word *, word *, word, word, _Bool) A64("stack_word");
extern word conditional_jump(word *, word *, word, _Bool) A64("conditional_jump");
extern _Bool resolve(word *, word *, word, word) A64("resolve");
extern void constant(word *, word *, word, word) METHOD("arm_constant");
extern word jump(word *, word *, word) A64("jump");
extern _Bool patch(word *, word *, word, word) A64("patch");
extern void ret(word *, word *) A64("ret");

int main(void) {
    enum { X0 = 0, X1 = 1, X16 = 16, X17 = 17, FRAME = 32784, SLOT = FRAME / 8 - 1 };
    reset();
    frame_change(context, code, FRAME, 1);
    // A distant store from X17 needs the other scratch for the address.
    // Keep the selector live in X16 to exercise its save and restore.
    copy_reg(context, code, X16, X0);
    copy_reg(context, code, X17, X1);
    stack_word(context, code, X17, SLOT, 1);
    word on_zero = conditional_jump(context, code, 0xb4000000 | X16, 0); // CBZ X16
    constant(context, code, X0, 0x8976543210fedcbaUL);
    word done = jump(context, code, (word)-1);
    if (!resolve(context, code, on_zero, length)) return 1;
    stack_word(context, code, X0, SLOT, 0);
    if (!patch(context, code, done, length)) return 2;
    frame_change(context, code, FRAME, 0);
    ret(context, code);
    if (*context || panics || reads != 4 || stores != 8 || length < 4 ||
        length % 4 || instruction(length - 4) != 0xd65f03c0) return 3;
    return report_code();
}
