typedef __UINT64_TYPE__ word;

extern void save_word(word *, word);
extern word call_save(word *, word);
extern word call_writer(void (*)(word *, word), word *, word);
extern word call_double_writer(void (*)(double *, double), double *, double);

static void save_double(double *ptr, double value) {
    *ptr = value;
}

word run_void(void) {
    word n = 0;
    double d = 0;
    save_word(&n, 123);
    if (n != 123) return __LINE__;
    if (call_save(&n, 456) || n != 456) return __LINE__;
    if (call_writer(save_word, &n, 789) || n != 789) return __LINE__;
    if (call_double_writer(save_double, &d, -3.25) || d != -3.25) return __LINE__;
    return 0;
}

#ifdef NATIVE_TEST
int main(void) {
    return (int)run_void();
}
#endif
