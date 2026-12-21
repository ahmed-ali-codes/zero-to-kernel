/* ============================================================================
 * user/edit.c — MiniEdit, a full-screen text editor: edit [filename]
 *
 * The whole file is kept in one buffer, which grows as needed, and is written
 * back in one go on ESC.
 *
 * Keys:
 *   Any printable character  — insert at the cursor
 *   Arrow keys               — move the cursor
 *   Backspace                — delete the character before the cursor
 *   Enter                    — insert a newline
 *   ESC                      — save file and exit editor
 * ============================================================================ */

#include "lib.h"

/* --------------------------------------------------------------------------
 * Internal constants
 * -------------------------------------------------------------------------- */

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
  * -------------------------------------------------------------------------- */
static char *edit_buffer    = 0;
static int  edit_buffer_len = 0;
static int  edit_capacity   = 0;   /* size of edit_buffer */
static int  out_of_memory   = 0;   /* the last insert did not fit */
static int  cursor    = 0;
static int  text_top  = 0;
static int  first_row = 0;

/* The last screen row shows the cursor position and file size */
#define STATUS_ROW (SCREEN_ROWS - 1)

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
    set_color(COLOR_BLACK, COLOR_LIGHT_CYAN);
    print(" MiniEdit  |  ");
    print(filename);
    print("  |  [ESC] Save & Quit   [ARROWS] Move ");
    set_color(COLOR_WHITE, COLOR_BLACK);
    print_char('\n');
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
    set_color(COLOR_DARK_GREY, COLOR_BLACK);
    for (int i = 0; i < EDITOR_DIVIDER_WIDTH; i++) {
        print_char('-');
    }
    set_color(COLOR_WHITE, COLOR_BLACK);
    print_char('\n');
}

/* --------------------------------------------------------------------------
 * advance / locate / index_at
 *
 * Convert between buffer indexes and text positions. A text row ends at a
 * newline or after SCREEN_COLS characters, whichever comes first.
 * -------------------------------------------------------------------------- */
static void advance(char c, int *row, int *col)
{
    if (c == '\n' || ++(*col) >= SCREEN_COLS) {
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
 * put_row
 *
 * Puts `length` characters on a screen row and clears the rest of it.
 * -------------------------------------------------------------------------- */
static void put_row(int row, char *line, int length)
{
    while (length < SCREEN_COLS) line[length++] = ' ';
    put_at(row, 0, line, SCREEN_COLS);
}

/* --------------------------------------------------------------------------
 * draw_status
 *
 * Shows the cursor position and file size on the last screen row. The row
 * turns red when there is no memory left for more text.
 * -------------------------------------------------------------------------- */
static void draw_status(int row, int col)
{
    char line[SCREEN_COLS + 1];
    char number[16];

    strcpy(line, " Row ");
    itoa(row + 1, number, 10);
    strcat(line, number);
    strcat(line, ", Col ");
    itoa(col + 1, number, 10);
    strcat(line, number);
    strcat(line, "  |  ");
    itoa(edit_buffer_len, number, 10);
    strcat(line, number);
    strcat(line, out_of_memory ? " bytes - OUT OF MEMORY" : " bytes");

    set_color(out_of_memory ? COLOR_LIGHT_RED : COLOR_DARK_GREY, COLOR_BLACK);
    put_row(STATUS_ROW, line, strlen(line));
    set_color(COLOR_WHITE, COLOR_BLACK);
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
        char line[SCREEN_COLS + 1];
        int c = 0;
        while (index < edit_buffer_len && row == first_row + r) {
            char ch = edit_buffer[index++];
            if (ch != '\n') {
                line[c++] = (ch >= 32 && ch < 127) ? ch : ' ';
            }
            advance(ch, &row, &col);
        }
        put_row(text_top + r, line, c);
    }

    draw_status(cur_row, cur_col);
    move_cursor(text_top + cur_row - first_row, cur_col);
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
    int result = file_size(filename);
    if (result == ERR_NOT_FOUND) result = create_file(filename);
    if (result >= 0) result = load_file(filename, &edit_buffer);
    if (result < 0) {
        printf("Error: '%s': %s.\n", filename, error_text(result));
        return -1;
    }
    edit_buffer_len = result;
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
    char *bigger = malloc((size_t)capacity);
    if (!bigger) return -1;
    memcpy(bigger, edit_buffer, (size_t)edit_buffer_len + 1);
    free(edit_buffer);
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
    clear_screen();
    draw_editor_header(filename);
    draw_editor_divider();
    int col;
    get_cursor(&text_top, &col);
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
    char empty[SCREEN_COLS];
    put_row(STATUS_ROW, empty, 0);
    print_char('\n');
    draw_editor_divider();

    int bytes_written = write_file(filename, edit_buffer, (size_t)edit_buffer_len);
    if (bytes_written >= 0) {
        set_color(COLOR_LIGHT_GREEN, COLOR_BLACK);
        printf("  Saved: %s  (%d bytes)\n", filename, bytes_written);
        set_color(COLOR_WHITE, COLOR_BLACK);
        return 1;
    }

    set_color(COLOR_LIGHT_RED, COLOR_BLACK);
    printf("  Not saved (%s).", error_text(bytes_written));
    print(" Q: lose the changes, any other key: go back ");
    set_color(COLOR_WHITE, COLOR_BLACK);
    int key = read_key();
    print_char('\n');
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
        int key = read_key();
        if (key < 0) break; /* started in the background */

        if (key == KEY_ESC) {
            if (save(filename)) break;
            continue;
        }

        if (key == KEY_BACKSPACE) {
            handle_backspace_key();
        } else if (key == KEY_ENTER) {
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
            insert_char((char)key);
        }
    }
}

int main(int argc, char **argv)
{
    /* File names may contain spaces: put the arguments together again */
    char filename[256] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(filename) + strlen(argv[i]) + 2 > sizeof(filename)) break;
        if (i > 1) strcat(filename, " ");
        strcat(filename, argv[i]);
    }
    if (filename[0] == '\0') {
        print("Usage: edit [filename]\n");
        return 0;
    }

    if (load_file_or_create(filename) != 0) return 0;
    hold_output(1); /* background programs would write over the text */
    draw_screen(filename);
    cursor = edit_buffer_len;
    run_editor_input_loop(filename);
    return 0;
}
