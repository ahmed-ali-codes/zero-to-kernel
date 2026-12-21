/* ============================================================================
 * kernel/editor.c — MiniEdit Text Editor
 *
 * Purpose  : A lightweight, interactive, full-screen text editor for MiniOS.
 *            Launched by the shell command 'edit [filename]'.
 *
 * Design overview:
 *   The editor keeps the entire file content in a single in-memory buffer
 *   while the user types.  On ESC the buffer is flushed to the filesystem
 *   in one write.  The buffer grows as needed, so the file size is only
 *   limited by free memory.
 *
 *   The implementation is split into small, single-purpose functions so that
 *   each piece of behaviour is easy to read, test, and change independently:
 *
 *     load_file_or_create()      — fill the buffer from disk (or start fresh)
 *     draw_editor_header()       — render the top status/hint bar
 *     draw_editor_divider()      — render the separator line
 *     advance()                  — screen position after one character
 *     locate()                   — screen position of a buffer index
 *     index_at()                 — buffer index of a screen position
 *     render()                   — redraw the text, status row and cursor
 *     insert_char()              — insert a character at the cursor
 *     handle_backspace_key()     — erase the character before the cursor
 *     move_vertical()            — move the cursor up or down one row
 *     save()                     — write buffer to disk, print outcome
 *     run_editor_input_loop()    — block on keyboard until ESC is pressed
 *     editor_open()              — public entry point (called by shell)
 *
 * Key bindings:
 *   Any printable character  — insert at the cursor
 *   Arrow keys               — move the cursor
 *   Backspace  (ASCII  8)    — delete the character before the cursor
 *   Enter      (ASCII 13/10) — insert a newline
 *   ESC        (ASCII 27)    — save file and exit editor
 * ============================================================================ */

#include "../include/editor.h"
#include "../include/filesystem.h"
#include "../include/keyboard.h"
#include "../include/memory.h"
#include "../include/screen.h"

/* --------------------------------------------------------------------------
 * Internal constants
 * -------------------------------------------------------------------------- */

/* ASCII control codes used by the editor */
#define KEY_ESC            27
#define KEY_BACKSPACE       8
#define KEY_CARRIAGE_RETURN '\r'
#define KEY_NEWLINE         '\n'

/* Width of the divider line (matches the 80-column VGA text mode width) */
#define EDITOR_DIVIDER_WIDTH 80

/* --------------------------------------------------------------------------
 * Internal state
 *
 * edit_buffer holds the file contents while the editor is running.
 * edit_buffer_len tracks how many bytes are currently in the buffer.
 * cursor is the index the next character is inserted at (0..edit_buffer_len).
 * text_top is the first screen row used for text, first_row the first text
 * row currently shown there (non-zero once the text is taller than the screen).
 * All are reset at the start of every editor_open() call.
 * -------------------------------------------------------------------------- */
static char *edit_buffer    = 0;
static int  edit_buffer_len = 0;
static int  edit_capacity   = 0;   /* size of edit_buffer */
static int  out_of_memory   = 0;   /* the last insert did not fit */
static int  cursor    = 0;
static int  text_top  = 0;
static int  first_row = 0;

/* The last screen row shows the cursor position and file size */
#define STATUS_ROW (TERMINAL_ROWS - 1)

/* --------------------------------------------------------------------------
 * draw_editor_header
 *
 * Renders the top status bar of the editor.  The bar is drawn in inverted
 * colours (black text on cyan background) to visually separate it from the
 * editable content area, similar to how nano and micro look.
 *
 * Shows: editor name, the open filename, and keyboard shortcut hints.
 * -------------------------------------------------------------------------- */
static void draw_editor_header(const char *filename)
{
    terminal_setcolor(COLOR_BLACK, COLOR_LIGHT_CYAN);
    terminal_writestring(" MiniEdit  |  ");
    terminal_writestring(filename);
    terminal_writestring("  |  [ESC] Save & Quit   [ARROWS] Move ");
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    terminal_putchar('\n');
}

/* --------------------------------------------------------------------------
 * draw_editor_divider
 *
 * Renders a full-width horizontal line in dark grey.  Used twice: once
 * below the header to frame the content area, and once above the save
 * confirmation message when the editor closes.
 * -------------------------------------------------------------------------- */
static void draw_editor_divider(void)
{
    terminal_setcolor(COLOR_DARK_GREY, COLOR_BLACK);
    for (int i = 0; i < EDITOR_DIVIDER_WIDTH; i++) {
        terminal_putchar('-');
    }
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    terminal_putchar('\n');
}

/* --------------------------------------------------------------------------
 * advance / locate / index_at
 *
 * Convert between buffer indexes and text positions. A text row ends at a
 * newline or after TERMINAL_COLS characters, whichever comes first.
 * -------------------------------------------------------------------------- */
static void advance(char c, int *row, int *col)
{
    if (c == '\n' || ++(*col) >= TERMINAL_COLS) {
        (*row)++;
        *col = 0;
    }
}

static void locate(int index, int *row, int *col)
{
    *row = 0;
    *col = 0;
    for (int i = 0; i < index; i++) {
        advance(edit_buffer[i], row, col);
    }
}

/* Index of the character at (row, col), or the end of that row if shorter */
static int index_at(int row, int col)
{
    int r = 0, c = 0, best = 0;
    for (int i = 0; i <= edit_buffer_len; i++) {
        if (r > row || (r == row && c > col)) break;
        best = i;
        if (i < edit_buffer_len) advance(edit_buffer[i], &r, &c);
    }
    return best;
}

/* --------------------------------------------------------------------------
 * draw_status
 *
 * Shows the cursor position and file size on the last screen row. The row
 * turns red when there is no memory left for more text.
 * -------------------------------------------------------------------------- */
static int put_text(int col, const char *s)
{
    while (*s) terminal_putat(STATUS_ROW, col++, *s++);
    return col;
}

static int put_number(int col, int n)
{
    char digits[16];
    itoa(n, digits, 10);
    return put_text(col, digits);
}

static void draw_status(int row, int col)
{
    int x = 0;

    terminal_setcolor(out_of_memory ? COLOR_LIGHT_RED : COLOR_DARK_GREY, COLOR_BLACK);
    x = put_text(x, " Row ");
    x = put_number(x, row + 1);
    x = put_text(x, ", Col ");
    x = put_number(x, col + 1);
    x = put_text(x, "  |  ");
    x = put_number(x, edit_buffer_len);
    x = put_text(x, out_of_memory ? " bytes - OUT OF MEMORY" : " bytes");
    while (x < TERMINAL_COLS) terminal_putat(STATUS_ROW, x++, ' ');
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
}

/* --------------------------------------------------------------------------
 * render
 *
 * Redraws the text area and places the hardware cursor, scrolling the text
 * so that the cursor row is always visible.
 * -------------------------------------------------------------------------- */
static void render(void)
{
    int visible = STATUS_ROW - text_top;
    int cur_row, cur_col;
    locate(cursor, &cur_row, &cur_col);

    if (cur_row < first_row) first_row = cur_row;
    if (cur_row >= first_row + visible) first_row = cur_row - visible + 1;

    int index = 0, row = 0, col = 0;
    while (index < edit_buffer_len && row < first_row) {
        advance(edit_buffer[index++], &row, &col);
    }
    for (int r = 0; r < visible; r++) {
        int c = 0;
        while (index < edit_buffer_len && row == first_row + r) {
            char ch = edit_buffer[index++];
            if (ch != '\n') {
                terminal_putat(text_top + r, c++, (ch >= 32 && ch < 127) ? ch : ' ');
            }
            advance(ch, &row, &col);
        }
        while (c < TERMINAL_COLS) terminal_putat(text_top + r, c++, ' ');
    }

    draw_status(cur_row, cur_col);
    terminal_setcursor(text_top + cur_row - first_row, cur_col);
}

/* --------------------------------------------------------------------------
 * load_file_or_create
 *
 * Reads the named file into edit_buffer, creating an empty file first if
 * there is none. Returns 0 on success; prints an error and returns -1
 * otherwise.
 * -------------------------------------------------------------------------- */
static int load_file_or_create(const char *filename)
{
    /* File does not exist — create it as an empty file */
    if (fs_size(filename) < 0 && fs_create(filename) != 0) return -1;

    edit_buffer = fs_load(filename, &edit_buffer_len);
    if (!edit_buffer) {
        terminal_printf("Error: could not read '%s'\n", filename);
        return -1;
    }
    edit_capacity = edit_buffer_len + 1;
    out_of_memory = 0;
    return 0;
}

/* --------------------------------------------------------------------------
 * insert_char
 *
 * Inserts a character (or newline) at the cursor and moves the rest of the
 * text along. Ignored when memory runs out; the status row shows why.
 * -------------------------------------------------------------------------- */
static int grow_buffer(void)
{
    int capacity = edit_capacity * 2 + 256;
    char *bigger = kmalloc((size_t)capacity);
    if (!bigger) return -1;
    memcpy(bigger, edit_buffer, (size_t)edit_buffer_len + 1);
    kfree(edit_buffer);
    edit_buffer   = bigger;
    edit_capacity = capacity;
    return 0;
}

static void insert_char(char c)
{
    if (edit_buffer_len + 1 >= edit_capacity && grow_buffer() < 0) {
        out_of_memory = 1;
        return;
    }
    for (int i = edit_buffer_len; i > cursor; i--) {
        edit_buffer[i] = edit_buffer[i - 1];
    }
    edit_buffer[cursor++] = c;
    edit_buffer[++edit_buffer_len] = '\0';
}

/* --------------------------------------------------------------------------
 * handle_backspace_key
 *
 * Removes the character before the cursor. Does nothing at the start.
 * -------------------------------------------------------------------------- */
static void handle_backspace_key(void)
{
    if (cursor == 0) return;
    cursor--;
    for (int i = cursor; i < edit_buffer_len; i++) {
        edit_buffer[i] = edit_buffer[i + 1];   /* also moves the final '\0' */
    }
    edit_buffer_len--;
    out_of_memory = 0;
}

/* --------------------------------------------------------------------------
 * move_vertical
 *
 * Moves the cursor one row up (-1) or down (+1), keeping its column where
 * the target row is long enough. Stays put on the first and last rows.
 * -------------------------------------------------------------------------- */
static void move_vertical(int direction)
{
    int row, col, last_row, last_col;
    locate(cursor, &row, &col);
    locate(edit_buffer_len, &last_row, &last_col);
    row += direction;
    if (row >= 0 && row <= last_row) cursor = index_at(row, col);
}

/* --------------------------------------------------------------------------
 * draw_screen
 *
 * Clears the screen and draws everything above the text.
 * -------------------------------------------------------------------------- */
static void draw_screen(const char *filename)
{
    terminal_clear();
    draw_editor_header(filename);
    draw_editor_divider();
    text_top = terminal_row();
}

/* --------------------------------------------------------------------------
 * save
 *
 * Writes the buffer back to the filesystem and prints the outcome. If that
 * fails, the user chooses between losing the changes and going back.
 * Returns 1 when the editor should close, 0 to keep editing.
 * -------------------------------------------------------------------------- */
static int save(const char *filename)
{
    /* Leave the text on screen and print the result below it */
    int old_cursor = cursor;
    cursor = edit_buffer_len;
    render();
    for (int c = 0; c < TERMINAL_COLS; c++) terminal_putat(STATUS_ROW, c, ' ');
    terminal_putchar('\n');
    draw_editor_divider();

    int bytes_written = fs_write(filename, edit_buffer, (size_t)edit_buffer_len);
    if (bytes_written >= 0) {
        terminal_setcolor(COLOR_LIGHT_GREEN, COLOR_BLACK);
        terminal_printf("  Saved: %s  (%d bytes)\n", filename, bytes_written);
        terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
        return 1;
    }

    terminal_setcolor(COLOR_LIGHT_RED, COLOR_BLACK);
    terminal_writestring("  Not saved. Q: lose the changes, any other key: go back ");
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    char key = keyboard_getchar();
    terminal_putchar('\n');
    if (key == 'q' || key == 'Q') return 1;

    cursor = old_cursor;
    draw_screen(filename);
    return 0;
}

/* --------------------------------------------------------------------------
 * run_editor_input_loop
 *
 * Blocks and reads keyboard input one character at a time, dispatching each
 * key to the right handler.  Runs until the user presses ESC and the file
 * is saved or given up.
 * -------------------------------------------------------------------------- */
static void run_editor_input_loop(const char *filename)
{
    while (1) {
        render();
        char key = keyboard_getchar();

        if (key == KEY_ESC) {
            if (save(filename)) break;
            continue;
        }

        if (key == KEY_BACKSPACE) {
            handle_backspace_key();
        } else if (key == KEY_CARRIAGE_RETURN || key == KEY_NEWLINE) {
            insert_char('\n');
        } else if (key == KEY_LEFT_ARROW) {
            if (cursor > 0) cursor--;
        } else if (key == KEY_RIGHT_ARROW) {
            if (cursor < edit_buffer_len) cursor++;
        } else if (key == KEY_UP_ARROW) {
            move_vertical(-1);
        } else if (key == KEY_DOWN_ARROW) {
            move_vertical(1);
        } else if (key >= 32 && key < 127) {
            insert_char(key);
        }
    }
}

/* --------------------------------------------------------------------------
 * editor_open  (public — declared in include/editor.h)
 *
 * The single entry point for the MiniEdit editor.  Called by the shell
 * when the user types 'edit [filename]'.
 *
 * Steps:
 *   1. Validate the filename.
 *   2. Load the file into the buffer (or create it if it does not exist).
 *   3. Clear the screen and draw the editor UI.
 *   4. Place the cursor at the end of any existing text.
 *   5. Hand off to the input loop and wait for ESC.
 * -------------------------------------------------------------------------- */
void editor_open(const char *filename)
{
    if (!filename || *filename == '\0') {
        terminal_writestring("Usage: edit [filename]\n");
        return;
    }

    /* Step 1: Prepare the file buffer */
    if (load_file_or_create(filename) != 0) {
        return; /* error already printed inside load_file_or_create */
    }

    /* Step 2: Draw the editor interface */
    draw_screen(filename);

    /* Step 3: Start at the end of any existing text */
    first_row = 0;
    cursor    = edit_buffer_len;

    /* Step 4: Run until the user presses ESC */
    run_editor_input_loop(filename);
    kfree(edit_buffer);
    edit_buffer = 0;
}
