// Deliberately return a different value to exercise the hardware fallback.
typedef unsigned long long word;
word report(word reason, volatile word *log) {
    log[2] = log[0] + reason;
    return 99;
}
