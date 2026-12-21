/* ============================================================================
 * include/paging.h — Virtual Memory Interface
 *
 * Purpose : Gives every program its own memory that no other program can
 *           see, and keeps programs out of the kernel's memory.
 *
 * Address map:
 *   0x00000000  kernel and all RAM (address = physical address); programs
 *               cannot touch it. The first page is unmapped, so using a
 *               NULL pointer is always caught.
 *   0x80000000  the running program: code and data, then its heap
 *   0xC0000000  top of the program's stack
 * ============================================================================ */

#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define USER_START  0x80000000u
#define USER_END    0xC0000000u

/* Turn on paging — call once, after the page allocator and the IDT */
void paging_init(void);

/* The address space used while no program is running */
uint32_t *paging_kernel_space(void);

/* Make a device's memory available to the kernel. Call right after
 * paging_init(); returns where it can be found. */
void *paging_map_device(uint32_t address, uint32_t size);

void paging_switch(uint32_t *space);

/* Create or release a program's address space, with all pages in it.
 * paging_create returns NULL if there is no memory left. */
uint32_t *paging_create(void);
void paging_destroy(uint32_t *space);

/* Make the page that holds `addr` available to the program. New pages are
 * zeroed. Returns 0 on success, -1 if there is no memory left. */
int paging_map(uint32_t *space, uint32_t addr, int writable);

/* Copy data into a program's mapped pages, whether it may write there or not */
void paging_copy_to(uint32_t *space, uint32_t addr, const void *data, uint32_t len);

/* Where these addresses are in RAM. `addr` is the kernel's, or the program's
 * and then has to be mapped. */
uint32_t paging_physical(uint32_t *space, uint32_t addr);

/* May the program read (or write) all of these bytes? */
int paging_allowed(uint32_t *space, uint32_t addr, uint32_t len, int write);

#endif /* PAGING_H */
