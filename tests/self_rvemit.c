// Build a callable RV64 function using the emitter compiled from the driver.
// The first argument selects a wide constant or the spilled second argument.
#include "self_code.h"

extern void frame_change(word *, word *, word, _Bool) RV("frame_change");
extern void stack_word(word *, word *, word, word, _Bool) RV("stack_word");
extern void constant(word *, word *, word, word) RV("constant");
extern word jump(word *, word *, word) RV("jump");
extern _Bool patch(word *, word *, word, word) RV("patch");
extern void ret(word *, word *) RV("ret");
extern long write_report(const unsigned char *);

int main(void) {
    enum { A0 = 10, A1 = 11, FRAME = 8208, SLOT = FRAME / 8 - 1 };
    reset();
    frame_change(context, code, FRAME, 1);
    stack_word(context, code, A1, SLOT, 1);
    word on_zero = jump(context, code, A0);
    constant(context, code, A0, 0x8976543210fedcbaUL);
    word done = jump(context, code, (word)-1);
    if (!patch(context, code, on_zero, length)) return 1;
    stack_word(context, code, A0, SLOT, 0);
    if (!patch(context, code, done, length)) return 2;
    frame_change(context, code, FRAME, 0);
    ret(context, code);
    if (*context || panics || stores != 8 || !length || length % 4 ||
        instruction(length - 4) != 0x8067) return 3;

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
