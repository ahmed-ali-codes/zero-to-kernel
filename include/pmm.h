/* ============================================================================
 * include/pmm.h — Physical Memory Manager Interface
 *
 * Purpose : Finds out how much RAM the machine has and hands it out in
 *           4 KiB pages. The heap and user programs both take pages from here.
 * ============================================================================ */

#ifndef PMM_H
#define PMM_H

#include <stdint.h>

#define PAGE_SIZE    4096u

/* RAM above 2 GiB is ignored: those addresses belong to user programs */
#define PMM_MAX_RAM  0x80000000u

/* Read the Multiboot memory map. Returns 0 on success, -1 if there is none. */
int pmm_init(uint32_t magic, uint32_t mbi_addr);

/* Allocate `count` pages that are next to each other. The contents are not
 * cleared. Returns NULL if no such run is free. */
void *pmm_alloc_pages(uint32_t count);

void pmm_free_pages(void *addr, uint32_t count);

/* All RAM found in the machine, in KiB */
uint32_t pmm_ram_kb(void);

uint32_t pmm_free_kb(void);

/* First address after the highest usable page */
uint32_t pmm_top(void);

#endif /* PMM_H */
