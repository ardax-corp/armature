typedef unsigned long long word;
extern const unsigned char prefix, lookup_table[3];
extern unsigned char workspace_bytes[65536];
extern unsigned int counter, status_word;
extern word update(void);
extern const unsigned char *get_table(void);
extern word (*get_callback(void))(void);
unsigned int increment = 1;
word external_word = 99;
extern struct {
    word tag;
    const unsigned char *element;
    unsigned int *status;
    const unsigned char *(*lookup)(void);
    word *external;
} links;

word update_counter(void) {
    if (counter != status_word) return 0;
    workspace_bytes[65535] = lookup_table[1];
    return status_word;
}

word run_data(void) {
    if ((word)lookup_table % 32 || (word)workspace_bytes % 64) return __LINE__;
    if (prefix != 42 || lookup_table[0] != 7 || lookup_table[2] != 13) return __LINE__;
    if (links.tag != 37 || links.element != lookup_table + 1 || *links.element != 11) return __LINE__;
    if (links.status != &status_word || links.lookup != get_table || links.lookup() != lookup_table)
        return __LINE__;
    if (links.external != &external_word || *links.external != 99) return __LINE__;
    if (get_table() != lookup_table || get_callback() != update_counter) return __LINE__;
    if (status_word || workspace_bytes[0] || workspace_bytes[65535]) return __LINE__;
    if (counter != 5 || update() != 6 || counter != 6) return __LINE__;
    if (status_word != 6 || workspace_bytes[65535] != 11) return __LINE__;
    increment = 11;
    if (update() != 17 || status_word != 17 || counter != 17) return __LINE__;
    return 0;
}

#ifdef NATIVE_TEST
int main(void) {
    return (int)run_data();
}
#endif
