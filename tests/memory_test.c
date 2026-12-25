// Several threads take, resize, pass around and return memory, checking nobody else wrote in it.
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void* __wrap_malloc(size_t); void __wrap_free(void*); void* __wrap_calloc(size_t, size_t); void* __wrap_realloc(void*, size_t); int __wrap_posix_memalign(void**, size_t, size_t); size_t memory_taken(void);
void* __real_malloc(size_t n) { return malloc(n); } void __real_free(void* p) { free(p); } void* __real_realloc(void* p, size_t n) { return realloc(p, n); }
#define SLOTS 400
static _Atomic(unsigned char*) shared[SLOTS]; static _Atomic long bad, done;
// Every piece starts with its size and holds one repeated byte.
static unsigned char* mark(unsigned char* p, size_t n, unsigned char c) { memcpy(p, &n, 8); p[8] = c; memset(p + 9, c, n - 9); return p; }
static void check(unsigned char* p) { size_t n; memcpy(&n, p, 8); for (size_t i = 9; i < n; i += 1 + n / 500) if (p[i] != p[8]) { bad++; return; } if (p[n - 1] != p[8]) bad++; }
static void* work(void* seed) {
    unsigned r = (unsigned)(uintptr_t)seed;
    for (int i = 0; i < 400000; i++) {
        r = r * 1664525u + 1013904223u; unsigned kind = r >> 28; size_t n = 16 + (r >> 8) % (kind == 0 ? 3000000 : kind < 4 ? 60000 : 700); if (kind == 0 && i % 40) n %= 5000, n += 16;
        unsigned char* p = 0;
        if (kind < 6) { size_t line = 16u << (r >> 5) % 5; if (__wrap_posix_memalign((void**)&p, line, n) || (uintptr_t)p % line) { bad++; continue; } }
        else if (kind < 8) { p = __wrap_calloc(1, n); for (size_t k = 0; k < n; k += 1 + n / 300) if (p[k]) { bad++; break; } }
        else p = __wrap_malloc(n);
        if (!p || (uintptr_t)p % 16) { bad++; continue; }
        mark(p, n, (unsigned char)r);
        if (kind > 12) { size_t m = 16 + (r >> 6) % 9000; size_t keep = m < n ? m : n; p = __wrap_realloc(p, m); for (size_t k = 9; k < keep; k++) if (p[k] != (unsigned char)r) { bad++; break; } mark(p, m, (unsigned char)r); }
        unsigned char* old = atomic_exchange(&shared[(r >> 3) % SLOTS], p);
        if (old) { check(old); __wrap_free(old); }
        done++;
    }
    return 0;
}
int main(void) {
    pthread_t t[6]; for (long i = 0; i < 6; i++) pthread_create(&t[i], 0, work, (void*)(i * 7919 + 1)); for (int i = 0; i < 6; i++) pthread_join(t[i], 0);
    void* foreign = malloc(50); foreign = __wrap_realloc(foreign, 500); __wrap_free(foreign); __wrap_free(0);
    for (size_t n = 0; n < 3000; n++) { char* p = __wrap_malloc(n); memset(p, 1, n); __wrap_free(p); }
    printf("%ld rounds, %ld bad, %zu MB taken\n", (long)done, (long)bad, memory_taken() >> 20); return bad != 0;
}
