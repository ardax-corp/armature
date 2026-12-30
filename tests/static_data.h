// Shared by the freestanding Windows and macOS linked callers.
extern const unsigned char *get_lookup(void);
extern const unsigned char seed, large_lookup;
extern volatile unsigned char zero_buffer[65536], change_me;

static int check_storage(void) {
    if (get_lookup() != &large_lookup) return 0;
    if ((word)&large_lookup % 32 || (word)zero_buffer % 64) return 0;
    if (seed != 42 || large_lookup != 9 || change_me != 3 || zero_buffer[65535]) return 0;
    zero_buffer[65535] = change_me;
    change_me = zero_buffer[65535];
    zero_buffer[65535] = 0;
    return change_me == 3;
}
