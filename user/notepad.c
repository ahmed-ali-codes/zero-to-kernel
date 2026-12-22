/* ============================================================================
 * notepad [file] — text editor in a window
 *
 * The text is one block of memory. replace() makes every change, so that
 * there is only one place that has to remember how to undo it.
 *
 * Keys: Ctrl+N new, O open, S save, Z undo, Y redo, X cut, C copy, V paste,
 * A select all, F find, H replace, G go to a line, L line numbers. Shift with the arrow keys selects, and so does
 * dragging the mouse.
 * ============================================================================ */

#include "../include/menu.h"
#include "window.h"

#define TOOLBAR      32
#define STATUS       24
#define MARGIN       6
#define SCROLLBAR    8
#define TAB_WIDTH    4
#define SCROLL_ROWS  3
#define DOUBLE_MS    450
#define UNDO_MAX     200

#define PAPER        0xFBFBF8
#define INK          0x1C232B
#define BAR          0x2A333F
#define SELECTED     0xB5D0F5
#define FOUND        0xF7E08A
#define CARET        0x2F6FDE
#define QUESTION     0x8A3B12
#define THUMB        0x9AA6B4
#define NUMBERS_BAR  0xEFEFEA
#define NUMBER       0x8A94A0

static window_t window;
static char     name[PATH_MAX] = "";         /* "" = not saved yet */
static char     message[160] = "";

static char *text = NULL;
static int   length = 0, capacity = 0;
static int   modified = 0;

static int   cursor = 0, anchor = 0;         /* the text between them is selected */
static int   wanted_col = -1;                /* when moving up and down */

/* Where each row on the screen starts. Long lines take up several rows. */
static int  *starts = NULL;
static int   row_count = 0, row_room = 0;
static int   first_row = 0;
static int   line_count = 1;                 /* as the user counts: up to each Enter */
static int   numbers_on = 1;                 /* the numbers of the lines on the left */

static menu_t menu;                          /* after a right click */

/* --------------------------------------------------------------------------
 * Rows
 * -------------------------------------------------------------------------- */
static int number_columns(void) {
    int digits = 1;
    for (int n = line_count; n >= 10; n /= 10) digits++;
    return digits < 3 ? 3 : digits;
}

/* Where the text starts */
static int text_left(void) {
    return numbers_on ? 2 * MARGIN + number_columns() * FONT_WIDTH + 2 : MARGIN;
}

static int columns(void) {
    return (window.surface.width - text_left() - MARGIN - SCROLLBAR) / FONT_WIDTH;
}

static int rows_shown(void) {
    return (window.surface.height - TOOLBAR - STATUS - MARGIN) / FONT_HEIGHT;
}

/* Columns that a character takes up if it stands in column `col` */
static int width_of(char c, int col) {
    if (c == '\t') return TAB_WIDTH - col % TAB_WIDTH;
    return c == '\r' ? 0 : 1;
}

static void add_row(int start) {
    if (row_count == row_room) {
        int  room = row_room * 2 + 256;
        int *more = malloc((size_t)room * sizeof(int));
        if (!more) return;                   /* the rest is not shown */
        if (starts) memcpy(more, starts, (size_t)row_count * sizeof(int));
        free(starts);
        starts   = more;
        row_room = room;
    }
    starts[row_count++] = start;
}

/* The number of the line that a character is in, from 1 on */
static int line_of(int index) {
    int line = 1;
    for (int i = 0; i < index; i++) line += text[i] == '\n';
    return line;
}

/* A row ends after a space or tab if it has one, so that words stay whole. The space
 * behind a word that just fits may stand in the margin. */
static void find_rows(void) {
    line_count = line_of(length);            /* the room for the numbers depends on it */
    int col = 0, limit = columns(), word = 0;    /* where the last word of the row starts */
    row_count = 0;
    add_row(0);
    for (int i = 0; i < length; i++) {
        if (text[i] == '\n') {
            add_row(i + 1);
            col  = 0;
            word = i + 1;
            continue;
        }
        int width = width_of(text[i], col), space = text[i] == ' ' || text[i] == '\t';
        if (width && col + width > limit && !(text[i] == ' ' && col == limit)) {
            if (!space && word > starts[row_count - 1]) i = word;
            add_row(i);
            col   = 0;
            word  = i;
            space = text[i] == ' ' || text[i] == '\t';
            width = width_of(text[i], 0);
        }
        col += width;
        if (space) word = i + 1;
    }
}

static int row_of(int index) {
    int low = 0, high = row_count - 1;
    while (low < high) {
        int middle = (low + high + 1) / 2;
        if (starts[middle] <= index) low = middle;
        else high = middle - 1;
    }
    return low;
}

/* Where the characters of a row end; a newline there is not included */
static int row_end(int row) {
    if (row + 1 >= row_count) return length;
    int end = starts[row + 1];
    return text[end - 1] == '\n' ? end - 1 : end;
}

static int column_of(int index) {
    int col = 0;
    for (int i = starts[row_of(index)]; i < index; i++) col += width_of(text[i], col);
    return col;
}

/* Like column_of(), but a long line counts as one */
static int column_in_line(int index) {
    int col = 0, start = index;
    while (start > 0 && text[start - 1] != '\n') start--;
    for (int i = start; i < index; i++) col += width_of(text[i], col);
    return col;
}

/* The character at a column, or the end of the row */
static int index_at(int row, int col) {
    if (row < 0) return 0;
    if (row >= row_count) return length;
    int i = starts[row], end = row_end(row), at = 0;
    while (i < end) {
        at += width_of(text[i], at);
        if (at > col) break;
        i++;
    }
    /* The end of a row that goes on is the start of the next one */
    if (i == end && row + 1 < row_count && end == starts[row + 1] && i > starts[row]) i--;
    return i;
}

static void limit_scrolling(void) {
    if (first_row > row_count - rows_shown()) first_row = row_count - rows_shown();
    if (first_row < 0) first_row = 0;
}

static void show_cursor(void) {
    int row = row_of(cursor);
    if (row < first_row) first_row = row;
    if (row >= first_row + rows_shown()) first_row = row - rows_shown() + 1;
    limit_scrolling();
}

/* --------------------------------------------------------------------------
 * Changing the text
 * -------------------------------------------------------------------------- */
typedef struct {
    int   at;
    int   there;                             /* characters that are there now */
    char *other;                             /* what undo or redo puts there */
    int   other_length;
} change_t;

static change_t changes[UNDO_MAX];
static int      change_count = 0;            /* redo starts here */
static int      change_total = 0;
static int      saved_at = 0;                /* change_count when saved, or -1 */

static void forget_change(int index) {
    free(changes[index].other);
    for (int i = index; i < change_total - 1; i++) changes[i] = changes[i + 1];
    change_total--;
    if (index >= change_count) return;
    change_count--;
    if (saved_at >= 0) saved_at--;           /* -1: that state is out of reach */
}

static void forget_changes(void) {
    while (change_total) forget_change(change_total - 1);
    saved_at = 0;
}

static void say(const char *what, int error) {
    strcpy(message, "");
    strncat(message, what, 80);
    strcat(message, ": ");
    strcat(message, error_text(error));
}

/* Returns 0, or -1 without changing anything if there is no memory */
static int swap_text(int at, int remove, const char *insert, int count) {
    int rest = length - at - remove, total = length - remove + count;
    if (total + 1 > capacity) {
        int   room = total + total / 4 + 1024;
        char *more = malloc((size_t)room);
        if (!more) {
            say("Not changed", ERR_NO_MEMORY);
            return -1;
        }
        if (text) memcpy(more, text, (size_t)length);
        free(text);
        text     = more;
        capacity = room;
    }
    char *to = text + at + count, *from = text + at + remove;
    if (to < from) for (int i = 0; i < rest; i++) to[i] = from[i];
    if (to > from) for (int i = rest - 1; i >= 0; i--) to[i] = from[i];
    memcpy(text + at, insert, (size_t)count);
    length = total;
    return 0;
}

static void replace(int at, int remove, const char *insert, int count) {
    if (remove == 0 && count == 0) return;
    char *removed = NULL;
    if (remove) {
        removed = malloc((size_t)remove);
        if (!removed) {
            say("Not changed", ERR_NO_MEMORY);
            return;
        }
        memcpy(removed, text + at, (size_t)remove);
    }
    if (swap_text(at, remove, insert, count) < 0) {
        free(removed);
        return;
    }

    while (change_total > change_count) forget_change(change_total - 1);
    if (saved_at > change_count) saved_at = -1;       /* undone, now out of reach */

    /* Letters typed one after another are undone together, word by word */
    change_t *last = change_count ? &changes[change_count - 1] : NULL;
    int typed = count == 1 && !remove && insert[0] != ' ' && insert[0] != '\n';
    if (typed && last && last->there && last->at + last->there == at && saved_at != change_count) {
        last->there++;
    } else {
        if (change_count == UNDO_MAX) forget_change(0);
        changes[change_count++] = (change_t){at, count, removed, remove};
        change_total = change_count;
    }
    modified = 1;
    cursor = anchor = at + count;
    find_rows();
}

/* Undo a change, or do it again: what is there and the other text change places.
 * Returns 0, or -1 without changing anything if there is no memory. */
static int turn(change_t *c) {
    char *now = NULL;
    int   now_length = c->there;
    if (now_length) {
        now = malloc((size_t)now_length);
        if (!now) {
            say("Not changed", ERR_NO_MEMORY);
            return -1;
        }
        memcpy(now, text + c->at, (size_t)now_length);
    }
    if (swap_text(c->at, now_length, c->other ? c->other : "", c->other_length) < 0) {
        free(now);
        return -1;
    }
    free(c->other);
    c->there        = c->other_length;
    c->other        = now;
    c->other_length = now_length;
    cursor = anchor = c->at + c->there;
    find_rows();
    return 0;
}

static void undo(void) {
    if (change_count && turn(&changes[change_count - 1]) == 0) change_count--;
    modified = change_count != saved_at;
}

static void redo(void) {
    if (change_count < change_total && turn(&changes[change_count]) == 0) change_count++;
    modified = change_count != saved_at;
}

static int selection_start(void) { return cursor < anchor ? cursor : anchor; }
static int selection_size(void)  { return cursor < anchor ? anchor - cursor : cursor - anchor; }

static void insert_text(const char *new_text, int count) {
    replace(selection_start(), selection_size(), new_text, count);
}

static void copy(void) {
    if (!selection_size()) return;
    int result = copy_text(text + selection_start(), (size_t)selection_size());
    if (result < 0) say("Not copied", result);
}

static void paste(void) {
    char *copied;
    int count = paste_text(&copied);
    if (count < 0) {
        say("Not pasted", count);
        return;
    }
    insert_text(copied, count);
    free(copied);
}

/* --------------------------------------------------------------------------
 * Files, and the questions about them in the bottom line
 * -------------------------------------------------------------------------- */
enum { NEW, OPEN, SAVE, SAVE_AS, UNDO, REDO, CUT, COPY, PASTE, FIND, REPLACE, BUTTONS, QUIT, GO_TO, NUMBERS };
static const char *const labels[BUTTONS] = {
    "New", "Open", "Save", "Save as", "Undo", "Redo", "Cut", "Copy", "Paste", "Find", "Replace",
};

static enum { EDITING, NAMING, UNSAVED, FINDING, REPLACING, GOING } mode = EDITING;
static int  next_action;                     /* what to do after the question */
static char typed[PATH_MAX];

static void set_text(char *new_text, int new_length, const char *new_name) {
    free(text);
    text     = new_text;
    length   = new_length;
    capacity = new_length;                   /* load_file() makes room for a '\0' */
    strcpy(name, new_name);
    cursor = anchor = first_row = modified = 0;
    forget_changes();
    find_rows();
}

static void open_file(const char *path) {
    char *loaded;
    int   size = load_file(path, &loaded);
    if (size == ERR_NOT_FOUND) {
        set_text(NULL, 0, path);
        strcpy(message, "New file");
    } else if (size < 0) {
        say(path, size);
    } else {
        set_text(loaded, size, path);
    }
}

static void ask_name(int action) {
    mode = NAMING;
    next_action = action;
    strcpy(typed, action == SAVE_AS ? name : "");
}

/* Returns 1 if the text is on the disk now */
static int save(void) {
    int result = write_file(name, text ? text : "", (size_t)length);
    if (result < 0) {
        say("Not saved", result);
        return 0;
    }
    modified = 0;
    saved_at = change_count;
    strcpy(message, "Saved");
    return 1;
}

/* --------------------------------------------------------------------------
 * Finding and replacing
 * -------------------------------------------------------------------------- */
static char needle[PATH_MAX] = "";           /* kept for the next time */
static char new_word[PATH_MAX] = "";         /* what comes in its place */
static int  replacing;                       /* Enter goes on to REPLACING */
static int  find_from;                       /* where the cursor was at first */
static int  found_count, found_number;       /* "3 of 12"; 0 = nothing */

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* Upper and lower case are the same */
static int is_found(int at) {
    int i = 0;
    for (; needle[i]; i++) {
        if (at + i >= length || lower(text[at + i]) != lower(needle[i])) return 0;
    }
    return i > 0;
}

/* Select the first match from `at` on, or the last one before it. At the end of the
 * text, go on at the other end. */
static void find(int at, int back) {
    int before = 0, first = -1, last = -1, next = -1, previous = -1;
    found_count = 0;
    for (int i = 0; i < length; i++) {
        if (!is_found(i)) continue;
        found_count++;
        if (first < 0) first = i;
        if (i < at) previous = i;
        else if (next < 0) next = i;
        last = i;
    }
    int match = back ? (previous >= 0 ? previous : last) : (next >= 0 ? next : first);
    if (match < 0) {
        cursor = anchor = find_from;
        return;
    }
    for (int i = 0; i < match; i++) before += is_found(i);
    found_number = before + 1;
    anchor = match;
    cursor = match + (int)strlen(needle);
}

static void start_finding(void) {
    int size = selection_size(), one_line = size > 0 && size < (int)sizeof(needle);
    for (int i = 0; one_line && i < size; i++) {
        char c = text[selection_start() + i];
        if (c < 32 || c > 126) one_line = 0;
    }
    if (one_line) {
        memcpy(needle, text + selection_start(), (size_t)size);
        needle[size] = '\0';
    }
    mode = FINDING;
    replacing = 0;
    wanted_col = -1;
    find_from = selection_start();
    find(find_from, 0);
}

static void replace_found(void) {
    if (!found_count) return;
    replace(selection_start(), selection_size(), new_word, (int)strlen(new_word));
    if (message[0]) return;                  /* no memory */
    find_from = cursor;
    find(cursor, 0);
}

/* One change from the first to the last place, so that one undo is enough */
static void replace_all(void) {
    int size = (int)strlen(needle), new_size = (int)strlen(new_word);
    int count = 0, first = 0, end = 0;
    for (int i = 0; i < length; i++) {
        if (!is_found(i)) continue;
        if (!count++) first = i;
        end = i + size;
        i   = end - 1;
    }
    if (!count) return;
    uint64_t total = (uint64_t)(uint32_t)(end - first - count * size) +
                     (uint64_t)(uint32_t)count * (uint32_t)new_size;
    char *changed = total < 0x40000000 ? malloc((size_t)total + 1) : NULL;
    if (!changed) {
        say("Not changed", ERR_NO_MEMORY);
        return;
    }
    int n = 0;
    for (int i = first; i < end; ) {
        if (is_found(i)) {
            memcpy(changed + n, new_word, (size_t)new_size);
            n += new_size;
            i += size;
        } else {
            changed[n++] = text[i++];
        }
    }
    replace(first, end - first, changed, n);
    free(changed);
    if (message[0]) return;
    itoa(count, message, 10);
    strcat(message, " replaced");
}

static void replace_key(int key, int modifiers) {
    int size = (int)strlen(new_word);
    if (key == KEY_ESC) {
        mode = EDITING;
    } else if (modifiers & MOD_CTRL) {
        if (key != 'a') return;
        mode = EDITING;
        replace_all();
    } else if (key == KEY_ENTER) {
        replace_found();
    } else if (key == KEY_UP_ARROW) {
        find(selection_start(), 1);
    } else if (key == KEY_DOWN_ARROW) {
        find(selection_start() + 1, 0);
    } else if (key == KEY_BACKSPACE && size) {
        new_word[size - 1] = '\0';
    } else if (key >= 32 && key < 127 && size < (int)sizeof(new_word) - 1) {
        new_word[size]     = (char)key;
        new_word[size + 1] = '\0';
    }
}

static void find_key(int key, int modifiers) {
    int size = (int)strlen(needle);
    if (modifiers & MOD_CTRL) {
        if (key == 'f') find(selection_start() + 1, 0);
        if (key == 'h') replacing = 1;
        return;
    }
    if (key == KEY_ESC) {
        mode = EDITING;                      /* what was found stays selected */
    } else if (key == KEY_ENTER && replacing) {
        if (found_count) mode = REPLACING;
    } else if (key == KEY_UP_ARROW || (key == KEY_ENTER && (modifiers & MOD_SHIFT))) {
        find(selection_start(), 1);
    } else if (key == KEY_DOWN_ARROW || key == KEY_ENTER) {
        find(selection_start() + 1, 0);
    } else if (key == KEY_BACKSPACE && size) {
        needle[size - 1] = '\0';
        find(find_from, 0);
    } else if (key >= 32 && key < 127 && size < (int)sizeof(needle) - 1) {
        needle[size]     = (char)key;
        needle[size + 1] = '\0';
        find(find_from, 0);
    }
}

static void go_to_line(int line) {
    int index = 0;
    if (line > line_count) line = line_count;
    while (line > 1) line -= text[index++] == '\n';
    cursor = anchor = index;
    wanted_col = -1;
    first_row = row_of(cursor) - rows_shown() / 2;
    limit_scrolling();
}

static void go_key(int key) {
    int size = (int)strlen(typed);
    if (key == KEY_ESC) {
        mode = EDITING;
    } else if (key == KEY_BACKSPACE && size) {
        typed[size - 1] = '\0';
    } else if (key == KEY_ENTER && size) {
        mode = EDITING;
        go_to_line(to_number(typed));
    } else if (key >= '0' && key <= '9' && size < 9) {
        typed[size]     = (char)key;
        typed[size + 1] = '\0';
    }
}

/* The rows get longer or shorter by this; the same text stays at the top */
static void toggle_numbers(void) {
    int top = starts[first_row];
    numbers_on = !numbers_on;
    find_rows();
    first_row = row_of(top);
    limit_scrolling();
}

static void do_action(int action) {
    if (modified && (action == NEW || action == OPEN || action == QUIT)) {
        mode = UNSAVED;
        next_action = action;
        return;
    }
    switch (action) {
        case NEW:     set_text(NULL, 0, "");  break;
        case OPEN:    ask_name(OPEN);         break;
        case SAVE:    if (name[0]) save(); else ask_name(SAVE_AS);  break;
        case SAVE_AS: ask_name(SAVE_AS);      break;
        case UNDO:    undo();                 break;
        case REDO:    redo();                 break;
        case CUT:     copy(); if (!message[0]) insert_text("", 0);  break;
        case COPY:    copy();                 break;
        case PASTE:   paste();                break;
        case FIND:    start_finding();        break;
        case REPLACE: start_finding(); replacing = 1;  break;
        case GO_TO:   mode = GOING; typed[0] = '\0';  break;
        case NUMBERS: toggle_numbers();       break;
        case QUIT:    exit(0);
    }
}

static int after_saving = -1;                /* what the user wanted before */

static void name_key(int key) {
    int size = (int)strlen(typed);
    if (key == KEY_ESC) {
        mode = EDITING;
        after_saving = -1;
    } else if (key == KEY_BACKSPACE && size) {
        typed[size - 1] = '\0';
    } else if (key == KEY_ENTER && size) {
        mode = EDITING;
        if (next_action == OPEN) {
            open_file(typed);
            return;
        }
        char old[PATH_MAX];
        strcpy(old, name);
        strcpy(name, typed);
        if (!save()) {
            strcpy(name, old);
        } else if (after_saving >= 0) {
            do_action(after_saving);
        }
        after_saving = -1;
    } else if (key >= 32 && key < 127 && size < (int)sizeof(typed) - 1) {
        typed[size]     = (char)key;
        typed[size + 1] = '\0';
    }
}

static void unsaved_key(int key) {
    int action = next_action;
    mode = EDITING;
    if (key == 'n' || key == 'N') {
        modified = 0;
        do_action(action);
    } else if (key == 'y' || key == 'Y') {
        if (!name[0]) {
            after_saving = action;
            ask_name(SAVE_AS);
        } else if (save()) {
            do_action(action);
        }
    }
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static rect_t button(int index) {
    int x = 6;
    for (int i = 0; i < index; i++) x += (int)strlen(labels[i]) * FONT_WIDTH + 18;
    return rect(x, 5, (int)strlen(labels[index]) * FONT_WIDTH + 14, TOOLBAR - 10);
}

static int is_searching(void) { return mode == FINDING || mode == REPLACING; }

static void draw_row(const surface_t *s, int row, int y) {
    int from = selection_start(), to = from + selection_size();
    int col = 0, end = row + 1 < row_count ? starts[row + 1] : length;
    int found_end = 0, size = (int)strlen(needle);         /* a match can start above */
    for (int i = is_searching() ? starts[row] - size : end; i < starts[row]; i++) {
        if (i >= 0 && is_found(i)) found_end = i + size;
    }
    for (int i = starts[row]; i < end; i++) {
        int x = text_left() + col * FONT_WIDTH, width = text[i] == '\n' ? 1 : width_of(text[i], col);
        if (is_searching() && is_found(i)) found_end = i + size;
        if (i < found_end) draw_rect(s, rect(x, y, width * FONT_WIDTH, FONT_HEIGHT), FOUND);
        if (i >= from && i < to) draw_rect(s, rect(x, y, width * FONT_WIDTH, FONT_HEIGHT), SELECTED);
        char letter[2] = {text[i], '\0'};
        if (text[i] != '\n' && text[i] != '\t' && text[i] != '\r') draw_text(s, x, y, letter, INK);
        col += width;
    }
}

/* Next to the first row of each line */
static void draw_numbers(const surface_t *s, int top, int shown) {
    int line = line_of(starts[first_row]);
    draw_rect(s, rect(0, TOOLBAR, text_left() - MARGIN, s->height - TOOLBAR - STATUS), NUMBERS_BAR);
    for (int i = 0; i < shown && first_row + i < row_count; i++) {
        char number[12];
        int  start = starts[first_row + i];
        if (start && text[start - 1] != '\n') continue;
        if (i) line++;
        itoa(line, number, 10);
        draw_text(s, MARGIN + (number_columns() - (int)strlen(number)) * FONT_WIDTH,
                  top + i * FONT_HEIGHT, number, NUMBER);
    }
}

/* Add what fits into the bottom line */
static void add_hints(char *shown, const char *const *hints, int count) {
    int room = (window.surface.width - 20) / FONT_WIDTH;
    for (int i = 0; i < count; i++) {
        if ((int)(strlen(shown) + strlen(hints[i])) + 2 > room) return;
        strcat(shown, "  ");
        strcat(shown, hints[i]);
    }
}

static void draw_status(const surface_t *s) {
    rect_t line = rect(0, s->height - STATUS, s->width, STATUS);
    char   shown[PATH_MAX + 128] = "", number[12];
    static const char *const finding[] = {"Enter: next", "Up: previous", "Esc: done"};
    static const char *const replace_first[] = {"Enter: type the new text", "Esc: done"};
    static const char *const replace_hints[] = {"Enter: replace", "Down: skip", "Ctrl+A: all",
                                                "Esc: done"};
    if (mode == NAMING) {
        strcat(shown, next_action == OPEN ? "Open file: " : "Save as: ");
        strcat(shown, typed);
        strcat(shown, "_");
    } else if (is_searching()) {
        strcat(shown, mode == FINDING ? "Find: " : "New: ");
        strcat(shown, mode == FINDING ? needle : new_word);
        strcat(shown, "_   ");
        if (found_count) {
            itoa(found_number, number, 10);
            strcat(shown, number);
            strcat(shown, " of ");
            itoa(found_count, number, 10);
            strcat(shown, number);
            strcat(shown, " ");
            if (mode == REPLACING) add_hints(shown, replace_hints, 4);
            else if (replacing)    add_hints(shown, replace_first, 2);
            else                   add_hints(shown, finding, 3);
        } else if (needle[0]) {
            strcat(shown, "Not found");
        }
    } else if (mode == GOING) {
        strcat(shown, "Go to line: ");
        strcat(shown, typed);
        strcat(shown, "_   of ");
        itoa(line_count, number, 10);
        strcat(shown, number);
    } else if (mode == UNSAVED) {
        strcat(shown, "Save the changes?  Y: yes   N: no   any other key: go back");
    } else {
        strcat(shown, name[0] ? name : "(no name)");
        if (modified) strcat(shown, " *");
        strcat(shown, "   Line ");
        itoa(line_of(cursor), number, 10);
        strcat(shown, number);
        strcat(shown, ", Col ");
        itoa(column_in_line(cursor) + 1, number, 10);
        strcat(shown, number);
        if (message[0]) {
            strcat(shown, "   ");
            strncat(shown, message, 60);
        }
    }
    draw_rect(s, line, mode == EDITING ? BAR : is_searching() || mode == GOING ? CARET : QUESTION);
    draw_text(s, 10, line.y + 4, shown, 0xFFFFFF);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, PAPER);
    draw_rect(s, rect(0, 0, s->width, TOOLBAR), BAR);
    for (int i = 0; i < BUTTONS; i++) draw_button(s, button(i), labels[i], 0);

    int top = TOOLBAR + MARGIN, shown = rows_shown();
    if (numbers_on) draw_numbers(s, top, shown);
    for (int i = 0; i < shown && first_row + i < row_count; i++) {
        draw_row(s, first_row + i, top + i * FONT_HEIGHT);
    }
    int row = row_of(cursor) - first_row;
    if (row >= 0 && row < shown) {
        int x = text_left() + column_of(cursor) * FONT_WIDTH - 1, last = s->width - SCROLLBAR - 2;
        draw_rect(s, rect(x < last ? x : last, top + row * FONT_HEIGHT, 2, FONT_HEIGHT), CARET);
    }
    if (row_count > shown) {
        int room = s->height - TOOLBAR - STATUS, size = room * shown / row_count;
        if (size < 12) size = 12;
        draw_rect(s, rect(s->width - SCROLLBAR, TOOLBAR + (room - size) * first_row / (row_count - shown),
                          SCROLLBAR - 2, size), THUMB);
    }
    draw_status(s);
    menu_draw(s, &menu);
    window_show(&window);
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
static void move_to(int index, int select) {
    cursor = index;
    if (!select) anchor = cursor;
}

static void move_rows(int count, int select) {
    int col = wanted_col >= 0 ? wanted_col : column_of(cursor);
    move_to(index_at(row_of(cursor) + count, col), select);
    wanted_col = col;
}

static void delete_at(int index) {
    if (selection_size()) insert_text("", 0);
    else if (index >= 0 && index < length) replace(index, 1, "", 0);
}

static void select_all(void) {
    anchor = 0;
    cursor = length;
}

static void control_key(int key) {
    static const char keys[] = "nos\1zyxcvfh";    /* in the order of the buttons */
    if (key == 'a') select_all();
    if (key == 'g') do_action(GO_TO);
    if (key == 'l') do_action(NUMBERS);
    for (int i = 0; i < BUTTONS; i++) {
        if (keys[i] == key) do_action(i);
    }
}

static void edit_key(int key, int modifiers) {
    int select = modifiers & MOD_SHIFT, row = row_of(cursor);
    if (modifiers & MOD_CTRL) {
        control_key(key);
        return;
    }
    if (key != KEY_UP_ARROW && key != KEY_DOWN_ARROW &&
        key != KEY_PAGE_UP && key != KEY_PAGE_DOWN) wanted_col = -1;
    switch (key) {
        case KEY_LEFT_ARROW:
            if (selection_size() && !select) move_to(selection_start(), 0);
            else if (cursor > 0) move_to(cursor - 1, select);
            break;
        case KEY_RIGHT_ARROW:
            if (selection_size() && !select) move_to(selection_start() + selection_size(), 0);
            else if (cursor < length) move_to(cursor + 1, select);
            break;
        case KEY_UP_ARROW:   move_rows(-1, select);                  break;
        case KEY_DOWN_ARROW: move_rows(1, select);                   break;
        case KEY_PAGE_UP:    move_rows(-rows_shown(), select);       break;
        case KEY_PAGE_DOWN:  move_rows(rows_shown(), select);        break;
        case KEY_HOME:       move_to(starts[row], select);           break;
        case KEY_END:        move_to(index_at(row, columns() + 1), select);  break;
        case KEY_BACKSPACE:  delete_at(cursor - 1);                  break;
        case KEY_DELETE:     delete_at(cursor);                      break;
        case KEY_ENTER:      insert_text("\n", 1);                   break;
        case KEY_TAB:        insert_text("\t", 1);                   break;
        default:
            if (key >= 32 && key < 127) {
                char c = (char)key;
                insert_text(&c, 1);
            }
    }
}

static int is_word(int index) {
    char c = index >= 0 && index < length ? text[index] : ' ';
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int index_under(int x, int y) {
    int row = y < TOOLBAR + MARGIN ? -1 : (y - TOOLBAR - MARGIN) / FONT_HEIGHT;
    int col = (x - text_left() + FONT_WIDTH / 2) / FONT_WIDTH;        /* the nearest gap */
    if (first_row + row < 0) row = -first_row;
    return index_at(first_row + row, col < 0 ? 0 : col);
}

static int selecting = 0;                    /* the mouse button is held */

static void press(int x, int y) {
    static uint32_t last_time = 0;
    static int      last_index = -1;

    if (y < TOOLBAR) {
        for (int i = 0; i < BUTTONS; i++) {
            if (!rect_has(button(i), x, y)) continue;
            mode = EDITING;
            after_saving = -1;
            do_action(i);
        }
        return;
    }
    if (y >= window.surface.height - STATUS) return;
    if (is_searching() || mode == GOING) mode = EDITING;
    if (mode != EDITING) return;
    int index = index_under(x, y);
    wanted_col = -1;
    move_to(index, 0);
    if (index == last_index && uptime_ms() - last_time < DOUBLE_MS) {
        while (is_word(anchor - 1)) anchor--;
        while (is_word(cursor)) cursor++;
        index = -1;
    } else {
        selecting = 1;
    }
    last_index = index;
    last_time  = uptime_ms();
}

#define SELECT_ALL BUTTONS                   /* in the menu, next to the actions */

static void right_press(int x, int y) {
    if (is_searching() || mode == GOING) mode = EDITING;
    if (mode != EDITING || y < TOOLBAR || y >= window.surface.height - STATUS) return;
    int index = index_under(x, y), from = selection_start();
    if (index < from || index > from + selection_size()) move_to(index, 0);
    wanted_col = -1;
    selecting  = 0;
    menu_clear(&menu);
    if (selection_size()) {
        menu_add(&menu, "Cut", CUT);
        menu_add(&menu, "Copy", COPY);
    }
    menu_add(&menu, "Paste", PASTE);
    menu_add(&menu, "Undo", UNDO);
    if (change_total > change_count) menu_add(&menu, "Redo", REDO);
    menu_add(&menu, "Select all", SELECT_ALL);
    menu_add(&menu, "Find", FIND);
    menu_add(&menu, "Replace", REPLACE);
    menu_add(&menu, "Go to line", GO_TO);
    menu_add(&menu, numbers_on ? "Hide line numbers" : "Show line numbers", NUMBERS);
    menu_open(&menu, x, y, window.surface.clip);
}

/* While the menu is open, it gets the mouse and the keys */
static void use_menu(const event_t *e) {
    int action = -1;
    if (e->type == EVENT_MOUSE_MOVE) menu_move(&menu, e->x, e->y);
    if (e->type == EVENT_KEY) action = menu_key(&menu, e->modifiers & MOD_CTRL ? 0 : e->key);
    if (e->type == EVENT_MOUSE_DOWN) action = menu_click(&menu, e->x, e->y);
    if (action == SELECT_ALL) {
        select_all();
    } else if (action >= 0) {
        do_action(action);
        show_cursor();
    }
}

static void handle(const event_t *e) {
    if (e->type == EVENT_RESIZE || e->type == EVENT_CLOSE) menu.open = 0;
    if (menu.open && e->type != EVENT_RIGHT_DOWN) {
        use_menu(e);
        return;
    }
    if (e->type == EVENT_KEY || e->type == EVENT_MOUSE_DOWN) message[0] = '\0';
    switch (e->type) {
        case EVENT_KEY:
            if (mode == EDITING) edit_key(e->key, e->modifiers);
            else if (mode == FINDING) find_key(e->key, e->modifiers);
            else if (mode == REPLACING) replace_key(e->key, e->modifiers);
            else if (e->modifiers & MOD_CTRL) break;
            else if (mode == NAMING) name_key(e->key);
            else if (mode == GOING) go_key(e->key);
            else unsaved_key(e->key);
            show_cursor();
            break;
        case EVENT_MOUSE_DOWN:
            press(e->x, e->y);
            show_cursor();
            break;
        case EVENT_RIGHT_DOWN:
            right_press(e->x, e->y);
            break;
        case EVENT_MOUSE_MOVE:
            if (!selecting) break;
            move_to(index_under(e->x, e->y), 1);
            show_cursor();
            break;
        case EVENT_MOUSE_UP:
            selecting = 0;
            break;
        case EVENT_SCROLL:
            first_row += e->key * SCROLL_ROWS;
            limit_scrolling();
            break;
        case EVENT_RESIZE:
            window_resized(&window, e);
            find_rows();
            show_cursor();
            break;
        case EVENT_CLOSE:
            do_action(QUIT);
            break;
    }
}

int main(int argc, char **argv) {
    char path[PATH_MAX];
    join_arguments(argc, argv, 1, path);

    int result = window_open(&window, "Notepad", 600, 420);
    if (result < 0) {
        printf("notepad: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&window, 320, 200);
    find_rows();
    if (path[0]) open_file(path);

    for (;;) {
        event_t event;
        draw();
        set_unsaved(modified);
        if (next_event(&event, -1) < 0) return 0;
        /* Draw only once for everything that has happened meanwhile */
        do {
            handle(&event);
        } while (next_event(&event, 0) > 0);
    }
}
