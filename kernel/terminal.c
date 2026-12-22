/* ============================================================================
 * kernel/terminal.c — Text Terminals
 *
 * Purpose : Keeps the contents of each terminal and the keys typed into it.
 *           Changes are collected per row; screen_update() then draws them.
 * ============================================================================ */

#include "../include/terminal.h"
#include "../include/clipboard.h"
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
#define SERIAL_READY 0x20                         /* everything has been sent */
#define SERIAL_FIFO  16                           /* bytes that fit into it at once */

static void serial_put(uint8_t byte) {
    static int room = -1;
    if (room < 0) {
        outb(SERIAL_PORT + 1, 0);                 /* no interrupts */
        outb(SERIAL_PORT + 3, 0x80);              /* 115200 baud */
        outb(SERIAL_PORT, 1);
        outb(SERIAL_PORT + 1, 0);
        outb(SERIAL_PORT + 3, 0x03);              /* 8 bits, no parity, 1 stop bit */
        outb(SERIAL_PORT + 2, 0x07);              /* use the FIFO, start empty */
        room = 0;
    }
    if (room == 0) {
        /* Without a port, this reads 0xFF. Never wait forever. */
        for (int i = 0; i < 100000 && !(inb(SERIAL_PORT + 5) & SERIAL_READY); i++) { }
        room = SERIAL_FIFO;
    }
    outb(SERIAL_PORT, byte);
    room--;
}

static void serial_print(const char *text) {
    while (*text) serial_put((uint8_t)*text++);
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
        default:   serial_put((uint8_t)c); break;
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
    for (int col = 0; col < TERMINAL_MAX_COLS; col++) t->cells[row][col] = cell(t->color, ' ');
    t->wrapped[row] = 0;
}

static void clear(terminal_t *t) {
    for (int row = 0; row < TERMINAL_MAX_ROWS; row++) blank_row(t, row);
    t->selected = 0;
    t->view = t->row = t->col = 0;
    mark(t, 0, t->rows - 1);
}

/* New output ends scrolling back */
static void show_latest(terminal_t *t) {
    if (t->view == 0) return;
    t->view = 0;
    mark(t, 0, t->rows - 1);
}

/* Move the first row to the history and all others up */
static void scroll_up(terminal_t *t) {
    memcpy(t->history[t->history_head], t->cells[0], sizeof(t->cells[0]));
    t->history_wrapped[t->history_head] = t->wrapped[0];
    t->history_head = (t->history_head + 1) % HISTORY_LINES;
    if (t->history_count < HISTORY_LINES) t->history_count++;
    t->first_line++;
    memcpy(t->cells[0], t->cells[1], (uint32_t)(t->rows - 1) * sizeof(t->cells[0]));
    for (int row = 0; row < t->rows - 1; row++) t->wrapped[row] = t->wrapped[row + 1];
    blank_row(t, t->rows - 1);
}

/* The opposite, for when there is more room again */
static void scroll_down(terminal_t *t) {
    for (int row = t->rows - 1; row > 0; row--) {
        memcpy(t->cells[row], t->cells[row - 1], sizeof(t->cells[0]));
        t->wrapped[row] = t->wrapped[row - 1];
    }
    t->history_head = (t->history_head + HISTORY_LINES - 1) % HISTORY_LINES;
    t->history_count--;
    t->first_line--;
    memcpy(t->cells[0], t->history[t->history_head], sizeof(t->cells[0]));
    t->wrapped[0] = t->history_wrapped[t->history_head];
}

/* `wrapped`: only because this row is full */
static void next_line(terminal_t *t, int wrapped) {
    t->wrapped[t->row] = (uint8_t)(wrapped ? t->cols : 0);
    mark(t, t->row, t->row);                   /* the cursor leaves this row */
    t->col = 0;
    if (++t->row < t->rows) return;

    t->row = t->rows - 1;
    scroll_up(t);
    mark(t, 0, t->rows - 1);
}

static void put(terminal_t *t, char c) {
    show_latest(t);
    if (c == '\n') {
        next_line(t, 0);
    } else if (c == '\r') {
        t->col = 0;
    } else if (c == '\b') {
        if (t->col > 0) {
            t->col--;
        } else if (t->row > 0) {
            mark(t, t->row, t->row);
            t->row--;
            t->col = t->cols - 1;
        }
        t->cells[t->row][t->col] = cell(t->color, ' ');
    } else if (c == '\t') {
        int stop = (t->col + TAB_WIDTH) / TAB_WIDTH * TAB_WIDTH;
        while (t->col < stop) t->cells[t->row][t->col++] = cell(t->color, ' ');
        if (t->col >= t->cols) next_line(t, 1);
    } else {
        t->cells[t->row][t->col++] = cell(t->color, c);
        if (t->col >= t->cols) next_line(t, 1);
    }
    mark(t, t->row, t->row);
}

/* A line by its number, which has to be in the history or on the screen */
static const uint16_t *find_line(const terminal_t *t, int line) {
    if (line >= t->first_line) return t->cells[line - t->first_line];
    int back = t->first_line - line;
    return t->history[(t->history_head - back + HISTORY_LINES) % HISTORY_LINES];
}

static int line_wrapped(const terminal_t *t, int line) {
    if (line >= t->first_line) return t->wrapped[line - t->first_line];
    int back = t->first_line - line;
    return t->history_wrapped[(t->history_head - back + HISTORY_LINES) % HISTORY_LINES];
}

uint16_t terminal_cell(const terminal_t *t, int row, int col) {
    return find_line(t, t->first_line - t->view + row)[col];
}

void terminal_init(terminal_t *t) {
    memset(t, 0, sizeof(*t));
    t->rows  = TERMINAL_ROWS;
    t->cols  = TERMINAL_COLS;
    t->color = COLOR_LIGHT_GREY;
    clear(t);
}

static void add_key(terminal_t *t, char key) {
    if (t->key_head - t->key_tail == KEY_QUEUE) return;        /* full */
    t->keys[t->key_head % KEY_QUEUE] = key;
    t->key_head++;
    task_wake((const void *)t->keys);
}

/* --------------------------------------------------------------------------
 * Another size
 * -------------------------------------------------------------------------- */

/* Which of the new rows is which. They are counted from the oldest in the history. */
typedef struct {
    int rows, cols;                            /* the new size */
    int total;
    int top;                                   /* the first one on the screen */
    int cursor_row, cursor_col;
} layout_t;

static int is_blank(uint16_t c) {
    return (c & 0xF0FF) == ' ';                /* on black */
}

/* Where a new row belongs in `t`, NULL if there is no place for it any more */
static uint16_t *place(terminal_t *t, const layout_t *l, int row, uint8_t **wrapped) {
    int start = l->top > HISTORY_LINES ? l->top - HISTORY_LINES : 0;
    if (row < start || row >= l->top + l->rows) return 0;
    *wrapped = row < l->top ? &t->history_wrapped[row - start] : &t->wrapped[row - l->top];
    return row < l->top ? t->history[row - start] : t->cells[row - l->top];
}

/* Divide all lines of `old` into rows again, up to the row `last` of the screen.
 * Without `t`, only find out what is where. */
static void lay_out(const terminal_t *old, int last, layout_t *l, terminal_t *t) {
    int row = 0, end = old->first_line + last + 1;
    for (int line = old->first_line - old->history_count; line < end; ) {
        /* All rows that this text takes up now, and how long it is */
        int next = line, size = 0, length = 0, cursor = -1, top = -1, more = 1;
        for (; more; next++) {
            const uint16_t *cells = find_line(old, next);
            int wrapped = line_wrapped(old, next);
            int width   = wrapped ? wrapped : TERMINAL_MAX_COLS;
            if (next == old->first_line)            top    = size;
            if (next == old->first_line + old->row) cursor = size + old->col;
            for (int col = 0; col < width; col++) {
                if (!is_blank(cells[col])) length = size + col + 1;
            }
            size += width;
            more  = wrapped && next + 1 < end;
        }
        if (cursor > length) length = cursor;
        int count = length ? (length + l->cols - 1) / l->cols : 1;
        if (cursor >= 0 && cursor / l->cols == count) count++;      /* after a full row */

        if (t) {
            uint8_t *wrapped;
            for (int i = 0; i < count; i++) {
                uint16_t *to = place(t, l, row + i, &wrapped);
                if (!to) continue;
                for (int col = 0; col < TERMINAL_MAX_COLS; col++) to[col] = cell(t->color, ' ');
                *wrapped = (uint8_t)(i + 1 < count ? l->cols : 0);
            }
            for (int at = 0, from = line; from < next; from++) {
                const uint16_t *cells = find_line(old, from);
                int width = line_wrapped(old, from) ? line_wrapped(old, from) : TERMINAL_MAX_COLS;
                for (int col = 0; col < width && at < length; col++, at++) {
                    uint16_t *to = place(t, l, row + at / l->cols, &wrapped);
                    if (to) to[at % l->cols] = cells[col];
                }
            }
        } else {
            if (top >= 0) l->top = row + (top / l->cols < count ? top / l->cols : count - 1);
            if (cursor >= 0) {
                l->cursor_row = row + cursor / l->cols;
                l->cursor_col = cursor % l->cols;
            }
        }
        row += count;
        line = next;
    }
    l->total = row;
}

/* Returns 0 if there is no memory for it */
static int wrap_again(terminal_t *t, int rows, int cols) {
    terminal_t *old = kmalloc(sizeof(*old));
    if (!old) return 0;
    memcpy(old, t, sizeof(*old));

    int last = t->rows - 1;                    /* the last row with something in it */
    for (; last > t->row; last--) {
        int col = 0;
        while (col < TERMINAL_MAX_COLS && is_blank(t->cells[last][col])) col++;
        if (col < TERMINAL_MAX_COLS) break;
    }
    layout_t l = {rows, cols, 0, 0, 0, 0};
    lay_out(old, last, &l, 0);

    /* If the screen was full, show the end of the text, and as much of what is before
     * it as there is room for. If not, the first row stays unless the text is too
     * long now. The cursor always stays. */
    if (last == t->rows - 1 || l.top < l.total - rows) l.top = l.total - rows;
    if (l.top > l.cursor_row) l.top = l.cursor_row;
    if (l.top < 0) l.top = 0;

    for (int row = 0; row < TERMINAL_MAX_ROWS; row++) blank_row(t, row);
    lay_out(old, last, &l, t);
    kfree(old);
    t->history_count = l.top < HISTORY_LINES ? l.top : HISTORY_LINES;
    t->history_head  = t->history_count % HISTORY_LINES;
    t->first_line    = l.top;
    t->rows     = rows;
    t->cols     = cols;
    t->row      = l.cursor_row - l.top;
    t->col      = l.cursor_col;
    t->selected = 0;                           /* its places are others now */
    return 1;
}

/* Every row stays as it is; the end is not shown if there is no room for it */
static void cut_off(terminal_t *t, int rows, int cols) {
    /* Keep the row with the cursor. If it is the last one, rows that did not
     * fit any more come back when there is room. */
    int at_end = t->row == t->rows - 1;
    while (t->row >= rows) {
        scroll_up(t);
        t->row--;
    }
    for (int row = t->rows; row < rows; row++) blank_row(t, row);
    int added = rows - t->rows;
    t->rows = rows;
    for (; at_end && added > 0 && t->history_count > 0; added--) {
        scroll_down(t);
        t->row++;
    }
    t->cols = cols;
    if (t->col >= cols) t->col = cols - 1;
}

void terminal_resize(terminal_t *t, int rows, int cols) {
    if (rows < TERMINAL_MIN_ROWS || rows > TERMINAL_MAX_ROWS ||
        cols < TERMINAL_MIN_COLS || cols > TERMINAL_MAX_COLS) return;
    uint32_t flags = interrupts_off();
    show_latest(t);
    /* Full-screen programs draw everything again themselves */
    if (t->held_by || !wrap_again(t, rows, cols)) cut_off(t, rows, cols);
    t->dirty_first = 0;
    t->dirty_last  = rows - 1;
    if (t->held_by && t->held_by == t->foreground) add_key(t, KEY_RESIZE);
    screen_update(t);
    interrupts_restore(flags);
}

void terminal_emergency(void) {
    terminal_resize(&boot_terminal, TERMINAL_ROWS, TERMINAL_COLS);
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
    if (row >= 0 && row < t->rows) t->row = row;
    if (col >= 0 && col < t->cols) t->col = col;
    mark(t, t->row, t->row);
    screen_update(t);
}

int terminal_row(void) { return own() ? own()->row : 0; }
int terminal_col(void) { return own() ? own()->col : 0; }

int terminal_size(void) {
    const terminal_t *t = own();
    return t ? t->rows * 256 + t->cols : TERMINAL_ROWS * 256 + TERMINAL_COLS;
}

void terminal_put_at(int row, int col, const char *text, size_t len) {
    terminal_t *t = own();
    if (!t || row < 0 || row >= t->rows || col < 0) return;
    show_latest(t);
    for (size_t i = 0; i < len && col < t->cols; i++, col++) {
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
    mark(t, 0, t->rows - 1);
    screen_update(t);
}

/* --------------------------------------------------------------------------
 * Copy and paste
 * -------------------------------------------------------------------------- */
void terminal_select_from(terminal_t *t, int row, int col) {
    if (t->selected) mark(t, 0, t->rows - 1);
    t->selected  = 0;
    t->from_line = t->first_line - t->view + row;
    t->from_col  = col;
}

void terminal_select_to(terminal_t *t, int row, int col) {
    int line = t->first_line - t->view + row;
    if (!t->selected && line == t->from_line && col == t->from_col) return;
    t->selected = 1;
    t->to_line  = line;
    t->to_col   = col;
    mark(t, 0, t->rows - 1);
}

/* The selected part of a line: from *first up to and including *last */
static int selected_part(const terminal_t *t, int line, int *first, int *last) {
    int back = t->to_line < t->from_line || (t->to_line == t->from_line && t->to_col < t->from_col);
    int start_line = back ? t->to_line : t->from_line, start_col = back ? t->to_col : t->from_col;
    int end_line   = back ? t->from_line : t->to_line, end_col   = back ? t->from_col : t->to_col;
    if (!t->selected || line < start_line || line > end_line) return 0;
    *first = line == start_line ? start_col : 0;
    *last  = line == end_line && end_col < t->cols ? end_col : t->cols - 1;
    return 1;
}

int terminal_is_selected(const terminal_t *t, int row, int col) {
    int first, last;
    return selected_part(t, t->first_line - t->view + row, &first, &last) &&
           col >= first && col <= last;
}

void terminal_copy(terminal_t *t) {
    if (!t->selected) return;
    char *text = kmalloc((HISTORY_LINES + TERMINAL_MAX_ROWS) * (TERMINAL_MAX_COLS + 1));
    if (!text) return;
    uint32_t length = 0, end = 0;                  /* `end`: without spaces at the end */
    for (int line = t->first_line - t->history_count; line < t->first_line + t->rows; line++) {
        int first, last, ignored;
        if (!selected_part(t, line, &first, &last)) continue;
        const uint16_t *cells = find_line(t, line);
        for (int col = first; col <= last; col++) {
            char c = (char)cells[col];
            text[length++] = c >= 32 && c < 127 ? c : ' ';
            if (text[length - 1] != ' ') end = length;
        }
        if (line_wrapped(t, line) && last == t->cols - 1) continue;    /* goes on */
        length = end;
        if (selected_part(t, line + 1, &ignored, &ignored)) text[length++] = '\n';
        end = length;
    }
    clipboard_set(text, length);
    kfree(text);
    t->selected = 0;
    mark(t, 0, t->rows - 1);
    screen_update(t);
}

void terminal_paste(terminal_t *t) {
    if (!clipboard_length()) return;
    t->pasting       = 1;
    t->paste_at      = 0;
    t->paste_version = clipboard_version();
    task_wake((const void *)t->keys);
}

/* The next key, or 0 if there is none */
static int next_key(terminal_t *t) {
    while (t->pasting) {
        if (t->paste_version != clipboard_version() || t->paste_at >= clipboard_length()) {
            t->pasting = 0;
            break;
        }
        char c = clipboard_text()[t->paste_at++];
        if (c == '\n') return KEY_ENTER;
        if (c == '\t') return ' ';
        if (c >= 32 && c < 127) return c;
    }
    if (t->key_head == t->key_tail) return 0;
    return (uint8_t)t->keys[t->key_tail++ % KEY_QUEUE];
}

/* Ctrl+C: stop the program and whatever is still being pasted */
static void interrupt(terminal_t *t) {
    t->pasting = 0;
    if (t->foreground && t->foreground != t->shell) task_kill(t->foreground);
}

void terminal_key(terminal_t *t, char key, int modifiers) {
    int shift = modifiers & MOD_SHIFT;

    if (modifiers & MOD_CTRL) {
        if (key == 'c' && t->selected) terminal_copy(t);
        else if (key == 'c') interrupt(t);
        if (key == 'v') terminal_paste(t);
        if (key == 'r') add_key(t, KEY_SEARCH);
        return;
    }
    if (key == KEY_PAGE_UP)                    terminal_scroll(t, SCROLL_PAGE);
    else if (key == KEY_PAGE_DOWN)             terminal_scroll(t, -SCROLL_PAGE);
    else if (key == KEY_UP_ARROW && shift)     terminal_scroll(t, 1);
    else if (key == KEY_DOWN_ARROW && shift)   terminal_scroll(t, -1);
    else {
        if (t->selected) {
            t->selected = 0;
            mark(t, 0, t->rows - 1);
        }
        add_key(t, key);
    }
}

int terminal_read_key(void) {
    terminal_t *t = own();
    if (!t || t->foreground != task_id()) return ERR_FAILED;

    int key = 0;
    __asm__ volatile ("cli");       /* so no key arrives just before waiting */
    while (!task_is_killed() && !(key = next_key(t))) task_wait((const void *)t->keys);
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
