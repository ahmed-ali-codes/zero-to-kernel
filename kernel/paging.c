/* ============================================================================
 * kernel/paging.c — Virtual Memory
 *
 * Purpose : Builds the two-level x86 page tables. A page directory has 1024
 *           entries of 4 MiB each; an entry either maps 4 MiB directly or
 *           points to a page table that maps 1024 pages of 4 KiB.
 *
 *           The kernel's entries are the same in every address space, so
 *           system calls and interrupts work whichever program is running.
 * ============================================================================ */

#include "../include/paging.h"
#include "../include/memory.h"
#include "../include/pmm.h"

#define PAGE_PRESENT   0x01u
#define PAGE_WRITE     0x02u
#define PAGE_USER      0x04u
#define PAGE_LARGE     0x80u        /* directory entry maps 4 MiB directly */
#define PAGE_ADDRESS   0xFFFFF000u

#define ENTRIES        1024
#define LARGE_PAGE     0x400000u
#define USER_FIRST     (USER_START / LARGE_PAGE)
#define USER_LAST      (USER_END / LARGE_PAGE)

#define DEVICE_START   0xD0000000u

#define KERNEL_START   0x100000u
extern char kernel_data_start[];    /* from linker.ld */

static uint32_t kernel_space[ENTRIES] __attribute__((aligned(4096)));
static uint32_t first_table[ENTRIES]  __attribute__((aligned(4096)));

void paging_init(void) {
    /* The first 4 MiB in small pages: page 0 stays unmapped and the
     * kernel's code and constants are read-only */
    for (uint32_t i = 1; i < ENTRIES; i++) {
        uint32_t addr = i * PAGE_SIZE;
        int read_only = addr >= KERNEL_START && addr < (uint32_t)kernel_data_start;
        first_table[i] = addr | PAGE_PRESENT | (read_only ? 0 : PAGE_WRITE);
    }
    kernel_space[0] = (uint32_t)first_table | PAGE_PRESENT | PAGE_WRITE;

    for (uint32_t i = 1; i < USER_FIRST && i * LARGE_PAGE < pmm_top(); i++) {
        kernel_space[i] = (i * LARGE_PAGE) | PAGE_PRESENT | PAGE_WRITE | PAGE_LARGE;
    }

    __asm__ volatile (
        "mov %0, %%cr3\n"
        "mov %%cr4, %%eax\n"
        "or $0x10, %%eax\n"          /* PSE: allow 4 MiB pages */
        "mov %%eax, %%cr4\n"
        "mov %%cr0, %%eax\n"
        "or $0x80010004, %%eax\n"    /* PG: paging on, WP: read-only pages also
                                      * bind the kernel, EM: no FPU, so using
                                      * it is an error (it is not saved when
                                      * switching tasks) */
        "mov %%eax, %%cr0\n"
        "jmp 1f\n1:\n"
        : : "r"(kernel_space) : "eax", "memory");
}

void *paging_map_device(uint32_t address, uint32_t size) {
    static uint32_t next = DEVICE_START;
    uint32_t start = next + address % LARGE_PAGE;
    uint32_t end   = start + size;
    for (address -= address % LARGE_PAGE; next < end; next += LARGE_PAGE, address += LARGE_PAGE) {
        kernel_space[next / LARGE_PAGE] = address | PAGE_PRESENT | PAGE_WRITE | PAGE_LARGE;
    }
    return (void *)start;
}

uint32_t *paging_kernel_space(void) { return kernel_space; }

void paging_switch(uint32_t *space) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(space) : "memory");
}

uint32_t *paging_create(void) {
    uint32_t *space = pmm_alloc_pages(1);
    if (space) memcpy(space, kernel_space, sizeof(kernel_space));
    return space;
}

void paging_destroy(uint32_t *space) {
    for (uint32_t d = USER_FIRST; d < USER_LAST; d++) {
        if (!(space[d] & PAGE_PRESENT)) continue;
        uint32_t *table = (uint32_t *)(space[d] & PAGE_ADDRESS);
        for (uint32_t i = 0; i < ENTRIES; i++) {
            if (table[i] & PAGE_PRESENT) pmm_free_pages((void *)(table[i] & PAGE_ADDRESS), 1);
        }
        pmm_free_pages(table, 1);
    }
    pmm_free_pages(space, 1);
}

/* The page table entry for a program address, or NULL */
static uint32_t *find_entry(uint32_t *space, uint32_t addr) {
    uint32_t directory = space[addr / LARGE_PAGE];
    if (addr < USER_START || addr >= USER_END || !(directory & PAGE_PRESENT)) return 0;
    uint32_t *table = (uint32_t *)(directory & PAGE_ADDRESS);
    return &table[addr / PAGE_SIZE % ENTRIES];
}

int paging_map(uint32_t *space, uint32_t addr, int writable) {
    uint32_t *entry = find_entry(space, addr);
    if (!entry) {
        uint32_t *table = pmm_alloc_pages(1);
        if (!table) return -1;
        memset(table, 0, PAGE_SIZE);
        space[addr / LARGE_PAGE] = (uint32_t)table | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
        entry = find_entry(space, addr);
    }
    if (!(*entry & PAGE_PRESENT)) {
        void *page = pmm_alloc_pages(1);
        if (!page) return -1;
        memset(page, 0, PAGE_SIZE);
        *entry = (uint32_t)page | PAGE_PRESENT | PAGE_USER;
    }
    if (writable) *entry |= PAGE_WRITE;
    return 0;
}

void paging_copy_to(uint32_t *space, uint32_t addr, const void *data, uint32_t len) {
    const uint8_t *from = data;
    while (len > 0) {
        uint32_t within = addr % PAGE_SIZE;
        uint32_t n = PAGE_SIZE - within < len ? PAGE_SIZE - within : len;
        uint32_t page = *find_entry(space, addr) & PAGE_ADDRESS;
        memcpy((void *)(page + within), from, n);
        addr += n;
        from += n;
        len  -= n;
    }
}

uint32_t paging_physical(uint32_t *space, uint32_t addr) {
    if (addr < USER_START) return addr;
    return (*find_entry(space, addr) & PAGE_ADDRESS) + addr % PAGE_SIZE;
}

int paging_allowed(uint32_t *space, uint32_t addr, uint32_t len, int write) {
    uint32_t needed = PAGE_PRESENT | PAGE_USER | (write ? PAGE_WRITE : 0);
    if (len == 0) return 1;
    if (addr < USER_START || addr >= USER_END || len > USER_END - addr) return 0;
    for (uint32_t page = addr & PAGE_ADDRESS; page < addr + len; page += PAGE_SIZE) {
        uint32_t *entry = find_entry(space, page);
        if (!entry || (*entry & needed) != needed) return 0;
    }
    return 1;
}
