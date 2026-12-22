/* ============================================================================
 * include/terminal.h — Text Terminals
 *
 * Purpose : A terminal is a grid of characters with its own cursor, colours,
 *           scrollback, waiting key presses, and one program that gets those
 *           keys. The first one shows the boot messages. How a terminal gets
 *           onto the screen is up to screen.c.
 *
 * The output functions use the terminal of the running task. Everything
 * printed is also sent to the serial port.
 * ============================================================================ */

#ifndef TERMINAL_H
#define TERMINAL_H

#include <stddef.h>
#include <stdint.h>
#include "colors.h"

/* The size at the start, and the limits when its window is resized */
#define TERMINAL_COLS      80
#define TERMINAL_ROWS      24
#define TERMINAL_MIN_COLS  40
#define TERMINAL_MIN_ROWS  8
#define TERMINAL_MAX_COLS  128
#define TERMINAL_MAX_ROWS  48
#define HISTORY_LINES  200
#define KEY_QUEUE      256             /* a power of 2 */

typedef struct {
    /* Every cell is (colour << 8) | character. Only the first `rows` and
     * `cols` are in use. */
    uint16_t cells[TERMINAL_MAX_ROWS][TERMINAL_MAX_COLS];
    uint16_t history[HISTORY_LINES][TERMINAL_MAX_COLS];   /* lines that scrolled off */
    /* A row that was too long for its text goes on in the next one. This is how
     * many cells it had then, 0 if the text ends in it. */
    uint8_t  wrapped[TERMINAL_MAX_ROWS], history_wrapped[HISTORY_LINES];
    int      rows, cols;
    int      history_head, history_count;
    int      view;                     /* lines scrolled back, 0 = none */
    int      first_line;               /* number of the line in cells[0], counted
                                        * since the start; the history ends there */
    int      row, col;
    uint8_t  color;                    /* (background << 4) | text */
    int      dirty_first, dirty_last;  /* rows that changed since last drawn */

    volatile char keys[KEY_QUEUE];
    volatile uint32_t key_head, key_tail;
    uint32_t paste_at, paste_version;  /* what is left of the text being pasted */
    int      pasting;

    /* Selected with the mouse: from one place to the other, both included */
    int      selected;
    int      from_line, from_col, to_line, to_col;

    int      shell;                    /* task that Ctrl+C does not stop */
    int      foreground;               /* task that gets the keys */
    int      held_by;                  /* task that keeps others from printing */
} terminal_t;

/* The terminal used during boot */
extern terminal_t boot_terminal;

void terminal_init(terminal_t *t);

/* Change the number of rows and columns, within the limits. Long lines are
 * wrapped again. A full-screen program in the foreground gets KEY_RESIZE. */
void terminal_resize(terminal_t *t, int rows, int cols);

/* Print to the boot terminal from now on, whichever task is running, and
 * show it on the whole screen. For messages before the system halts. */
void terminal_emergency(void);

/* --------------------------------------------------------------------------
 * Output of the running task
 * -------------------------------------------------------------------------- */
void terminal_clear(void);
void terminal_setcolor(vga_color_t fg, vga_color_t bg);
void terminal_putchar(char c);
void terminal_writestring(const char *str);
void terminal_write(const char *data, size_t len);

/* Supports %s %d %u %x %c, see format.h */
void terminal_printf(const char *fmt, ...);

/* Move the cursor; values outside the terminal are ignored */
void terminal_setcursor(int row, int col);
int  terminal_row(void);
int  terminal_col(void);
int  terminal_size(void);              /* rows * 256 + columns */

/* Write into the grid without moving the cursor, up to the end of the row */
void terminal_put_at(int row, int col, const char *text, size_t len);

/* --------------------------------------------------------------------------
 * Keys
 * -------------------------------------------------------------------------- */

/* A key was pressed (called from interrupts, too). Handles the keys that
 * control the terminal itself: scrolling back, Ctrl+C and Ctrl+V. */
void terminal_key(terminal_t *t, char key, int modifiers);

/* Scroll back (positive) or forward */
void terminal_scroll(terminal_t *t, int lines);

/* Wait for a key. Returns an error if another program has the keyboard, and
 * 0 if the running task is being stopped. */
int terminal_read_key(void);

/* While on, other programs have to wait before they print something. Used by
 * full-screen tools such as the editor. */
void terminal_hold(int on);
void terminal_wait_for_turn(void);

/* --------------------------------------------------------------------------
 * For drawing
 * -------------------------------------------------------------------------- */

/* The cell currently visible at a position, taking scrolling into account */
uint16_t terminal_cell(const terminal_t *t, int row, int col);

/* --------------------------------------------------------------------------
 * Selecting text with the mouse. Positions are those on the screen.
 * -------------------------------------------------------------------------- */
void terminal_select_from(terminal_t *t, int row, int col);
void terminal_select_to(terminal_t *t, int row, int col);
int  terminal_is_selected(const terminal_t *t, int row, int col);

/* What the menu offers, the same as Ctrl+C and Ctrl+V */
void terminal_copy(terminal_t *t);             /* only if something is selected */
void terminal_paste(terminal_t *t);

#endif /* TERMINAL_H */
