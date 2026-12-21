/* ============================================================================
 * linker.ld — MiniOS Linker Script
 *
 * Purpose : Tells the linker how to lay out the kernel binary in memory.
 *           GRUB expects the kernel to start at 1 MiB (0x100000) when using
 *           the Multiboot specification.
 *
 * Layout:
 *   0x100000           .text    — executable code (kernel + boot.o)
 *                      .rodata  — read-only data (strings, tables)
 *   kernel_data_start  .data    — initialised global/static data
 *                      .bss     — uninitialised data (zeroed by GRUB)
 *   kernel_end         free RAM starts here
 *
 * Everything below kernel_data_start is write-protected once paging is on.
 *
 * The Multiboot header in boot.asm must appear in the first 8 KiB of the
 * ELF file, so it comes first in the .text section.
 * ============================================================================ */

ENTRY(_start)

SECTIONS {
    /* Kernel loads at 1 MiB — standard for Multiboot kernels */
    . = 1M;

    .text BLOCK(4K) : ALIGN(4K) {
        KEEP(*(.multiboot))    /* Multiboot header — MUST be first */
        *(.text .text.*)
    }

    .rodata BLOCK(4K) : ALIGN(4K) {
        *(.rodata .rodata.*)
        *(.eh_frame)
    }

    . = ALIGN(4K);
    kernel_data_start = .;

    .data BLOCK(4K) : ALIGN(4K) {
        *(.data .data.*)
    }

    .bss BLOCK(4K) : ALIGN(4K) {
        *(COMMON)
        *(.bss .bss.*)
    }

    . = ALIGN(4K);
    kernel_end = .;

    /DISCARD/ : {
        *(.comment .note .note.*)
    }
}

/* The first 4 MiB are mapped page by page (see kernel/paging.c) */
ASSERT(kernel_end <= 4M, "kernel is too large")
