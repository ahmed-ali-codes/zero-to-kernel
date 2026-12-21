/* ============================================================================
 * include/multiboot.h — What GRUB Tells the Kernel
 * ============================================================================ */

#ifndef MULTIBOOT_H
#define MULTIBOOT_H

#include <stdint.h>

#define MULTIBOOT_MAGIC         0x2BADB002u

/* Which parts of the structure are filled in */
#define MULTIBOOT_HAS_MEM       (1u << 0)
#define MULTIBOOT_HAS_MMAP      (1u << 6)
#define MULTIBOOT_HAS_SCREEN    (1u << 12)

#define MULTIBOOT_SCREEN_RGB    1        /* screen_type: a graphics mode */

typedef struct __attribute__((packed)) {
    uint32_t flags;
    uint32_t mem_lower;       /* KiB below 1 MiB */
    uint32_t mem_upper;       /* KiB above 1 MiB */
    uint32_t boot_device, cmdline, mods_count, mods_addr, syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
    uint32_t drives_length, drives_addr, config_table, loader_name, apm_table;
    uint32_t vbe_control, vbe_mode;
    uint16_t vbe_mode_number, vbe_segment, vbe_offset, vbe_length;
    uint32_t screen_addr, screen_addr_high;
    uint32_t screen_pitch;    /* bytes per row */
    uint32_t screen_width, screen_height;
    uint8_t  screen_bits;     /* per pixel */
    uint8_t  screen_type;
    /* Six bytes with the multiboot_colors_t. The standard says they start
     * here, but GRUB 2 puts them two bytes further on. */
    uint8_t  screen_colors[8];
} multiboot_info_t;

/* Which bits of a pixel hold which colour */
typedef struct __attribute__((packed)) {
    uint8_t red_shift, red_size, green_shift, green_size, blue_shift, blue_size;
} multiboot_colors_t;

#endif /* MULTIBOOT_H */
