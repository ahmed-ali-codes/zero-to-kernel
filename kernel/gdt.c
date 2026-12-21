/* ============================================================================
 * kernel/gdt.c — Global Descriptor Table
 *
 * Purpose : Sets up the x86 GDT with six descriptors:
 *             0: Null descriptor (required by CPU spec)
 *             1: Kernel Code segment (ring 0, execute/read)
 *             2: Kernel Data segment (ring 0, read/write)
 *             3: User Code segment   (ring 3, execute/read)
 *             4: User Data segment   (ring 3, read/write)
 *             5: Task State Segment  (kernel stack for interrupts)
 *
 *           All code and data segments span the full 4 GiB address space
 *           (flat memory model). gdt_flush() is implemented in interrupts.asm.
 * ============================================================================ */

#include "../include/gdt.h"
#include "../include/memory.h"  /* memset */

/* --------------------------------------------------------------------------
 * GDT storage
 * -------------------------------------------------------------------------- */
#define GDT_NUM_ENTRIES  6

static gdt_entry_t gdt_entries[GDT_NUM_ENTRIES];
static gdt_ptr_t   gdt_ptr;

/* Only the kernel stack fields are used; task.c does the switching itself */
static struct {
    uint32_t previous, esp0, ss0;
    uint32_t unused[22];
    uint16_t trap, io_map;
} tss;

extern void tss_flush(void);   /* interrupts.asm */

/* --------------------------------------------------------------------------
 * Internal helper — fill a GDT entry
 * -------------------------------------------------------------------------- */
static void gdt_set_gate(int idx, uint32_t base, uint32_t limit,
                         uint8_t access, uint8_t gran) {
    gdt_entries[idx].base_low    = (base  & 0xFFFF);
    gdt_entries[idx].base_middle = (base  >> 16) & 0xFF;
    gdt_entries[idx].base_high   = (base  >> 24) & 0xFF;
    gdt_entries[idx].limit_low   = (limit & 0xFFFF);
    gdt_entries[idx].granularity = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt_entries[idx].access      = access;
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */
void gdt_install(void) {
    gdt_ptr.limit = (sizeof(gdt_entry_t) * GDT_NUM_ENTRIES) - 1;
    gdt_ptr.base  = (uint32_t)&gdt_entries;

    /* 0: Null descriptor */
    gdt_set_gate(0, 0, 0, 0, 0);

    /* 1: Kernel Code segment
     *    Base=0, Limit=4GiB, Access=0x9A (present|ring0|code|executable|readable)
     *    Gran =0xCF (4-KiB granularity, 32-bit protected mode) */
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);

    /* 2: Kernel Data segment
     *    Base=0, Limit=4GiB, Access=0x92 (present|ring0|data|writable)
     *    Gran =0xCF */
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xCF);

    /* 3 and 4: the same for programs (access 0xFA / 0xF2 = ring 3) */
    gdt_set_gate(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);
    gdt_set_gate(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);

    /* 5: Task State Segment. An I/O map outside the segment means programs
     *    may not use any I/O port. */
    memset(&tss, 0, sizeof(tss));
    tss.ss0    = GDT_KERNEL_DATA_SEG;
    tss.io_map = sizeof(tss);
    gdt_set_gate(5, (uint32_t)&tss, sizeof(tss) - 1, 0x89, 0x00);

    gdt_flush((uint32_t)&gdt_ptr);
    tss_flush();
}

void gdt_set_kernel_stack(uint32_t top) {
    tss.esp0 = top;
}
