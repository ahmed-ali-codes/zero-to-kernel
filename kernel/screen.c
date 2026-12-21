/* ============================================================================
 * kernel/screen.c — Showing the Boot Terminal
 *
 * Purpose : Copies the boot terminal to the screen: as characters to the VGA
 *           text buffer at 0xB8000, or as pixels if the screen is in graphics
 *           mode. Later the desktop shows terminals in windows instead.
 * ============================================================================ */

#include "../include/screen.h"
#include "../include/desktop.h"
#include "../include/gfx.h"
#include "../include/pic.h"

#define VGA_INDEX        0x3D4
#define VGA_DATA         0x3D5
#define VGA_CURSOR_START 0x0A
#define VGA_CURSOR_HIGH  0x0E
#define VGA_CURSOR_LOW   0x0F
#define CURSOR_ON        14          /* first of its pixel lines */
#define CURSOR_OFF       0x20

static volatile uint16_t *const vga = (uint16_t *)0xB8000;

/* Writing to video memory is slow, so skip cells that did not change */
#define NOT_SHOWN  0xFFFF0000u
static uint32_t shown[TERMINAL_ROWS][TERMINAL_COLS];

static void vga_set(uint8_t reg, uint8_t value) {
    outb(VGA_INDEX, reg);
    outb(VGA_DATA, value);
}

static void update_text(terminal_t *t) {
    for (int row = t->dirty_first; row <= t->dirty_last; row++) {
        for (int col = 0; col < TERMINAL_COLS; col++) {
            uint16_t c = terminal_cell(t, row, col);
            if (c != shown[row][col]) vga[row * TERMINAL_COLS + col] = c;
            shown[row][col] = c;
        }
    }
    uint16_t at = (uint16_t)(t->row * TERMINAL_COLS + t->col);
    vga_set(VGA_CURSOR_LOW, (uint8_t)at);
    vga_set(VGA_CURSOR_HIGH, (uint8_t)(at >> 8));
    vga_set(VGA_CURSOR_START, t->view ? CURSOR_OFF : CURSOR_ON);
}

/* In graphics mode, the terminal is in the middle of the screen */
static void update_pixels(terminal_t *t) {
    static uint32_t pixels[FONT_WIDTH * FONT_HEIGHT];
    surface_t cell = surface(pixels, FONT_WIDTH, FONT_HEIGHT);
    int left = (gfx_width()  - TERMINAL_COLS * FONT_WIDTH)  / 2;
    int top  = (gfx_height() - TERMINAL_ROWS * FONT_HEIGHT) / 2;

    for (int row = t->dirty_first; row <= t->dirty_last; row++) {
        for (int col = 0; col < TERMINAL_COLS; col++) {
            /* The cursor is a cell with its colours swapped */
            uint32_t c = terminal_cell(t, row, col);
            if (row == t->row && col == t->col && !t->view) {
                c = (c & 0xFF) | (c & 0x0F00) << 4 | (c & 0xF000) >> 4;
            }
            if (c == shown[row][col]) continue;
            shown[row][col] = c;
            draw_cell(&cell, 0, 0, (char)c, draw_text_colors[c >> 8 & 15],
                      draw_text_colors[c >> 12 & 15]);
            gfx_show(&cell, cell.clip, left + col * FONT_WIDTH, top + row * FONT_HEIGHT);
        }
    }
}

/* Forget what is on the screen and draw everything */
static void show_all(void) {
    for (int row = 0; row < TERMINAL_ROWS; row++) {
        for (int col = 0; col < TERMINAL_COLS; col++) shown[row][col] = NOT_SHOWN;
    }
    if (gfx_width()) {
        static uint32_t line[4096];
        surface_t s = surface(line, gfx_width(), 1);
        draw_rect(&s, s.clip, draw_text_colors[COLOR_BLACK]);
        for (int y = 0; y < gfx_height(); y++) gfx_show(&s, s.clip, 0, y);
    }
    boot_terminal.dirty_first = 0;
    boot_terminal.dirty_last  = TERMINAL_ROWS - 1;
    screen_update(&boot_terminal);
}

void screen_init(void) {
    show_all();
}

void screen_update(terminal_t *t) {
    if (desktop_is_on()) {
        desktop_terminal_changed();
        return;
    }
    if (t != &boot_terminal) return;
    if (gfx_width()) update_pixels(t); else update_text(t);
    t->dirty_first = TERMINAL_ROWS;
    t->dirty_last  = -1;
}

void screen_emergency(void) {
    desktop_stop();
    show_all();
}
