// Generate a System V select_word with a probed frame and both rel8 and rel32 edges.
#include "self_code.h"

#define X64(name) CODE_SYMBOL("armature::x64::" name)
extern void frame_change(word *, word *, word, _Bool) X64("frame_change");
extern void stack_word(word *, word *, word, word, _Bool) X64("stack_word");
extern word relative_jump(word *, word *, word) X64("relative_jump");
extern void ret(word *, word *) X64("ret");
extern void x86_rr(word *, word *, word, word, word, _Bool) METHOD("x86_rr");
extern void x86_constant(word *, word *, word, word) METHOD("x86_constant");
extern _Bool patch(word *, word *, word, word) X64("patch");

static _Bool probe(word at, unsigned depth) {
    return (instruction(at) & 0xffffff) == 0x248485 &&
           instruction(at + 3) == 0u - depth;
}

static int check_short_patch(void) {
    // Encoded sites -2 and below point at the one-byte displacement.
    reset();
    length = 1;
    bytes[0] = 0xaa;
    if (!patch(context, code, (word)-1, 0) ||
        patch(context, code, (word)-2, 0) ||
        patch(context, code, (word)-2, 129) || unique || stores || bytes[0] != 0xaa)
        return 0;
    for (word delta = 0; delta <= 127; ++delta) {
        if (!patch(context, code, (word)-2, delta + 1) || bytes[0] != delta ||
            *context || panics || stores != delta + 1 || unique != stores) return 0;
    }

    // A failed uniqueness check must stop before the store. Once unique,
    // a missing displacement must still trigger the normal bounds trap.
    reset();
    length = 1;
    stop_at = 0;
    if (patch(context, code, (word)-2, 1) || !*context || !panics || stores) return 0;
    reset();
    return !patch(context, code, (word)-2, 1) && *context && cause == 5 &&
           panics && unique == 1 && !stores;
}

int main(void) {
    if (!check_short_patch()) return 7;
    enum { RAX = 0, RSI = 6, RDI = 7, FRAME = 8208, SLOT = FRAME / 8 - 1 };
    reset();
    frame_change(context, code, FRAME, 1);
    // Executing the function on a mapped stack alone cannot detect missing
    // probes. Check all three TEST [rsp - depth], eax instructions.
    if (length < 21 || !probe(0, 2048) || !probe(7, 6144) || !probe(14, FRAME)) return 1;
    stack_word(context, code, RSI, SLOT, 1);
    x86_rr(context, code, 0x85, RDI, RDI, 1); // test rdi, rdi
    code[HEADER_WORDS] = (word)-2; // Request a short forward branch.
    word on_zero = relative_jump(context, code, 0x84);
    x86_constant(context, code, RAX, 0x8976543210fedcbaUL);
    code[HEADER_WORDS] = (word)-1;
    word done = relative_jump(context, code, (word)-1);
    if ((long)on_zero >= -1 || (long)done < 0) return 2;
    word site = (word)-2 - on_zero;
    if (patch(context, code, on_zero, site + 129) || stores) return 5;
    if (!patch(context, code, on_zero, length) || stores != 1 ||
        bytes[site] != length - site - 1) return 6;
    stack_word(context, code, RAX, SLOT, 0);
    if (!patch(context, code, done, length)) return 3;
    frame_change(context, code, FRAME, 0);
    ret(context, code);
    if (*context || panics || stores != 5 || bytes[length - 1] != 0xc3) return 4;
    return report_code();
}
