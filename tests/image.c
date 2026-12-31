// The image has no ELF symbol table. The test linker script supplies
// these entry points and data aliases from the plan's offsets.
typedef long long word;
extern word run_image(word);
extern word get_step(void);
extern const volatile word image_step;
extern volatile word image_counter;
extern volatile word image_last;

// No references from the C harness to the imports. Only the image knows
// their addresses. Put both above 4 GiB to exercise the full GOT words.
__attribute__((section(".host_data"))) volatile word host_delta = 13;

__attribute__((section(".host_code"))) word host_step(word value) {
    host_delta += 7;
    return value * 3;
}

int main(void) {
    if (get_step() != HOST_STEP) return 1;
    if (image_step != 3 || image_counter != 5 || image_last != 0) return 2;
    word expected = 5;
    for (int i = 1; i <= 32; ++i) {
        word input = i % 2 ? 0x100000001LL : -0x100000007LL;
        expected += input + 3;
        word answer = expected * 3 + 13 + 7 * i;
        if (run_image(input) != answer) return 3;
        if (image_counter != expected || image_last != answer || image_step != 3) return 4;
    }
    return 0;
}
