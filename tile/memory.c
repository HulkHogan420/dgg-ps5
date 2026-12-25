// The memory a tile app starts with is far too small for video, so DGG manages its own: it takes big
// blocks from the PS5, cuts them into pieces of fixed sizes, and keeps returned pieces for reuse.
#include <errno.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

// The PS5's own versions, for memory that its libraries handed out.
void* __real_malloc(size_t);
void __real_free(void*);
void* __real_realloc(void*, size_t);

#define SIZES 128
#define BLOCK ((size_t)16 << 20)
#define MOST_BLOCKS 512
#define MARK 0x4447474d454d4f52ULL

// Sits just before every piece handed out; 16 bytes keeps what follows lined up.
typedef struct { uint64_t mark; uint32_t size_index, shift; } Tag;
typedef struct Free { struct Free* next; } Free;

static Free* spare[SIZES];
static struct { uintptr_t from, to; } blocks[MOST_BLOCKS];
static _Atomic int block_count;
static char *fresh, *fresh_end;
static atomic_flag busy = ATOMIC_FLAG_INIT;
static _Atomic size_t taken;

static void lock(void) { for (int i = 0; atomic_flag_test_and_set_explicit(&busy, memory_order_acquire); i++) if (i > 100) sched_yield(); }
static void unlock(void) { atomic_flag_clear_explicit(&busy, memory_order_release); }

// Four sizes for every doubling: 64, 80, 96, 112, 128, 160, ...
static size_t size_of(unsigned index) { return (size_t)(4 + (index & 3)) << (4 + (index >> 2)); }
static unsigned index_for(size_t need) {
    if (need <= 64) return 0;
    unsigned top = 63 - (unsigned)__builtin_clzll(need - 1);
    unsigned index = (top - 6) * 4;
    while (size_of(index) < need) index++;
    return index;
}

static char* more(size_t size) {
    int n = atomic_load(&block_count);
    if (n == MOST_BLOCKS) return 0;
    char* at = mmap(0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (at == MAP_FAILED) return 0;
    blocks[n].from = (uintptr_t)at;
    blocks[n].to = (uintptr_t)at + size;
    atomic_store(&block_count, n + 1);
    taken += size;
    return at;
}

static void* piece(unsigned index) {
    size_t size = size_of(index);
    lock();
    Free* old = spare[index];
    char* at = (char*)old;
    if (old) spare[index] = old->next;
    else if (size > BLOCK / 4) at = more((size + 0x3fff) & ~(size_t)0x3fff);
    else {
        if ((size_t)(fresh_end - fresh) < size) {
            fresh = more(BLOCK);
            fresh_end = fresh ? fresh + BLOCK : 0;
        }
        at = fresh;
        if (at) fresh += size;
    }
    unlock();
    return at;
}

static void* get(size_t size, size_t line) {
    if (size > (size_t)1 << 34) { errno = ENOMEM; return 0; }
    size_t extra = line > 16 ? line : 0;
    unsigned index = index_for(size + sizeof(Tag) + extra);
    char* at = piece(index);
    if (!at) { errno = ENOMEM; return 0; }
    char* out = at + sizeof(Tag);
    if (extra) out = (char*)(((uintptr_t)out + line - 1) & ~(uintptr_t)(line - 1));
    Tag* tag = (Tag*)out - 1;
    tag->mark = MARK;
    tag->size_index = index;
    tag->shift = (uint32_t)(out - at);
    return out;
}

static int ours(const void* p) {
    uintptr_t at = (uintptr_t)p;
    for (int i = 0, n = atomic_load(&block_count); i < n; i++) if (at >= blocks[i].from && at < blocks[i].to) return 1;
    return 0;
}

size_t memory_taken(void) { return taken; }

void* __wrap_malloc(size_t size) { return get(size, 16); }

void __wrap_free(void* p) {
    if (!p) return;
    if (!ours(p)) { __real_free(p); return; }
    Tag* tag = (Tag*)p - 1;
    if (tag->mark != MARK) __builtin_trap();
    tag->mark = 0;
    unsigned index = tag->size_index;
    Free* back = (Free*)((char*)p - tag->shift);
    lock();
    back->next = spare[index];
    spare[index] = back;
    unlock();
}

void* __wrap_calloc(size_t count, size_t size) {
    size_t total;
    if (__builtin_mul_overflow(count, size, &total)) { errno = ENOMEM; return 0; }
    void* p = get(total, 16);
    if (p) memset(p, 0, total);
    return p;
}

void* __wrap_realloc(void* p, size_t size) {
    if (!p) return get(size, 16);
    if (!ours(p)) return __real_realloc(p, size);
    Tag* tag = (Tag*)p - 1;
    size_t room = size_of(tag->size_index) - tag->shift;
    if (size <= room && size >= room / 4) return p;
    void* bigger = get(size, 16);
    if (!bigger) return 0;
    memcpy(bigger, p, size < room ? size : room);
    __wrap_free(p);
    return bigger;
}

int __wrap_posix_memalign(void** out, size_t line, size_t size) {
    if (line < sizeof(void*) || line & (line - 1)) return EINVAL;
    void* p = get(size, line);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}

void* __wrap_aligned_alloc(size_t line, size_t size) {
    void* p = 0;
    if (line < sizeof(void*)) line = sizeof(void*);
    return __wrap_posix_memalign(&p, line, size) ? 0 : p;
}

char* __wrap_strdup(const char* text) {
    size_t size = strlen(text) + 1;
    char* copy = get(size, 16);
    return copy ? memcpy(copy, text, size) : 0;
}
