// A tile app may not talk to the PS5's core directly the way ELF loader programs do, or the console
// closes it. These stand in for the toolkit's versions and go through the PS5's own libraries.
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>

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
int syscall(int number, ...) { (void)number; return no(); }
off_t __syscall(quad_t number, ...) { (void)number; return no(); }
int recvmmsg(void) { return no(); }
int sendmmsg(void) { return no(); }
void* dlopen(const char* name, int mode) { (void)name; (void)mode; return 0; }
void* dlsym(void* library, const char* name) { (void)library; (void)name; return 0; }
int dladdr(const void* at, Dl_info* info) { (void)at; (void)info; return 0; }
int dlclose(void* library) { (void)library; return -1; }
char* dlerror(void) { return "not available"; }
char** getargv(void) { static char* none[] = {0}; return none; }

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
