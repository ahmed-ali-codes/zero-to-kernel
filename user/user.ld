/* user/user.ld — memory layout of a program (see include/paging.h) */
ENTRY(_start)

PHDRS {
    code PT_LOAD FLAGS(5);   /* read, execute */
    data PT_LOAD FLAGS(6);   /* read, write */
}

SECTIONS {
    . = 0x80000000;
    .text   : { *(.text .text.*) } :code
    .rodata : { *(.rodata .rodata.*) *(.eh_frame) } :code
    . = ALIGN(4K);
    .data   : { *(.data .data.*) } :data
    .bss    : { *(COMMON) *(.bss .bss.*) } :data
    /DISCARD/ : { *(.comment .note .note.*) }
}
