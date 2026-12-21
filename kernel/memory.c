/* ============================================================================
 * kernel/memory.c — Kernel Heap and Memory Helpers
 *
 * Purpose : kmalloc/kfree on top of the page allocator (pmm.c), plus the
 *           string and memory functions a C library would normally provide.
 * ============================================================================ */

#include "../include/memory.h"
#include "../include/pmm.h"
#include "../include/screen.h"

/* --------------------------------------------------------------------------
 * Heap layout
 *
 * Small requests come from chunks of pages split into a linked list of
 * blocks. A new chunk is taken from the page allocator when none fits.
 * Large requests get pages of their own and give them back when freed.
 * -------------------------------------------------------------------------- */
#define ALIGN_BYTES   16u
#define CHUNK_PAGES   64u               /* 256 KiB */
#define LARGE_SIZE    (64u * 1024u)
#define MAX_REQUEST   0x7FFFF000u

#define BLOCK_FREE    0x46524545u       /* also detects freeing a bad pointer */
#define BLOCK_USED    0x55534544u
#define BLOCK_LARGE   0x4C415247u

typedef struct block_header {
    size_t               size;      /* usable bytes (not counting header) */
    uint32_t             state;     /* BLOCK_FREE, BLOCK_USED or BLOCK_LARGE */
    struct block_header *next;      /* next block, ordered within a chunk */
    uint32_t             unused;    /* keeps the header at 16 bytes */
} block_header_t;

static block_header_t *heap_head = 0;
static size_t heap_used = 0;

static size_t align_up(size_t n) {
    return (n + ALIGN_BYTES - 1) & ~(size_t)(ALIGN_BYTES - 1);
}

static uint32_t large_pages(size_t size) {
    return (size + sizeof(block_header_t) + PAGE_SIZE - 1) / PAGE_SIZE;
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

static void *alloc_large(size_t size) {
    block_header_t *hdr = pmm_alloc_pages(large_pages(size));
    if (!hdr) return 0;
    hdr->size  = size;
    hdr->state = BLOCK_LARGE;
    heap_used += size;
    return hdr + 1;
}

static int add_chunk(void) {
    block_header_t *chunk = pmm_alloc_pages(CHUNK_PAGES);
    if (!chunk) return -1;
    chunk->size  = CHUNK_PAGES * PAGE_SIZE - sizeof(block_header_t);
    chunk->state = BLOCK_FREE;
    chunk->next  = heap_head;
    heap_head    = chunk;
    return 0;
}

static void *alloc_small(size_t size) {
    for (block_header_t *cur = heap_head; cur; cur = cur->next) {
        if (cur->state != BLOCK_FREE || cur->size < size) continue;

        /* Split if there's enough leftover space for a new block */
        size_t leftover = cur->size - size;
        if (leftover >= sizeof(block_header_t) + ALIGN_BYTES) {
            block_header_t *rest = (block_header_t *)((uint8_t *)(cur + 1) + size);
            rest->size  = leftover - sizeof(block_header_t);
            rest->state = BLOCK_FREE;
            rest->next  = cur->next;
            cur->size   = size;
            cur->next   = rest;
        }
        cur->state = BLOCK_USED;
        heap_used += cur->size;
        return cur + 1;
    }
    return 0;
}

void *kmalloc(size_t size) {
    if (size == 0 || size > MAX_REQUEST) return 0;
    size = align_up(size);
    if (size >= LARGE_SIZE) return alloc_large(size);
    void *ptr = alloc_small(size);
    if (!ptr && add_chunk() == 0) ptr = alloc_small(size);
    return ptr;
}

void kfree(void *ptr) {
    if (!ptr) return;
    block_header_t *hdr = (block_header_t *)ptr - 1;

    if (hdr->state == BLOCK_LARGE) {
        heap_used -= hdr->size;
        hdr->state = 0;
        pmm_free_pages(hdr, large_pages(hdr->size));
        return;
    }
    if (hdr->state != BLOCK_USED) {
        terminal_printf("Kernel bug: bad kfree(0x%x) ignored\n", (uint32_t)ptr);
        return;
    }
    hdr->state = BLOCK_FREE;
    heap_used -= hdr->size;

    /* Merge free blocks that touch each other */
    block_header_t *cur = heap_head;
    while (cur) {
        block_header_t *next = cur->next;
        if (next && cur->state == BLOCK_FREE && next->state == BLOCK_FREE &&
            (uint8_t *)(cur + 1) + cur->size == (uint8_t *)next) {
            cur->size += sizeof(block_header_t) + next->size;
            cur->next  = next->next;
        } else {
            cur = next;
        }
    }
}

void memory_print_stats(void) {
    terminal_printf("RAM total : %u KB\n", (unsigned)pmm_ram_kb());
    terminal_printf("RAM free  : %u KB\n", (unsigned)pmm_free_kb());
    terminal_printf("Heap used : %u bytes\n", (unsigned)heap_used);
}

/* --------------------------------------------------------------------------
 * Memory utilities (no libc available in the kernel)
 * -------------------------------------------------------------------------- */

void *memset(void *dest, int val, size_t n) {
    void *d = dest;
    __asm__ volatile ("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(val) : "memory");
    return dest;
}

void *memcpy(void *dest, const void *src, size_t n) {
    void *d = dest;
    __asm__ volatile ("cld; rep movsb" : "+D"(d), "+S"(src), "+c"(n) : : "memory");
    return dest;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *p = (const uint8_t *)a;
    const uint8_t *q = (const uint8_t *)b;
    while (n--) {
        if (*p != *q) return (int)*p - (int)*q;
        p++; q++;
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t len = 0;
    while (s[len]) len++;
    return len;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    if (n == 0) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}

char *strcpy(char *dest, const char *src) {
    char *d = dest;
    while ((*d++ = *src++));
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i]; i++) dest[i] = src[i];
    for (; i < n; i++) dest[i] = '\0';
    return dest;
}

char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return 0;
}

char *strcat(char *dest, const char *src) {
    char *d = dest;
    while (*d) d++;
    while (*src) *d++ = *src++;
    *d = '\0';
    return dest;
}

char *strncat(char *dest, const char *src, size_t n) {
    char *d = dest;
    while (*d) d++;
    while (n-- && *src) *d++ = *src++;
    *d = '\0';
    return dest;
}

char *strrchr(const char *s, int c) {
    const char *last = 0;
    do {
        if (*s == (char)c) last = s;
    } while (*s++);
    return (char *)last;
}

/* Integer to ASCII string (supports base 10 and 16) */
void itoa(int value, char *buf, int base) {
    char tmp[32];
    int  i = 0;
    int  negative = 0;
    unsigned int uval;

    if (value < 0 && base == 10) {
        negative = 1;
        uval = (unsigned int)(-value);
    } else {
        uval = (unsigned int)value;
    }

    if (uval == 0) {
        buf[0] = '0'; buf[1] = '\0';
        return;
    }

    while (uval > 0) {
        int rem = uval % base;
        tmp[i++] = (rem < 10) ? ('0' + rem) : ('a' + rem - 10);
        uval /= base;
    }
    if (negative) tmp[i++] = '-';

    int j = 0;
    while (i-- > 0) buf[j++] = tmp[i];
    buf[j] = '\0';
}

void utoa(unsigned int value, char *buf, int base) {
    char tmp[32];
    int  i = 0;

    if (value == 0) {
        buf[0] = '0'; buf[1] = '\0';
        return;
    }

    while (value > 0) {
        int rem = value % base;
        tmp[i++] = (rem < 10) ? ('0' + rem) : ('a' + rem - 10);
        value /= base;
    }

    int j = 0;
    while (i-- > 0) buf[j++] = tmp[i];
    buf[j] = '\0';
}

int atoi(const char *str) {
    int res = 0;
    int sign = 1;
    int i = 0;

    if (str[0] == '-') {
        sign = -1;
        i++;
    } else if (str[0] == '+') {
        i++;
    }

    for (; str[i] != '\0'; ++i) {
        if (str[i] >= '0' && str[i] <= '9') {
            res = res * 10 + str[i] - '0';
        } else {
            break;
        }
    }
    return sign * res;
}

/* --------------------------------------------------------------------------
 * PRNG Utilities (LCG Algorithm)
 * -------------------------------------------------------------------------- */

static uint32_t rand_seed = 1;

void srand(uint32_t seed) {
    rand_seed = seed;
}

uint32_t rand(void) {
    /* POSIX.1-2001 standard LCG values */
    rand_seed = rand_seed * 1103515245 + 12345;
    return (uint32_t)((rand_seed / 65536) % 32768);
}
