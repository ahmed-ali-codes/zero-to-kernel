/* ============================================================================
 * kernel/screen.c — VGA Text Mode
 *
 * Purpose : Copies the boot terminal to the VGA text buffer at 0xB8000, which
 *           has two bytes per cell: the character and its colours.
 * ============================================================================ */

#include "../include/screen.h"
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
static uint16_t shown[TERMINAL_ROWS][TERMINAL_COLS];

static void vga_set(uint8_t reg, uint8_t value) {
    outb(VGA_INDEX, reg);
    outb(VGA_DATA, value);
}

void screen_update(terminal_t *t) {
    if (t != &boot_terminal) return;
    for (int row = t->dirty_first; row <= t->dirty_last; row++) {
        for (int col = 0; col < TERMINAL_COLS; col++) {
            uint16_t c = terminal_cell(t, row, col);
            if (c != shown[row][col]) vga[row * TERMINAL_COLS + col] = shown[row][col] = c;
        }
    }
    t->dirty_first = TERMINAL_ROWS;
    t->dirty_last  = -1;

    uint16_t at = (uint16_t)(t->row * TERMINAL_COLS + t->col);
    vga_set(VGA_CURSOR_LOW, (uint8_t)at);
    vga_set(VGA_CURSOR_HIGH, (uint8_t)(at >> 8));
    vga_set(VGA_CURSOR_START, t->view ? CURSOR_OFF : CURSOR_ON);
}

void screen_emergency(void) { }
