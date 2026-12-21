/* ============================================================================
 * kernel/terminal.c — Text Terminals
 *
 * Purpose : Keeps the contents of each terminal and the keys typed into it.
 *           Changes are collected per row; screen_update() then draws them.
 * ============================================================================ */

#include "../include/terminal.h"
#include "../include/format.h"
#include "../include/idt.h"
#include "../include/keys.h"
#include "../include/memory.h"
#include "../include/pic.h"
#include "../include/screen.h"
#include "../include/syscall.h"
#include "../include/task.h"

#define TAB_WIDTH    8
#define SCROLL_PAGE  10
#define SERIAL_PORT  0x3F8

terminal_t boot_terminal;
static int emergency = 0;

/* The terminal of the running task. NULL if it has none: it was not started
 * from a terminal, or that terminal was closed. */
static terminal_t *own(void) {
    return emergency ? &boot_terminal : task_terminal();
}

/* --------------------------------------------------------------------------
 * Serial port
 * -------------------------------------------------------------------------- */
static void serial_print(const char *text) {
    while (*text) outb(SERIAL_PORT, (uint8_t)*text++);
}

/* The box characters have other codes outside of MiniOS */
static void serial_char(char c) {
    switch ((uint8_t)c) {
        case '\n': serial_print("\r\n");         break;
        case '\b': serial_print("\b \b");        break;
        case 179:  serial_print("\xE2\x94\x82"); break;   /* │ */
        case 192:  serial_print("\xE2\x94\x94"); break;   /* └ */
        case 195:  serial_print("\xE2\x94\x9C"); break;   /* ├ */
        case 196:  serial_print("\xE2\x94\x80"); break;   /* ─ */
        default:   outb(SERIAL_PORT, (uint8_t)c); break;
    }
}

/* --------------------------------------------------------------------------
 * The grid
 * -------------------------------------------------------------------------- */
static uint16_t cell(uint8_t color, char c) {
    return (uint16_t)((uint16_t)color << 8 | (uint8_t)c);
}

static void mark(terminal_t *t, int first, int last) {
    if (first < t->dirty_first) t->dirty_first = first;
    if (last > t->dirty_last)   t->dirty_last  = last;
}

static void blank_row(terminal_t *t, int row) {
    for (int col = 0; col < TERMINAL_COLS; col++) t->cells[row][col] = cell(t->color, ' ');
}

static void clear(terminal_t *t) {
    for (int row = 0; row < TERMINAL_ROWS; row++) blank_row(t, row);
    t->view = t->row = t->col = 0;
    mark(t, 0, TERMINAL_ROWS - 1);
}

/* New output ends scrolling back */
static void show_latest(terminal_t *t) {
    if (t->view == 0) return;
    t->view = 0;
    mark(t, 0, TERMINAL_ROWS - 1);
}

static void next_line(terminal_t *t) {
    mark(t, t->row, t->row);                   /* the cursor leaves this row */
    t->col = 0;
    if (++t->row < TERMINAL_ROWS) return;

    t->row = TERMINAL_ROWS - 1;
    memcpy(t->history[t->history_head], t->cells[0], sizeof(t->cells[0]));
    t->history_head = (t->history_head + 1) % HISTORY_LINES;
    if (t->history_count < HISTORY_LINES) t->history_count++;
    memcpy(t->cells[0], t->cells[1], sizeof(t->cells) - sizeof(t->cells[0]));
    blank_row(t, t->row);
    mark(t, 0, TERMINAL_ROWS - 1);
}

static void put(terminal_t *t, char c) {
    show_latest(t);
    if (c == '\n') {
        next_line(t);
    } else if (c == '\r') {
        t->col = 0;
    } else if (c == '\b') {
        if (t->col > 0) {
            t->col--;
        } else if (t->row > 0) {
            mark(t, t->row, t->row);
            t->row--;
            t->col = TERMINAL_COLS - 1;
        }
        t->cells[t->row][t->col] = cell(t->color, ' ');
    } else if (c == '\t') {
        int stop = (t->col + TAB_WIDTH) / TAB_WIDTH * TAB_WIDTH;
        while (t->col < stop) t->cells[t->row][t->col++] = cell(t->color, ' ');
        if (t->col >= TERMINAL_COLS) next_line(t);
    } else {
        t->cells[t->row][t->col++] = cell(t->color, c);
        if (t->col >= TERMINAL_COLS) next_line(t);
    }
    mark(t, t->row, t->row);
}

uint16_t terminal_cell(const terminal_t *t, int row, int col) {
    if (row >= t->view) return t->cells[row - t->view][col];
    int line = t->history_head - t->view + row;
    return t->history[(line + HISTORY_LINES) % HISTORY_LINES][col];
}

void terminal_init(terminal_t *t) {
    memset(t, 0, sizeof(*t));
    t->color = COLOR_LIGHT_GREY;
    clear(t);
}

void terminal_emergency(void) {
    emergency = 1;
    screen_emergency();
}

/* --------------------------------------------------------------------------
 * Output
 * -------------------------------------------------------------------------- */
void terminal_write(const char *data, size_t len) {
    uint32_t flags = interrupts_off();         /* a key could scroll this terminal */
    terminal_t *t = own();
    for (size_t i = 0; i < len; i++) {
        serial_char(data[i]);
        if (t) put(t, data[i]);
    }
    if (t) screen_update(t);
    interrupts_restore(flags);
}

void terminal_putchar(char c)              { terminal_write(&c, 1); }
void terminal_writestring(const char *str) { terminal_write(str, strlen(str)); }

static void put_formatted(char c, void *ctx) {
    (void)ctx;
    terminal_putchar(c);
}

void terminal_printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    format_text(put_formatted, 0, fmt, args);
    va_end(args);
}

void terminal_clear(void) {
    terminal_t *t = own();
    if (!t) return;
    clear(t);
    screen_update(t);
}

void terminal_setcolor(vga_color_t fg, vga_color_t bg) {
    terminal_t *t = own();
    if (t) t->color = (uint8_t)((bg << 4) | (fg & 0x0F));
}

void terminal_setcursor(int row, int col) {
    terminal_t *t = own();
    if (!t) return;
    mark(t, t->row, t->row);
    if (row >= 0 && row < TERMINAL_ROWS) t->row = row;
    if (col >= 0 && col < TERMINAL_COLS) t->col = col;
    mark(t, t->row, t->row);
    screen_update(t);
}

int terminal_row(void) { return own() ? own()->row : 0; }
int terminal_col(void) { return own() ? own()->col : 0; }

void terminal_put_at(int row, int col, const char *text, size_t len) {
    terminal_t *t = own();
    if (!t || row < 0 || row >= TERMINAL_ROWS || col < 0) return;
    show_latest(t);
    for (size_t i = 0; i < len && col < TERMINAL_COLS; i++, col++) {
        t->cells[row][col] = cell(t->color, text[i]);
    }
    mark(t, row, row);
    screen_update(t);
}

/* --------------------------------------------------------------------------
 * Keys
 * -------------------------------------------------------------------------- */
void terminal_scroll(terminal_t *t, int lines) {
    int view = t->view + lines;
    if (view > t->history_count) view = t->history_count;
    if (view < 0) view = 0;
    if (view == t->view) return;
    t->view = view;
    mark(t, 0, TERMINAL_ROWS - 1);
    screen_update(t);
}

void terminal_key(terminal_t *t, char key, int modifiers) {
    int shift = modifiers & MOD_SHIFT;

    if (key == KEY_PAGE_UP)                    terminal_scroll(t, SCROLL_PAGE);
    else if (key == KEY_PAGE_DOWN)             terminal_scroll(t, -SCROLL_PAGE);
    else if (key == KEY_UP_ARROW && shift)     terminal_scroll(t, 1);
    else if (key == KEY_DOWN_ARROW && shift)   terminal_scroll(t, -1);
    else if (key == KEY_INTERRUPT) {
        if (t->foreground && t->foreground != t->shell) task_kill(t->foreground);
    } else if (t->key_head - t->key_tail < KEY_QUEUE) {     /* dropped if full */
        t->keys[t->key_head % KEY_QUEUE] = key;
        t->key_head++;
        task_wake((const void *)t->keys);
    }
}

int terminal_read_key(void) {
    terminal_t *t = own();
    if (!t || t->foreground != task_id()) return ERR_FAILED;

    int key = 0;
    __asm__ volatile ("cli");       /* so no key arrives just before waiting */
    while (t->key_head == t->key_tail && !task_is_killed()) task_wait((const void *)t->keys);
    if (t->key_head != t->key_tail) {
        key = (uint8_t)t->keys[t->key_tail % KEY_QUEUE];
        t->key_tail++;
    }
    __asm__ volatile ("sti");
    return key;
}

void terminal_hold(int on) {
    terminal_t *t = own();
    if (!t) return;
    if (on && !t->held_by) t->held_by = task_id();
    if (!on && t->held_by == task_id()) {
        t->held_by = 0;
        task_wake(&t->held_by);
    }
}

void terminal_wait_for_turn(void) {
    terminal_t *t = own();
    while (t && t->held_by && t->foreground != task_id() && !task_is_killed()) {
        task_wait(&t->held_by);
    }
}
