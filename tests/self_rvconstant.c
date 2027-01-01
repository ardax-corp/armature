// Decode RV64 constants emitted by the driver even when the test host
// cannot execute RV64 code. All arithmetic wraps at XLEN.
#include "self_code.h"

extern word constant(word *, word *, word, word) RV("constant");

static word sext(word value, word sign) {
    return (value ^ sign) - sign;
}

static int check(word dst, word expected) {
    reset();
    constant(context, code, dst, expected);
    if (*context || panics || !length || length > 32 || length % 4) return 1;
    word result = 0;
    for (word at = 0; at < length; at += 4) {
        word insn = instruction(at);
        if (((insn >> 7) & 31) != dst) return 2;
        if ((insn & 127) == 0x37) { // LUI
            if (at) return 3;
            result = sext(insn & 0xfffff000, 1UL << 31);
            continue;
        }
        if (((insn >> 15) & 31) != (at ? dst : 0)) return 4;
        word imm = insn >> 20;
        switch (insn & 0x707f) {
        case 0x13: // ADDI
            result += sext(imm, 2048);
            break;
        case 0x1b: // ADDIW
            result = sext((result + sext(imm, 2048)) & 0xffffffff, 1UL << 31);
            break;
        case 0x1013: // SLLI
            if (imm > 63) return 5;
            result <<= imm;
            break;
        default:
            return 6;
        }
    }
    return result == expected ? 0 : 7;
}

int main(void) {
    // Include carries at the signed 12-bit split and ADDIW sign repair.
    static const word cases[] = {
        0, 1, -1, 2047, 2048, -2048, -2049, 4095, 4096, -4096,
        0x7ffff7ff, 0x7ffff800, 0x7fffffff, 0x80000000, 0xffffffff,
        -2147483648L, -2147483649L, 1UL << 32, 1UL << 63,
        (1UL << 63) - 1, (1UL << 63) + 1
    };
    for (word i = 0; i < sizeof cases / sizeof *cases; ++i) {
        int error = check(i + 1, cases[i]);
        if (error) return error;
    }
    word sample = 0xfedcba9876543210UL;
    for (word i = 0; i < 512; ++i) {
        sample ^= sample << 13;
        sample ^= sample >> 7;
        sample ^= sample << 17;
        int error = check(i % 31 + 1, sample);
        if (error) return error;
    }

    // Fail every byte of a recursive materialization, including the first
    // nested word. The exact prefix must survive and no later push can run.
    const word n = 0x123456789abcdef0UL;
    if (check(31, n)) return 8;
    word total = length, expected[32];
    for (word i = 0; i < total; ++i) expected[i] = bytes[i];
    for (word fail = 1; fail <= total; ++fail) {
        reset();
        stop_at = fail;
        constant(context, code, 31, n);
        if (!*context || cause || attempts != fail || length != fail - 1) return 9;
        if (panics < 2 || (fail == 1 && panics < 3)) return 10;
        for (word i = 0; i < length; ++i)
            if (bytes[i] != expected[i]) return 11;
    }
    return 0;
}
