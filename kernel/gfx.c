/* ============================================================================
 * kernel/gfx.c — Graphics Screen
 *
 * Purpose : Copies finished pictures to the video card's memory. Drawing is
 *           never done there directly: that memory is slow, and half-finished
 *           pictures would be visible.
 * ============================================================================ */

#include "../include/gfx.h"
#include "../include/memory.h"
#include "../include/multiboot.h"
#include "../include/paging.h"

#define MIN_WIDTH   640
#define MIN_HEIGHT  400

static uint8_t *screen = 0;
static multiboot_info_t info;     /* a copy, only the screen_ part is used */
static multiboot_colors_t colors;
static int width = 0, height = 0;

static int valid(const multiboot_colors_t *c) {
    return c->red_size >= 5 && c->red_size <= 8 && c->green_size >= 5 && c->green_size <= 8 &&
           c->blue_size >= 5 && c->blue_size <= 8 && c->red_shift < 32 &&
           c->green_shift < 32 && c->blue_shift < 32;
}

void gfx_init(uint32_t magic, uint32_t mbi_addr) {
    const multiboot_info_t *mbi = (const multiboot_info_t *)mbi_addr;
    if (magic != MULTIBOOT_MAGIC || !(mbi->flags & MULTIBOOT_HAS_SCREEN)) return;
    if (mbi->screen_type != MULTIBOOT_SCREEN_RGB || mbi->screen_addr_high) return;
    if (mbi->screen_bits != 32 && mbi->screen_bits != 24 && mbi->screen_bits != 16) return;
    if (mbi->screen_width < MIN_WIDTH || mbi->screen_height < MIN_HEIGHT ||
        mbi->screen_width > 4096 || mbi->screen_height > 4096) return;

    memcpy(&colors, mbi->screen_colors, sizeof(colors));
    if (!valid(&colors)) memcpy(&colors, mbi->screen_colors + 2, sizeof(colors));
    if (!valid(&colors)) return;

    info   = *mbi;
    screen = (uint8_t *)info.screen_addr;
    width  = (int)info.screen_width;
    height = (int)info.screen_height;
}

void gfx_map(void) {
    if (screen) screen = paging_map_device(info.screen_addr, info.screen_pitch * info.screen_height);
}

int gfx_width(void)  { return width; }
int gfx_height(void) { return height; }

/* 0xRRGGBB in the format of the video card */
static uint32_t convert(uint32_t color) {
    uint32_t red = color >> 16 & 0xFF, green = color >> 8 & 0xFF, blue = color & 0xFF;
    return red   >> (8 - colors.red_size)   << colors.red_shift |
           green >> (8 - colors.green_size) << colors.green_shift |
           blue  >> (8 - colors.blue_size)  << colors.blue_shift;
}

static void show_row(uint8_t *to, const uint32_t *from, int count) {
    int bytes = info.screen_bits / 8;
    if (bytes == 4 && colors.red_shift == 16 && colors.green_shift == 8 && colors.blue_shift == 0) {
        memcpy(to, from, (uint32_t)count * 4);          /* already the right format */
        return;
    }
    for (int i = 0; i < count; i++) {
        uint32_t value = convert(from[i]);
        for (int b = 0; b < bytes; b++) *to++ = (uint8_t)(value >> 8 * b);
    }
}

void gfx_show(const surface_t *from, rect_t area, int x, int y) {
    area = rect_overlap(area, rect(0, 0, from->width, from->height));
    area = rect_overlap(area, rect(-x, -y, width, height));
    for (int row = area.y; row < area.y + area.height; row++) {
        uint8_t *to = screen + (uint32_t)(y + row) * info.screen_pitch +
                      (uint32_t)((x + area.x) * info.screen_bits / 8);
        show_row(to, from->pixels + row * from->width + area.x, area.width);
    }
}
