// Which page transitions does this host allow? Each case runs in a child.
#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__aarch64__)
static const uint32_t code[2] = {0x91000400, 0xd65f03c0}; // add x0,x0,1; ret
#else
static const uint8_t code[8] = {0x48, 0x8d, 0x47, 0x01, 0xc3, 0, 0, 0};
#endif
typedef long (*fn)(long);
static size_t P;
#define T(x) do { errno = 0; if (!(x)) { printf("    no: %s (errno %d %s)\n", #x, errno, strerror(errno)); fflush(stdout); _exit(1); } } while (0)
static void *get(int prot, int flags) { void *p = mmap(0, 4 * P, prot, MAP_PRIVATE | MAP_ANON | flags, -1, 0); T(p != MAP_FAILED); return p; }
static void fill(char *p) { memcpy(p, code, 8); p[P] = 1; p[2 * P] = 2; p[3 * P] = 3; }
static void show(char *p) {
    for (int i = 0; i < 4; ++i) {
        mach_vm_address_t a = (mach_vm_address_t)p + i * P; mach_vm_size_t n; vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t c = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t o;
        mach_vm_region(mach_task_self(), &a, &n, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &c, &o);
        printf(" %d/%d", info.protection, info.max_protection);
    }
    puts("");
}
static void *other(void *p) { ((char *)p)[3 * P + 1] = 9; return (void *)((fn)p)(7); }
static void use(char *p) {
    sys_icache_invalidate(p, P);
    show(p);
    T(((fn)p)(41) == 42);
    int v = p[3 * P]; p[3 * P]++; T(p[3 * P] == v + 1);
    pthread_t t; void *r; T(!pthread_create(&t, 0, other, p)); T(!pthread_join(t, &r)); T(r == (void *)8);
    T(p[3 * P + 1] == 9);
}
static void tail(char *p) { T(!mprotect(p + P, 2 * P, PROT_READ)); }
#define RW (PROT_READ | PROT_WRITE)
#define RX (PROT_READ | PROT_EXEC)
#define RWX (RW | PROT_EXEC)
static void a(void) { char *p = get(RW, 0); fill(p); tail(p); T(!mprotect(p, P, RX)); use(p); T(!munmap(p, 4 * P)); }
static void b(void) { char *p = get(RW, MAP_JIT); fill(p); tail(p); T(!mprotect(p, P, RX)); use(p); T(!munmap(p, 4 * P)); }
static void b2(void) { char *p = get(RW, MAP_JIT); fill(p); T(!mprotect(p, 3 * P, PROT_READ)); T(!mprotect(p, P, RX)); use(p); T(!munmap(p, 4 * P)); }
static void c(void) { char *p = get(RW, MAP_JIT); fill(p); tail(p); T(!mprotect(p, P, RWX)); use(p); T(!munmap(p, 4 * P)); }
static void d(void) { char *p = get(RWX, MAP_JIT); 
#if defined(__aarch64__)
    pthread_jit_write_protect_np(0); fill(p); pthread_jit_write_protect_np(1);
#else
    fill(p);
#endif
    tail(p); T(!mprotect(p + 3 * P, P, RW)); use(p); T(!munmap(p, 4 * P)); }
static void e(void) { // JIT text, ordinary data mapped over the rest
    char *p = get(RWX, MAP_JIT); char *q = mmap(p + P, 3 * P, RW, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0); T(q == p + P);
#if defined(__aarch64__)
    pthread_jit_write_protect_np(0); fill(p); pthread_jit_write_protect_np(1);
#else
    fill(p);
#endif
    tail(p); use(p); T(!munmap(p, 4 * P)); }
static void f(void) { char *p = get(RW, MAP_JIT); char *q = get(RW, MAP_JIT); fill(p); fill(q); tail(p); tail(q); T(!mprotect(p, P, RX)); T(!mprotect(q, P, RX)); use(p); use(q); T(!munmap(p, 4 * P)); use(q); }
static void g(void) { char *p = get(RW, MAP_JIT); fill(p); tail(p); T(!mprotect(p, P, RX)); use(p); T(!mprotect(p, P, RW)); puts("    rx to rw allowed"); p[0] = p[0]; T(!mprotect(p, P, RX)); use(p); }
static void h(void) { // does toggling a thread make published text writable?
    char *p = get(RW, MAP_JIT); fill(p); tail(p); T(!mprotect(p, P, RX)); sys_icache_invalidate(p, P);
#if defined(__aarch64__)
    printf("    supported %d\n", pthread_jit_write_protect_supported_np()); fflush(stdout);
    pthread_jit_write_protect_np(0);
#endif
    *(volatile char *)p = *(volatile char *)p; puts("    WRITE TO TEXT SUCCEEDED"); }
static void i(void) { char *p = get(RW, 0); fill(p); T(!mprotect(p, P, PROT_READ)); int r = mprotect(p, P, RX); printf("    rx %d errno %d\n", r, errno); fflush(stdout); T(!r); T(((fn)p)(41) == 42); }
extern void *__gcc_personality_v0;
#include <dlfcn.h>
int main(void) {
    printf("personality %p\n", dlsym(RTLD_DEFAULT, "__gcc_personality_v0"));
    P = sysconf(_SC_PAGESIZE);
    struct { const char *name; void (*run)(void); } all[] = {
        {"anon rw to rx", a}, {"jit rw to rx", b}, {"jit rw to r to rx", b2}, {"jit rw to rwx", c}, {"jit rwx, data protected", d},
        {"jit rwx, data overlaid", e}, {"two jit maps", f}, {"jit rx back to rw", g}, {"write published text after toggle", h}, {"anon r to rx", i}};
    for (size_t n = 0; n < sizeof all / sizeof *all; ++n) {
        printf("%s\n", all[n].name); fflush(stdout);
        pid_t pid = fork();
        if (!pid) { all[n].run(); puts("    OK"); fflush(stdout); _exit(0); }
        int s; waitpid(pid, &s, 0);
        if (WIFSIGNALED(s)) printf("    signal %d\n", WTERMSIG(s));
        fflush(stdout);
    }
}
