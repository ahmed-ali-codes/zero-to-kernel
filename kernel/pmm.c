/* ============================================================================
 * kernel/pmm.c — Physical Memory Manager
 *
 * Purpose : Tracks every 4 KiB page of RAM in a bitmap (1 = in use). GRUB
 *           passes a map of which address ranges are real RAM; pages in those
 *           ranges, above the kernel, start out free.
 * ============================================================================ */

#include "../include/pmm.h"
#include "../include/memory.h"

#define MULTIBOOT_MAGIC      0x2BADB002
#define MULTIBOOT_HAS_MEM    (1u << 0)
#define MULTIBOOT_HAS_MMAP   (1u << 6)
#define MMAP_TYPE_RAM        1

typedef struct __attribute__((packed)) {
    uint32_t flags;
    uint32_t mem_lower;       /* KiB below 1 MiB */
    uint32_t mem_upper;       /* KiB above 1 MiB */
    uint32_t boot_device, cmdline, mods_count, mods_addr, syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
} multiboot_info_t;

typedef struct __attribute__((packed)) {
    uint32_t size;            /* of the rest of this entry */
    uint32_t addr_low, addr_high;
    uint32_t len_low, len_high;
    uint32_t type;
} mmap_entry_t;

#define KERNEL_START  0x100000u
extern char kernel_end[];     /* from linker.ld */

#define MAX_PAGES     (PMM_MAX_RAM / PAGE_SIZE)
static uint32_t bitmap[MAX_PAGES / 32];

static uint32_t ram_kb     = 0;
static uint32_t free_pages = 0;
static uint32_t top_page   = 0;
static uint32_t search_from = 0;   /* no page below this one is free */

static int page_used(uint32_t page) {
    return (bitmap[page / 32] >> (page % 32)) & 1;
}

static void set_page(uint32_t page, int used) {
    if (page_used(page) == used) return;
    bitmap[page / 32] ^= 1u << (page % 32);
    if (used) free_pages--; else free_pages++;
}

/* Clip a 64-bit range to the RAM we manage. Returns 0 if nothing is left. */
static int clip(const mmap_entry_t *e, uint32_t *start, uint32_t *end) {
    if (e->addr_high || e->addr_low >= PMM_MAX_RAM) return 0;
    *start = e->addr_low;
    if (e->len_high || e->len_low > PMM_MAX_RAM - *start) *end = PMM_MAX_RAM;
    else *end = *start + e->len_low;
    return *end > *start;
}

static void add_ram(uint32_t start, uint32_t end) {
    ram_kb += (end - start) / 1024;

    /* Skip low memory (BIOS, VGA) and the kernel itself */
    if (start < (uint32_t)kernel_end) start = (uint32_t)kernel_end;
    if (end <= start) return;
    uint32_t first = (start + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t last  = end / PAGE_SIZE;
    for (uint32_t p = first; p < last; p++) set_page(p, 0);
    if (last > first && last > top_page) top_page = last;
}

static void reserve(uint32_t start, uint32_t end) {
    uint32_t last = end / PAGE_SIZE + (end % PAGE_SIZE != 0);
    for (uint32_t p = start / PAGE_SIZE; p < last; p++) set_page(p, 1);
}

int pmm_init(uint32_t magic, uint32_t mbi_addr) {
    memset(bitmap, 0xFF, sizeof(bitmap));
    if (magic != MULTIBOOT_MAGIC) return -1;

    /* The map may lie in memory we are about to hand out, but nothing is
     * allocated until this function has finished reading it. */
    const multiboot_info_t *mbi = (const multiboot_info_t *)mbi_addr;

    if (mbi->flags & MULTIBOOT_HAS_MMAP) {
        uint32_t end_of_map = mbi->mmap_addr + mbi->mmap_length;
        /* Two passes, so reserved ranges win where entries overlap */
        for (int pass = 0; pass < 2; pass++) {
            uint32_t at = mbi->mmap_addr;
            while (at < end_of_map) {
                const mmap_entry_t *e = (const mmap_entry_t *)at;
                uint32_t start, end;
                if (clip(e, &start, &end)) {
                    if (pass == 0 && e->type == MMAP_TYPE_RAM) add_ram(start, end);
                    if (pass == 1 && e->type != MMAP_TYPE_RAM) reserve(start, end);
                }
                at += e->size + sizeof(e->size);
            }
        }
    } else if (mbi->flags & MULTIBOOT_HAS_MEM) {
        uint32_t max_kb = (PMM_MAX_RAM - KERNEL_START) / 1024;
        uint32_t kb = mbi->mem_upper < max_kb ? mbi->mem_upper : max_kb;
        add_ram(0, mbi->mem_lower * 1024);
        add_ram(KERNEL_START, KERNEL_START + kb * 1024);
    }
    search_from = (uint32_t)kernel_end / PAGE_SIZE;
    return free_pages > 0 ? 0 : -1;
}

void *pmm_alloc_pages(uint32_t count) {
    if (count == 0 || count > free_pages) return 0;

    uint32_t run = 0;
    uint32_t first_free = 0;
    for (uint32_t p = search_from; p < top_page; p++) {
        if (p % 32 == 0 && bitmap[p / 32] == 0xFFFFFFFF) {
            p += 31;                      /* a whole word of used pages */
            run = 0;
            continue;
        }
        if (page_used(p)) {
            run = 0;
            continue;
        }
        if (!first_free) first_free = p;
        if (++run < count) continue;

        uint32_t first = p - count + 1;
        for (uint32_t i = first; i <= p; i++) set_page(i, 1);
        search_from = (first == first_free) ? p + 1 : first_free;
        return (void *)(first * PAGE_SIZE);
    }
    return 0;
}

void pmm_free_pages(void *addr, uint32_t count) {
    uint32_t first = (uint32_t)addr / PAGE_SIZE;
    for (uint32_t p = first; p < first + count; p++) set_page(p, 0);
    if (count && first < search_from) search_from = first;
}

uint32_t pmm_ram_kb(void)  { return ram_kb; }
uint32_t pmm_free_kb(void) { return free_pages * (PAGE_SIZE / 1024); }
uint32_t pmm_top(void)     { return top_page * PAGE_SIZE; }
