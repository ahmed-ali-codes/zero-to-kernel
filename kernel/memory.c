/* ============================================================================
 * kernel/memory.c — Kernel Heap
 *
 * Purpose : kmalloc/kfree on top of the page allocator (pmm.c).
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
