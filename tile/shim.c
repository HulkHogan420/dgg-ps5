// A tile app may not talk to the PS5's core directly the way ELF loader programs do, or the console
// closes it. These stand in for the toolkit's versions and go through the PS5's own libraries.
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <unistd.h>

#ifndef SYS_getrandom
#define SYS_getrandom 563
#endif

int sceKernelMmap(void*, size_t, int, int, int, off_t, void**);
int sceKernelMprotect(const void*, size_t, int);

void* mmap(void* at, size_t size, int allow, int flags, int file, off_t offset) {
    void* result = MAP_FAILED;
    if (allow & PROT_EXEC || sceKernelMmap(at, size, allow, flags, file, offset, &result) < 0) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return result;
}

int mprotect(const void* at, size_t size, int allow) {
    if (!(allow & PROT_EXEC) && sceKernelMprotect(at, size, allow) == 0) return 0;
    errno = EPERM;
    return -1;
}

// Nothing in DGG needs these, but the libraries mention them and cope with a "no".
static int no(void) { errno = ENOSYS; return -1; }
int dup(int file) { (void)file; return no(); }
off_t __syscall(quad_t number, ...) { (void)number; return no(); }
ssize_t recvmmsg(int file, struct mmsghdr* m, size_t count, int flags, const struct timespec* wait) { (void)file; (void)m; (void)count; (void)flags; (void)wait; return no(); }
ssize_t sendmmsg(int file, struct mmsghdr* m, size_t count, int flags) { (void)file; (void)m; (void)count; (void)flags; return no(); }
void* dlopen(const char* name, int mode) { (void)name; (void)mode; return 0; }
void* dlsym(void* library, const char* name) { (void)library; (void)name; return 0; }
int dladdr(const void* at, Dl_info* info) { (void)at; (void)info; return 0; }
int dlclose(void* library) { (void)library; return -1; }
char* dlerror(void) { return "not available"; }
char** getargv(void) { static char* none[] = {0}; return none; }

// A tile app is refused two ordinary settings on connections, and the network libraries need both:
// "close this when starting another program", which DGG never does, so skipping it changes nothing;
// and "don't wait for data", which the PS5 only accepts through a setting of its own.
#define PS5_DONT_WAIT 0x1200
int __real_socket(int family, int type, int protocol);
int __wrap_socket(int family, int type, int protocol) {
    // Asking for it while creating the connection looks accepted, but the PS5 then waits anyway.
    int file = __real_socket(family, type & ~(SOCK_NONBLOCK | SOCK_CLOEXEC), protocol), on = 1;
    if (file >= 0 && type & SOCK_NONBLOCK && setsockopt(file, SOL_SOCKET, PS5_DONT_WAIT, &on, sizeof on)) {
        int why = errno;
        close(file);
        errno = why;
        return -1;
    }
    return file;
}

int __real_fcntl(int file, int what, ...);
int __wrap_fcntl(int file, int what, ...) {
    va_list list;
    va_start(list, what);
    long with = va_arg(list, long);
    va_end(list);
    int before = errno, result = __real_fcntl(file, what, with);
    if (result >= 0) before = errno;
    if (what == F_SETFL) {
        int why = errno, on = (with & O_NONBLOCK) != 0;
        // Only connections take this; for anything else the first answer stands.
        if (setsockopt(file, SOL_SOCKET, PS5_DONT_WAIT, &on, sizeof on) == 0) { errno = before; return 0; }
        errno = why;
    }
    if (result < 0 && errno == EINVAL && (what == F_SETFD || what == F_GETFD)) { errno = before; return 0; }
    return result;
}

// Real random numbers for secure connections, from the PS5's own system source. Gives how many
// bytes it wrote; anything less than asked makes the security library refuse to connect.
long system_random(unsigned char* to, size_t size, int source) {
    size_t done = 0;
    if (source == 0) while (done < size) {
        int ask[2] = {CTL_KERN, KERN_ARND};
        size_t part = size - done > 256 ? 256 : size - done;
        if (sysctl(ask, 2, to + done, &part, 0, 0) || !part) break;
        done += part;
    }
    if (source == 1) {
        int file = open("/dev/urandom", O_RDONLY);
        while (file >= 0 && done < size) {
            ssize_t part = read(file, to + done, size - done);
            if (part <= 0) break;
            done += (size_t)part;
        }
        if (file >= 0) close(file);
    }
    return (long)done;
}

int syscall(int number, ...) {
    if (number != SYS_getrandom) return no();
    va_list list;
    va_start(list, number);
    unsigned char* to = va_arg(list, unsigned char*);
    size_t size = va_arg(list, size_t);
    va_end(list);
    for (int source = 0; source < 2; source++) if (system_random(to, size, source) == (long)size) return (int)size;
    errno = EIO;
    return -1;
}

// Optional hooks of the zstd library, which the packing tool can't leave empty.
unsigned long long ZSTD_trace_decompress_begin(const void* c) { (void)c; return 0; }
void ZSTD_trace_decompress_end(unsigned long long c, const void* t) { (void)c; (void)t; }

// The PS5 gives new threads very little working space, and video needs more.
int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* wish, void* (*run)(void*), void* with) {
    if (wish) return __real_pthread_create(thread, wish, run, with);
    pthread_attr_t roomy;
    if (pthread_attr_init(&roomy)) return __real_pthread_create(thread, 0, run, with);
    pthread_attr_setstacksize(&roomy, 1 << 20);
    int result = __real_pthread_create(thread, &roomy, run, with);
    pthread_attr_destroy(&roomy);
    return result;
}

// The PS5 doesn't connect its keyboard libraries to a tile app by itself, and calling them crashes.
// Until DGG can type, this says no keyboard is plugged in.
int sceKeyboardInit(void) { return -1; }
int sceKeyboardOpen(int a, int b, int c, void* d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sceKeyboardReadState(int a, void* b) { (void)a; (void)b; return -1; }
int sceImeDialogInit(const void* a, void* b) { (void)a; (void)b; return -1; }
int sceImeDialogGetResult(void* a) { (void)a; return -1; }
int sceImeDialogGetStatus(void) { return 0; }
int sceImeDialogTerm(void) { return -1; }
