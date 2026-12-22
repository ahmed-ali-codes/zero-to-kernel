/* files [directory]  — file manager in a window
 * files -search      — the same, asking what to search for
 * files -show [path] — select this file in its directory
 *
 * Double click or Enter opens: directories here, everything else as in
 * open_path.h. Dragging moves to a directory, a level up, to the trash, to another
 * window or to the desktop. The kernel tells the window below the pointer.
 *
 * A click on a heading sorts by it, and another one turns the order around.
 *
 * Several entries can be marked: with Ctrl or Shift and a click, with Shift and
 * the arrow keys, or all with Ctrl+A. Most actions work on all of them.
 *
 * Ctrl+C, Ctrl+X and Ctrl+V copy and move. The paths go to the clipboard that all
 * programs share, so this works between two windows.
 *
 * Ctrl+F searches for names. The entries of the list are then called by their
 * whole path; path_resolve() makes that no different from a plain name.
 *
 * Ctrl+I shows the properties of what is marked, see properties.h.
 *
 * Ctrl+Z takes back the last change, also one of another window, and Ctrl+Y does it
 * again, see history.h.
 *
 * Delete moves to the trash, see trash.h. Shift+Delete and Delete in the trash
 * delete for good. */

#include "../include/menu.h"
#include "dropped.h"
#include "history.h"
#include "open_path.h"
#include "properties.h"
#include "trash.h"
#include "window.h"

#define WIDTH       window.surface.width
#define HEIGHT      window.surface.height
#define TOOLBAR     36
#define PATH_LINE   24
#define HEADINGS    20
#define ROW         20
#define STATUS      26
#define LIST_TOP    (TOOLBAR + PATH_LINE + HEADINGS)
#define ROWS        ((HEIGHT - LIST_TOP - STATUS) / ROW)
#define DOUBLE_MS   450
#define REFRESH_MS  2000
#define SHOW_COPY_MS 300                      /* no progress for shorter copies */
#define DROPPED_MS  200                       /* soon after dragging something away */
#define DRAG_DISTANCE  6                      /* less is only a click */
#define FIND_WIDTH  150                       /* the search box in the path line */
#define FIND_MAX    500

#define BACKGROUND  0xF5F6F8
#define STRIPE      0xE9ECF0
#define BAR         0x2A333F
#define HEADING     0xE1E5EA
#define TEXT        0x1C232B
#define FAINT       0x6B7480
#define SELECTED    0x2F6FDE
#define FOLDER      0xE5A93B
#define PAPER       0x9AA6B4

static window_t     window;
static char         directory[PATH_MAX] = "/";
static file_info_t *entries = NULL;
static int          count = 0;
static char        *marked = NULL;            /* for each entry: 0 or 1 */
static int          selected = -1;            /* the one the keyboard is at */
static int          anchor = 0;               /* where marking with Shift started */
static int          first = 0;                /* row at the top of the list */
static char         message[HISTORY_MESSAGE] = "";
static int          trash_error = 0;          /* why it has to be deleted for good */
static char         looking_for[PATH_MAX] = "";   /* the list shows results if not empty */
static menu_t       menu;

static enum { BY_NAME, BY_DATE, BY_SIZE } sort_by = BY_NAME;
static int          sort_down = 0;            /* Z to A, newest first or largest first */

static int          held_row = -1;            /* the mouse button went down here */
static int          held_x, held_y;
static int          held_ctrl = 0;            /* on a marked one: release takes it out */
static int          drag_x = -1, drag_y = -1; /* files are held over this point */
static int          our_drag = 0;             /* they are the marked ones */
static uint32_t     drag_time = 0;            /* when we started that */

static enum { BROWSING, NAMING, RENAMING, SEARCHING, DELETING, EMPTYING, REPLACING,
              COPYING, SHOWING } mode = BROWSING;
static char         new_name[PATH_MAX];

static properties_t properties;               /* while SHOWING */

static transfer_t   transfer;                 /* files that come from somewhere else */
static int          transfer_at;              /* first marked row before it */
static int          from_clipboard;
static uint32_t     copy_start;               /* when copying began */
static int          close_later = 0;          /* closed while files were copied */

/* The clipboard has CUT if the files are to be moved, then the paths with
 * PATH_SEPARATOR between them. It is no line break: pasted in a terminal, that would
 * run the paths. */
#define CUT       "cut:"

enum { UP, NEW_FOLDER, DELETE, OPEN, COPY, CUTTING, PASTE, RENAME, GO_TO_TRASH,
       RESTORE, EMPTY, BACK, SHOW, SEARCH, SELECT_ALL, UNDO, REDO, PROPERTIES, ACTIONS };
static const char *const labels[ACTIONS] = {"Up", "New folder", "Delete", "Open",
                                            "Copy", "Cut", "Paste", "Rename", "Trash",
                                            "Restore", "Empty trash", "Back",
                                            "Show in folder", "Search", "Select all", "Undo",
                                            "Redo", "Properties"};

/* What can be done in the current directory: first the buttons from left to right,
 * then what is only in menus or has a key. -1 ends each part. */
static const signed char normal_actions[] = {UP, NEW_FOLDER, DELETE, OPEN, COPY, CUTTING,
                                             PASTE, RENAME, GO_TO_TRASH, -1,
                                             SEARCH, SELECT_ALL, UNDO, REDO, PROPERTIES, -1};
static const signed char trash_actions[]  = {UP, RESTORE, DELETE, OPEN, COPY, EMPTY, -1,
                                             SELECT_ALL, UNDO, REDO, PROPERTIES, -1};
static const signed char inside_actions[] = {UP, DELETE, OPEN, COPY, -1,
                                             SELECT_ALL, UNDO, REDO, PROPERTIES, -1};
static const signed char result_actions[] = {BACK, DELETE, OPEN, COPY, CUTTING, RENAME,
                                             SHOW, -1, SEARCH, SELECT_ALL, UNDO, REDO,
                                             PROPERTIES, -1};

static const signed char *actions(void) {
    if (looking_for[0]) return result_actions;
    if (is_trash(directory)) return trash_actions;
    return is_in_trash(directory) ? inside_actions : normal_actions;
}

static int is_possible(int action) {
    const signed char *a = actions();
    for (int part = 0; part < 2; a++) {
        if (*a == action) return 1;
        if (*a < 0) part++;
    }
    return 0;
}

/* The place of a button */
static rect_t button(int index) {
    int x = 8;
    for (const signed char *b = actions(); *b >= 0; b++) {
        int width = (int)strlen(labels[*b]) * FONT_WIDTH + 20;
        if (*b == index) return rect(x, 6, width, TOOLBAR - 12);
        x += width + 6;
    }
    return rect(0, 0, 0, 0);
}

static rect_t search_box(void) {
    if (!is_possible(SEARCH)) return rect(0, 0, 0, 0);
    return rect(WIDTH - FIND_WIDTH - 4, TOOLBAR + 2, FIND_WIDTH, PATH_LINE - 4);
}

/* --------------------------------------------------------------------------
 * Marked entries
 * -------------------------------------------------------------------------- */
static int count_marked(void) {
    int result = 0;
    for (int i = 0; i < count; i++) result += marked[i];
    return result;
}

static void mark_range(int from, int to) {
    for (int i = 0; i < count; i++) marked[i] = i >= from && i <= to;
}

/* The entry at `index` and no other; -1 = none */
static void select_only(int index) {
    selected = anchor = index;
    mark_range(index, index);
    if (index < 0) anchor = 0;
}

static int entry_path(int index, char *path) {
    return path_resolve(directory, entries[index].name, path) < 0 ? ERR_PATH_TOO_LONG : 0;
}

/* The heading of a column; it goes to the next one */
static rect_t heading(int column) {
    int size_x = WIDTH - 12 - 16 * FONT_WIDTH - 12, date_x = size_x - 16 * FONT_WIDTH - 16;
    int y = LIST_TOP - HEADINGS;
    if (column == BY_NAME) return rect(0, y, date_x, HEADINGS);
    if (column == BY_DATE) return rect(date_x, y, size_x - date_x, HEADINGS);
    return rect(size_x, y, WIDTH - size_x, HEADINGS);
}

/* Without the directory, also for results of a search */
static const char *entry_name(int index) {
    const char *slash = strrchr(entries[index].name, '/');
    return slash ? slash + 1 : entries[index].name;
}

/* "a.txt" or "3 items" */
static void add_marked(char *text) {
    int number = count_marked();
    char digits[12];
    if (number != 1) {
        itoa(number, digits, 10);
        strcat(text, digits);
        strcat(text, " items");
        return;
    }
    for (int i = 0; i < count; i++) {
        if (marked[i]) strcat(text, entry_name(i));
    }
}

/* The entry at this height, or -1 */
static int row_at(int y) {
    if (y < LIST_TOP || y >= LIST_TOP + ROWS * ROW) return -1;
    int row = first + (y - LIST_TOP) / ROW;
    return row < count ? row : -1;
}

/* Where the dragged entries would go: a directory in the list, or a button */
static int drop_row(void) {
    int row = drag_x >= 0 ? row_at(drag_y) : -1;
    return row >= 0 && entries[row].is_dir && !(our_drag && marked[row]) ? row : -1;
}

static int drop_button(void) {
    if (strcmp(directory, "/") != 0 && is_possible(UP) &&
        rect_has(button(UP), drag_x, drag_y)) return UP;
    if (is_possible(GO_TO_TRASH) && rect_has(button(GO_TO_TRASH), drag_x, drag_y)) return GO_TO_TRASH;
    return -1;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static void draw_date(const surface_t *s, int x, int y, uint32_t time, uint32_t color) {
    char text[24] = "";
    if (!time) return;
    add_date(text, time);
    draw_text(s, x, y, text, color);
}

static void draw_headings(const surface_t *s) {
    static const char *const names[] = {"Name", "Modified", "Size"};
    for (int i = BY_NAME; i <= BY_SIZE; i++) {
        rect_t r = heading(i);
        int width = (int)strlen(names[i]) * FONT_WIDTH;
        int x = i == BY_NAME ? 32 : i == BY_DATE ? r.x + 8 : WIDTH - 12 - width;
        draw_rect(s, r, HEADING);
        draw_rect(s, rect(r.x, r.y + 3, 1, HEADINGS - 6), PAPER);
        draw_text(s, x, r.y + 2, names[i], TEXT);
        if (i != (int)sort_by) continue;
        /* A triangle: up for A to Z, oldest or smallest first */
        x += i == BY_SIZE ? -14 : width + 6;
        for (int k = 0; k < 4; k++) {
            draw_rect(s, rect(x + 3 - k, r.y + 8 + (sort_down ? 3 - k : k), 2 * k + 1, 1), TEXT);
        }
    }
}

static void draw_entry(const surface_t *s, int index, int y) {
    const file_info_t *e = &entries[index];
    int on = marked[index];
    uint32_t background = on ? SELECTED : index % 2 ? STRIPE : BACKGROUND;
    draw_rect(s, rect(0, y, WIDTH, ROW), background);
    if (e->is_dir) {
        draw_rect(s, rect(10, y + 4, 6, 2), FOLDER);
        draw_rect(s, rect(10, y + 6, 14, 10), FOLDER);
    } else {
        draw_rect(s, rect(12, y + 3, 10, 14), PAPER);
        for (int i = 0; i < 3; i++) draw_rect(s, rect(14, y + 6 + i * 3, 6, 1), 0xFFFFFF);
    }
    draw_text(s, 32, y + 2, e->name, on ? 0xFFFFFF : TEXT);
    /* A long name is more important than the date */
    int date_x = heading(BY_DATE).x + 8;
    if (32 + (int)strlen(e->name) * FONT_WIDTH < date_x) {
        draw_date(s, date_x, y + 2, e->modified, on ? 0xFFFFFF : FAINT);
    }
    if (!e->is_dir) {
        char size[24];
        itoa(e->size, size, 10);
        strcat(size, " bytes");
        int x = WIDTH - 12 - (int)strlen(size) * FONT_WIDTH;
        draw_rect(s, rect(x - 8, y, WIDTH - x + 8, ROW), background);
        draw_text(s, x, y + 2, size, on ? 0xFFFFFF : FAINT);
    }
    if (index == drop_row()) {
        for (int i = 0; i < 2; i++) {
            draw_border(s, rect(i, y + i, WIDTH - 2 * i, ROW - 2 * i), SELECTED);
        }
    }
    /* Show where the keyboard is, if that is not clear */
    if (index == selected && (!on || count_marked() > 1)) draw_border(s, rect(0, y, WIDTH, ROW), FOLDER);
}

static void draw_path_line(const surface_t *s) {
    char text[2 * PATH_MAX + 32] = "";
    draw_rect(s, rect(0, TOOLBAR, WIDTH, PATH_LINE), 0xD5DAE1);
    if (looking_for[0]) {
        strcpy(text, "\"");
        strcat(text, looking_for);
        strcat(text, "\" in ");
    }
    strcat(text, directory);
    draw_text(s, 10, TOOLBAR + 4, text, TEXT);
    rect_t box = search_box();
    if (rect_is_empty(box)) return;
    draw_rect(s, rect(box.x - 6, box.y, box.width + 10, box.height), 0xD5DAE1);
    draw_rect(s, box, 0xFFFFFF);
    draw_border(s, box, PAPER);
    draw_text(s, box.x + 10, box.y + 2, "Search (Ctrl+F)", FAINT);
}

static rect_t cancel_button(void) { return rect(WIDTH - 80, HEIGHT - STATUS + 2, 72, STATUS - 4); }

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, BACKGROUND);
    draw_rect(s, rect(0, 0, WIDTH, TOOLBAR), BAR);
    for (const signed char *b = actions(); *b >= 0; b++) {
        draw_button(s, button(*b), labels[*b], *b == drop_button());
    }
    draw_path_line(s);
    draw_headings(s);

    for (int i = 0; i < ROWS && first + i < count; i++) draw_entry(s, first + i, LIST_TOP + i * ROW);
    if (count == 0) draw_text(s, 32, LIST_TOP + 8, looking_for[0] ? "Nothing found" : "(empty)", FAINT);

    rect_t status = rect(0, HEIGHT - STATUS, WIDTH, STATUS);
    char text[HISTORY_MESSAGE], origin[PATH_MAX];
    if (mode == NAMING || mode == RENAMING || mode == SEARCHING) {
        strcpy(text, mode == NAMING ? "New folder: " : mode == RENAMING ? "New name: "
                                                                        : "Search for: ");
        strcat(text, new_name);
        strcat(text, "_");
    } else if (mode == DELETING) {
        text[0] = '\0';
        if (trash_error) {
            strcpy(text, "Trash: ");
            strcat(text, error_text(trash_error));
            strcat(text, ". ");
        }
        strcat(text, "Y: delete ");
        add_marked(text);
        strcat(text, " for good   any other key: no");
    } else if (mode == EMPTYING) {
        strcpy(text, "Y: delete everything in the trash for good   any other key: no");
    } else if (mode == REPLACING) {
        strcpy(text, path_split(transfer.path, origin));
        if (strlen(text) > 16) strcpy(text + 14, "..");
        strcat(text, " is taken. Y: replace  N: skip  A: replace all  Esc: stop");
    } else if (mode == COPYING) {
        strcpy(text, "Copying: ");
        itoa(transfer_percent(&transfer), text + strlen(text), 10);
        strcat(text, "%");
    } else if (message[0]) {
        strcpy(text, message);
    } else if (is_trash(directory) && selected >= 0 && count_marked() == 1 &&
               marked[selected] && trash_origin(entries[selected].name, origin) == 0) {
        strcpy(text, "Was ");
        strcat(text, origin);
    } else if (count_marked() > 1) {
        text[0] = '\0';
        add_marked(text);
        strcat(text, " selected");
    } else {
        itoa(count, text, 10);
        strcat(text, count == 1 ? " item" : " items");
        if (looking_for[0] && count == FIND_MAX) strcat(text, ", there may be more");
        if (count > ROWS) strcat(text, "  (scroll for more)");
    }
    draw_rect(s, status, mode == BROWSING || mode == COPYING || mode == SHOWING ? BAR : 0x8A3B12);
    draw_text(s, 10, status.y + 5, text, 0xFFFFFF);
    if (mode == COPYING) {
        rect_t bar = rect(130, status.y + 7, WIDTH - 130 - 92, STATUS - 14);
        draw_rect(s, bar, BACKGROUND);
        bar.width = bar.width * transfer_percent(&transfer) / 100;
        draw_rect(s, bar, SELECTED);
        draw_button(s, cancel_button(), "Cancel", 0);
    }
    if (mode == SHOWING) properties_draw(s, &properties);
    menu_draw(s, &menu);
    window_show(&window);
}

/* --------------------------------------------------------------------------
 * The list
 * -------------------------------------------------------------------------- */
static void say(const char *what, int error) {
    strcpy(message, what);
    strcat(message, ": ");
    strcat(message, error_text(error));
}

static void keep_in_view(void) {
    if (selected >= 0 && selected < first) first = selected;
    if (selected >= first + ROWS) first = selected - ROWS + 1;
    if (first > count - ROWS) first = count - ROWS;
    if (first < 0) first = 0;
}

/* Upper and lower case are the same, unless there is no other difference */
static int compare_names(const char *a, const char *b) {
    const char *p = a, *q = b;
    for (;; p++, q++) {
        int x = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p;
        int y = *q >= 'A' && *q <= 'Z' ? *q + 32 : *q;
        if (x != y) return x - y;
        if (!x) return strcmp(a, b);
    }
}

/* Directories come first, but not among the results of a search */
static int compare(const file_info_t *a, const file_info_t *b) {
    if (!looking_for[0] && !a->is_dir != !b->is_dir) return a->is_dir ? -1 : 1;
    int result = 0;
    if (sort_by == BY_DATE) result = (a->modified > b->modified) - (a->modified < b->modified);
    if (sort_by == BY_SIZE) result = (a->size > b->size) - (a->size < b->size);
    if (sort_by == BY_NAME) result = compare_names(a->name, b->name);
    if (result == 0) return compare_names(a->name, b->name);
    return sort_down ? -result : result;
}

static void sort_entries(void) {
    for (int i = 1; i < count; i++) {
        file_info_t moving = entries[i];
        char mark = marked[i];
        int  k = i;
        for (; k > 0 && compare(&entries[k - 1], &moving) > 0; k--) {
            entries[k] = entries[k - 1];
            marked[k]  = marked[k - 1];
        }
        entries[k] = moving;
        marked[k]  = mark;
    }
}

static void press_heading(int column) {
    char name[PATH_MAX] = "";
    if (selected >= 0) strcpy(name, entries[selected].name);
    sort_down = (int)sort_by == column ? !sort_down : column != BY_NAME;
    sort_by   = column;
    sort_entries();
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].name, name) == 0) selected = anchor = i;
    }
    keep_in_view();
}

/* Read the list again. The entry called `name` gets selected; without a name, all
 * that were marked stay so. */
static void load(const char *name) {
    char wanted[PATH_MAX] = "";
    if (name) strcpy(wanted, name);
    else if (selected >= 0) strcpy(wanted, entries[selected].name);

    file_info_t *list = NULL, *old_list = entries;
    char *old_marked = marked;
    int   old_count  = count;
    int   result = looking_for[0] ? find_files(directory, looking_for, FIND_MAX, &list)
                                  : read_directory(directory, &list);
    if (result >= 0 && !(marked = malloc((size_t)result + 1))) {
        free(list);
        result = ERR_NO_MEMORY;
    }
    if (result < 0) {
        list   = NULL;
        marked = NULL;
        say(directory, result);
    }
    entries  = list;
    count    = result < 0 ? 0 : result;
    selected = -1;

    /* The list of old places is no business of the user */
    for (int i = 0; is_trash(directory) && i < count; i++) {
        if (strcmp(entries[i].name, TRASH_PLACES) != 0) continue;
        count--;
        for (; i < count; i++) entries[i] = entries[i + 1];
    }

    if (count) memset(marked, 0, (size_t)count);
    sort_entries();
    for (int i = 0; i < count; i++) {
        int is_wanted = strcmp(entries[i].name, wanted) == 0;
        if (is_wanted) selected = i;
        marked[i] = name && is_wanted;
        for (int k = 0; !name && !marked[i] && k < old_count; k++) {
            marked[i] = old_marked[k] && strcmp(old_list[k].name, entries[i].name) == 0;
        }
    }
    if (name) anchor = selected < 0 ? 0 : selected;
    if (anchor >= count) anchor = 0;
    free(old_list);
    free(old_marked);
}

static void go_to(const char *path, const char *select) {
    strcpy(directory, path);
    looking_for[0] = '\0';
    first = 0;
    if (!is_directory(directory)) strcpy(directory, "/");
    load(select ? select : "");
    if (count && selected < 0) select_only(0);
    keep_in_view();
}

static void go_up(void) {
    char parent[PATH_MAX], name[PATH_MAX];
    if (strcmp(directory, "/") == 0) return;
    strcpy(name, path_split(directory, parent));
    go_to(parent, name);
}

/* --------------------------------------------------------------------------
 * What the buttons do
 * -------------------------------------------------------------------------- */

static void open_selected(void) {
    char path[PATH_MAX];
    if (selected < 0) return;
    int result = entry_path(selected, path);
    if (result == 0 && entries[selected].is_dir) {
        go_to(path, NULL);
        return;
    }
    if (result == 0) result = open_path(path);
    if (result < 0) say(entry_name(selected), result);
}

/* Some entries are gone. If none is marked now, select the one that is where the
 * first of them was. */
static void after_removal(int at) {
    load(NULL);
    if (count_marked() == 0) select_only(at < count ? at : count - 1);
    keep_in_view();
}

static int first_marked(void) {
    for (int i = 0; i < count; i++) {
        if (marked[i]) return i;
    }
    return 0;
}

static void delete_for_good(void) {
    char path[PATH_MAX], problem[PATH_MAX] = "";
    int at = first_marked(), error = 0;
    strcpy(message, "Deleting...");
    draw();
    message[0] = '\0';
    for (int i = 0; i < count; i++) {
        if (!marked[i]) continue;
        int result = entry_path(i, path);
        if (result == 0) result = delete_all(path);
        marked[i] = 0;
        /* In a search, it can be gone together with its directory */
        if (result == 0 || result == ERR_NOT_FOUND) continue;
        error = result;
        strcpy(problem, entry_name(i));
    }
    if (is_trash(directory)) trash_tidy();
    after_removal(at);
    if (error) say(problem, error);
}

/* Move to the trash. If that is not possible or not wanted, ask first. */
static void delete_marked(int for_good) {
    char path[PATH_MAX], refused[PATH_MAX] = "", text[PATH_MAX + 40] = "";
    int at = first_marked(), moved = 0;
    trash_error = 0;
    add_marked(text);
    if (count_marked() > 10) {
        strcpy(message, "Moving to the trash...");
        draw();
        message[0] = '\0';
    }
    history_start();
    for (int i = 0; i < count; i++) {
        if (!marked[i]) continue;
        int result = entry_path(i, path);
        if (result == 0 && is_trash(path) && count_marked() == 1 && !moved) {
            mode = EMPTYING;
            return;
        }
        if (result == 0 && is_system_directory(path)) {
            strcpy(refused, entry_name(i));
            marked[i] = 0;
            continue;
        }
        if (for_good || is_in_trash(path)) continue;
        if (result == 0) result = trash_put(path);
        if (result == 0) moved++;
        if (result == 0 || result == ERR_NOT_FOUND) marked[i] = 0;
        else trash_error = result;
    }
    strcat(text, ": moved to the trash");
    history_finish(text);
    if (count_marked()) mode = DELETING;         /* the others */
    if (moved) after_removal(at);
    if (refused[0]) {
        strcpy(message, refused);
        strcat(message, ": MiniOS needs this folder");
    } else if (moved) {
        strcpy(message, text);
    }
}

static void empty_trash(void) {
    strcpy(message, "Deleting...");
    draw();
    message[0] = '\0';
    int result = trash_empty();
    select_only(-1);
    if (is_trash(directory)) make_directory(TRASH);        /* we are still in it */
    load(NULL);
    keep_in_view();
    if (result < 0) say("Trash", result);
    else strcpy(message, "The trash is empty");
}

static void restore_marked(void) {
    char path[PATH_MAX], problem[PATH_MAX] = "";
    char label[PATH_MAX + 40] = "";
    int at = first_marked(), restored = 0, error = 0;
    add_marked(label);
    strcat(label, ": restored");
    history_start();
    for (int i = 0; i < count; i++) {
        if (!marked[i]) continue;
        int result = trash_restore(entries[i].name, path);
        if (result == 0) {
            restored++;
            marked[i] = 0;
        } else {
            error = result;
            strcpy(problem, entries[i].name);
        }
    }
    history_finish(label);
    trash_tidy();
    after_removal(at);
    if (error) {
        say(problem, error);
        return;
    }
    strcpy(message, "Restored: ");
    if (restored == 1) {
        strcat(message, path);
    } else {
        itoa(restored, message + strlen(message), 10);
        strcat(message, " items");
    }
}

static void make_folder(void) {
    char path[PATH_MAX];
    if (!new_name[0]) return;
    int result = path_resolve(directory, new_name, path) < 0 ? ERR_PATH_TOO_LONG
                                                             : make_directory(path);
    if (result < 0) {
        say(new_name, result);
        return;
    }
    char label[PATH_MAX + 40];
    strcpy(label, new_name);
    strcat(label, ": new folder");
    history_start();
    history_made(path);
    history_finish(label);
    load(new_name);
    keep_in_view();
}

static void rename_selected(void) {
    char old_path[PATH_MAX], new_path[PATH_MAX], parent[PATH_MAX];
    if (!new_name[0] || selected < 0) return;
    int result = entry_path(selected, old_path);
    if (result == 0) {
        path_split(old_path, parent);
        result = path_resolve(parent, new_name, new_path) < 0 ? ERR_PATH_TOO_LONG
                                                              : move_file(old_path, new_path);
    }
    if (result < 0) {
        say(new_name, result);
        return;
    }
    char label[2 * PATH_MAX + 40];
    strcpy(label, entry_name(selected));
    strcat(label, ": renamed to ");
    strcat(label, new_name);
    history_start();
    history_moved(old_path, new_path);
    history_finish(label);
    load(looking_for[0] ? new_path : new_name);
    keep_in_view();
}

/* `start`, then the paths of all marked entries. free() it. Returns the length. */
static int marked_paths(const char *start, char **text) {
    *text = malloc(strlen(start) + (size_t)count_marked() * PATH_MAX + 1);
    if (!*text) return ERR_NO_MEMORY;
    char *end = strcpy(*text, start) + strlen(start);
    for (int i = 0; i < count; i++) {
        if (!marked[i]) continue;
        int result = entry_path(i, end);
        if (result < 0) {
            free(*text);
            return result;
        }
        end   += strlen(end);
        *end++ = PATH_SEPARATOR;
    }
    return (int)(end - *text - 1);               /* without the last separator */
}

static void copy_marked(int cut) {
    char *text;
    int   result = marked_paths(cut ? CUT : "", &text);
    if (result >= 0) {
        result = copy_text(text, (size_t)result);
        free(text);
    }
    if (result < 0) {
        say("Copy", result);
        return;
    }
    add_marked(message);
    strcat(message, cut ? ": go to a folder and paste to move" : ": can be pasted now");
}

/* Called for each piece that is copied. Returns 1 to stop. */
static int show_progress(void) {
    static uint32_t last = 0;
    event_t e;
    while (next_event(&e, 0) > 0) {
        if (e.type == EVENT_CLOSE) close_later = 1;
        if (e.type == EVENT_CLOSE || (e.type == EVENT_KEY && e.key == KEY_ESC)) return 1;
        if (e.type == EVENT_MOUSE_DOWN && mode == COPYING && rect_has(cancel_button(), e.x, e.y)) return 1;
        if (e.type == EVENT_RESIZE) {
            window_resized(&window, &e);
            keep_in_view();
            draw();
        }
    }
    uint32_t now = uptime_ms();
    if (now - copy_start < SHOW_COPY_MS || now - last < 100) return 0;
    last = now;
    mode = COPYING;
    draw();
    return 0;
}

/* Move or copy until the end, or until the user has to decide */
static void go_on(void) {
    mode = BROWSING;
    strcpy(message, transfer.how == MOVE ? "Moving..." : "Copying...");
    draw();
    message[0] = '\0';
    copy_start = uptime_ms();
    transfer.progress = show_progress;
    int asking = transfer_run(&transfer);
    mode = asking ? REPLACING : BROWSING;
    if (asking) return;
    if (transfer.done && same_path(transfer.directory, directory) && !looking_for[0]) {
        select_only(-1);
        load(NULL);
        for (int i = 0; i < count; i++) marked[i] = (char)transfer_has(&transfer, entries[i].name);
        selected = anchor = first_marked();
        keep_in_view();
    } else {
        after_removal(transfer_at);
    }
    strcpy(message, transfer.message);
    if (from_clipboard && transfer.result == 0) {
        if (!transfer.found) strcpy(message, "Copy or cut a file or folder first");
        else if (!transfer.done) strcpy(message, "Nothing to do");
        /* The old paths are no use any more */
        else if (transfer.how == MOVE) copy_text("", 0);
    }
    transfer_end(&transfer);
}

static void start_transfer(char *paths, const char *to, transfer_how_t how) {
    int result = transfer_start(&transfer, paths, to, how);
    transfer_at = first_marked();
    if (result < 0) say("Not possible", result);
    else go_on();
}

static void paste(void) {
    char *text;
    int length = paste_text(&text);
    if (length < 0) {
        say("Paste", length);
        return;
    }
    int cut = strncmp(text, CUT, strlen(CUT)) == 0;
    if (cut) {
        for (char *p = text; (*p = p[strlen(CUT)]) != '\0'; p++) { }
    }
    from_clipboard = 1;
    start_transfer(text, directory, cut ? MOVE : COPY_NUMBERED);
}

static void go_back(int redo) {
    char result[HISTORY_MESSAGE], parent[PATH_MAX];
    if (redo) history_redo(result);
    else history_undo(result);
    /* This directory could be the new one that is gone now */
    while (!is_directory(directory)) {
        path_split(directory, parent);
        strcpy(directory, parent);
    }
    load(NULL);
    if (count_marked() == 0) select_only(count ? 0 : -1);
    keep_in_view();
    strcpy(message, result);
}

/* Called for each directory that is counted. Returns 1 to stop. */
static int show_counting(void) {
    static uint32_t last = 0;
    event_t e;
    while (next_event(&e, 0) > 0) {
        if (e.type == EVENT_CLOSE) close_later = 1;
        if (e.type == EVENT_CLOSE || (e.type == EVENT_KEY && e.key == KEY_ESC)) return 1;
        if (e.type == EVENT_RESIZE) {
            window_resized(&window, &e);
            keep_in_view();
        }
    }
    if (uptime_ms() - last < 100) return 0;
    last = uptime_ms();
    draw();
    return 0;
}

/* Of the marked entries, or of the current directory if there are none */
static void show_properties(void) {
    char path[PATH_MAX];
    int  number = count_marked();
    properties_start(&properties, number > 1 ? number : 1);
    mode = SHOWING;
    for (int i = 0; i < count && !properties.result; i++) {
        if (!marked[i]) continue;
        int result = entry_path(i, path);
        if (result < 0) properties.result = result;
        else properties_add(&properties, path, show_counting);
    }
    if (!number) properties_add(&properties, directory, show_counting);
    properties.counting = 0;
    if (properties.result == ERR_STOPPED) mode = BROWSING;
}

static void ask_name(int new_mode, const char *start) {
    mode = new_mode;
    strcpy(new_name, start);
}

static void act(int action) {
    if (!is_possible(action)) return;
    char path[PATH_MAX], parent[PATH_MAX];
    int result, some = count_marked() > 0;
    switch (action) {
        case UP:         go_up();                                 break;
        case BACK:       go_to(directory, NULL);                  break;
        case OPEN:       open_selected();                         break;
        case NEW_FOLDER: ask_name(NAMING, "");                    break;
        case SEARCH:     ask_name(SEARCHING, "");                 break;
        case PASTE:      paste();                                 break;
        case DELETE:     if (some) delete_marked(0);              break;
        case COPY:       if (some) copy_marked(0);                break;
        case CUTTING:    if (some) copy_marked(1);                break;
        case RESTORE:    if (some) restore_marked();              break;
        case EMPTY:      if (count) mode = EMPTYING;              break;
        case UNDO:       go_back(0);                              break;
        case REDO:       go_back(1);                              break;
        case SELECT_ALL: mark_range(0, count - 1);                break;
        case PROPERTIES: show_properties();                       break;
        case RENAME:
            if (selected < 0) break;
            select_only(selected);
            ask_name(RENAMING, entry_name(selected));
            break;
        case SHOW:
            if (selected < 0 || entry_path(selected, path) < 0) break;
            const char *name = path_split(path, parent);
            go_to(parent, name);
            break;
        case GO_TO_TRASH:
            result = is_directory(TRASH) ? 0 : make_directory(TRASH);
            if (result < 0) say("Trash", result);
            else go_to(TRASH, NULL);
            break;
    }
}

static void start_search(void) {
    if (!new_name[0]) return;
    strcpy(message, "Searching...");
    draw();
    message[0] = '\0';
    strcpy(looking_for, new_name);
    first = 0;
    load("");
    if (count) select_only(0);
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
static void type_name(int key) {
    int length = strlen(new_name);
    if (key == KEY_ENTER) {
        int old_mode = mode;
        mode = BROWSING;
        if (old_mode == RENAMING) rename_selected();
        else if (old_mode == SEARCHING) start_search();
        else make_folder();
    } else if (key == KEY_ESC) {
        mode = BROWSING;
    } else if (key == KEY_BACKSPACE) {
        if (length) new_name[length - 1] = '\0';
    } else if (key >= 32 && key < 127 && key != '/' && length < (int)sizeof(new_name) - 1) {
        new_name[length]     = (char)key;
        new_name[length + 1] = '\0';
    }
}

/* With Shift, mark everything from where that started */
static void move_to(int index, int shift) {
    if (index >= count) index = count - 1;
    if (index < 0) index = count ? 0 : -1;
    if (shift && index >= 0) {
        selected = index;
        mark_range(index < anchor ? index : anchor, index < anchor ? anchor : index);
    } else {
        select_only(index);
    }
    keep_in_view();
}

static void press_key(int key, int shift) {
    if (mode == NAMING || mode == RENAMING || mode == SEARCHING) {
        type_name(key);
        return;
    }
    if (mode == REPLACING) {
        transfer_answer(&transfer, key);
        go_on();
        return;
    }
    if (mode == DELETING || mode == EMPTYING) {
        int emptying = mode == EMPTYING;
        mode = BROWSING;
        if (key != 'y' && key != 'Y') return;
        if (emptying) empty_trash();
        else delete_for_good();
        return;
    }
    switch (key) {
        case KEY_UP_ARROW:   move_to(selected - 1, shift);    break;
        case KEY_DOWN_ARROW: move_to(selected + 1, shift);    break;
        case KEY_PAGE_UP:    move_to(selected - ROWS, shift); break;
        case KEY_PAGE_DOWN:  move_to(selected + ROWS, shift); break;
        case KEY_HOME:       move_to(0, shift);               break;
        case KEY_END:        move_to(count - 1, shift);       break;
        case KEY_ENTER:      open_selected();                 break;
        case KEY_BACKSPACE:  act(looking_for[0] ? BACK : UP); break;
        case KEY_ESC:        act(BACK);                       break;
        case KEY_F2:         act(RENAME);                     break;
        case KEY_DELETE:
            if (count_marked()) delete_marked(shift);
            break;
    }
}

static void press_ctrl(int key) {
    if (mode != BROWSING) return;
    if (key == 'c') act(COPY);
    if (key == 'x') act(CUTTING);
    if (key == 'v') act(PASTE);
    if (key == 'a') act(SELECT_ALL);
    if (key == 'f') act(SEARCH);
    if (key == 'z') act(UNDO);
    if (key == 'y') act(REDO);
    if (key == 'i') act(PROPERTIES);
}

static void click(int x, int y, int modifiers) {
    static uint32_t last_time = 0;
    static int last_row = -1;

    mode = BROWSING;
    if (y < LIST_TOP) {
        last_row = -1;
        if (rect_has(search_box(), x, y)) act(SEARCH);
        for (int i = BY_NAME; i <= BY_SIZE; i++) {
            if (rect_has(heading(i), x, y)) press_heading(i);
        }
        for (const signed char *b = actions(); *b >= 0; b++) {
            if (!rect_has(button(*b), x, y)) continue;
            act(*b);
            return;
        }
        return;
    }
    int row = row_at(y);
    held_ctrl = 0;
    if (row >= 0 && (modifiers & MOD_CTRL)) {
        held_ctrl   = marked[row] ? 1 : 2;       /* or it is new: release does nothing */
        marked[row] = 1;
        selected = anchor = held_row = row;
        held_x = x;
        held_y = y;
        row = -1;
    } else if (row >= 0 && (modifiers & MOD_SHIFT)) {
        move_to(row, 1);
        row = -1;
    } else if (y < LIST_TOP + ROWS * ROW) {
        /* Several could be dragged: wait for release() to select only this one */
        if (row < 0 || !marked[row]) select_only(row);
        held_row = row;
        held_x   = x;
        held_y   = y;
        if (row >= 0 && row == last_row && uptime_ms() - last_time < DOUBLE_MS) {
            held_row = -1;
            select_only(row);
            open_selected();
            row = -1;                            /* a third click starts anew */
        }
    }
    last_row  = row;
    last_time = uptime_ms();
}

/* From here on, the kernel moves them along with the pointer */
static void drag_marked(int x, int y) {
    int   dx = x - held_x, dy = y - held_y;
    char *text, label[PATH_MAX + 16] = "";
    if (held_row < 0 || dx * dx + dy * dy <= DRAG_DISTANCE * DRAG_DISTANCE) return;
    held_row = -1;
    add_marked(label);
    int result = marked_paths("", &text);
    if (result >= 0) {
        result = start_drag(text, (size_t)result, label);
        free(text);
    }
    if (result < 0) {
        say(label, result);
        return;
    }
    our_drag  = 1;
    drag_time = uptime_ms();
}

static void drop(int x, int y, int copy) {
    char target[PATH_MAX], *paths;
    drag_x = x;
    drag_y = y;
    int row = drop_row(), action = drop_button();
    drag_x = drag_y = -1;
    our_drag = 0;
    if (row >= 0) {
        if (entry_path(row, target) < 0) return;
    } else if (action == UP) {
        path_split(directory, target);
    } else if (action == GO_TO_TRASH) {
        strcpy(target, TRASH);
    } else if (y >= LIST_TOP - HEADINGS && !looking_for[0]) {
        strcpy(target, directory);
    } else {
        return;
    }
    int result = dropped_paths(&paths);
    if (result < 0) {
        say("Drop", result);
        return;
    }
    from_clipboard = 0;
    start_transfer(paths, target, copy ? COPY_ASK : MOVE);
}

static void right_click(int x, int y) {
    static const signed char on_entry[] = {OPEN, SHOW, RESTORE, COPY, CUTTING, RENAME, DELETE,
                                           PROPERTIES, -1};
    static const signed char on_nothing[] = {PASTE, NEW_FOLDER, SELECT_ALL, SEARCH, GO_TO_TRASH,
                                             EMPTY, BACK, UNDO, REDO, PROPERTIES, -1};
    mode = BROWSING;
    if (y < LIST_TOP) return;
    int row = row_at(y);
    if (row < 0 || !marked[row]) select_only(row);
    if (row >= 0) selected = row;
    menu_clear(&menu);
    for (const signed char *a = row >= 0 ? on_entry : on_nothing; *a >= 0; a++) {
        if (is_possible(*a)) menu_add(&menu, labels[*a], *a);
    }
    menu_open(&menu, x, y, window.surface.clip);
}

static void scroll(int steps) {
    first += steps * 3;
    if (first > count - ROWS) first = count - ROWS;
    if (first < 0) first = 0;
}

/* While the menu is open, it gets everything */
static void use_menu(const event_t *e) {
    int action = -1;
    if (e->type == EVENT_MOUSE_MOVE) menu_move(&menu, e->x, e->y);
    if (e->type == EVENT_KEY) action = menu_key(&menu, e->modifiers & MOD_CTRL ? 0 : e->key);
    if (e->type == EVENT_MOUSE_DOWN) action = menu_click(&menu, e->x, e->y);
    if (action >= 0) act(action);
}

int main(int argc, char **argv) {
    char start[PATH_MAX], path[PATH_MAX], parent[PATH_MAX];
    int  search = argc > 1 && strcmp(argv[1], "-search") == 0;
    int  show   = argc > 1 && strcmp(argv[1], "-show") == 0;
    join_arguments(argc, argv, show ? 2 : 1, path);
    if (search || path_resolve("/", path, start) < 0) strcpy(start, "/");
    if (is_trash(start) && !is_directory(TRASH)) make_directory(TRASH);
    int result = window_open(&window, "Files", 610, 420);
    if (result < 0) {
        printf("files: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&window, 606, 200);
    if (show) {
        const char *name = path_split(start, parent);
        go_to(parent, name);
    } else {
        go_to(start, NULL);
    }
    if (search) act(SEARCH);

    for (;;) {
        event_t event;
        task_result_t ended;
        draw();
        do {
            int soon = our_drag || uptime_ms() - drag_time < REFRESH_MS;
            if (close_later) return 0;
            result = next_event(&event, soon ? DROPPED_MS : REFRESH_MS);
        } while (result > 0 && event.type == EVENT_MOUSE_MOVE && !menu.open && held_row < 0);

        while (collect(&ended) > 0) { }          /* programs we started */
        if (result <= 0) {
            /* Something else may have changed the files */
            if (mode == BROWSING && !menu.open && held_row < 0 && !looking_for[0]) load(NULL);
            continue;
        }
        if (event.type == EVENT_CLOSE) {
            if (mode == REPLACING) transfer_end(&transfer);
            return 0;
        }
        if (event.type == EVENT_RESIZE) {
            window_resized(&window, &event);
            menu.open = 0;
            keep_in_view();
            continue;
        }
        if (event.type == EVENT_MOUSE_UP) {
            if (held_row >= 0 && !held_ctrl) select_only(held_row);
            if (held_row >= 0 && held_ctrl == 1) marked[held_row] = 0;
            held_row  = -1;
            our_drag  = 0;
            drag_time = uptime_ms();
            continue;
        }
        if (event.type == EVENT_DRAG) {
            drag_x = event.x;
            drag_y = event.y;
            continue;
        }
        /* The keyboard has to answer first */
        if (mode == REPLACING && (event.type == EVENT_DROP || event.type == EVENT_MOUSE_DOWN ||
                                  event.type == EVENT_RIGHT_DOWN)) continue;
        if (event.type == EVENT_DROP) {
            mode = BROWSING;
            menu.open = 0;
            drop(event.x, event.y, event.modifiers & MOD_CTRL);
            continue;
        }
        if (event.type == EVENT_MOUSE_MOVE && !menu.open) {
            drag_marked(event.x, event.y);
            continue;
        }
        if (mode == SHOWING) {                   /* any key or click closes them */
            if (event.type != EVENT_SCROLL) mode = BROWSING;
            continue;
        }
        message[0] = '\0';
        if (event.type == EVENT_KEY || event.type == EVENT_RIGHT_DOWN) held_row = -1;
        if (event.type == EVENT_RIGHT_DOWN) {
            right_click(event.x, event.y);
            continue;
        }
        if (menu.open) {
            use_menu(&event);
            continue;
        }
        if (event.type == EVENT_KEY) {
            if (event.modifiers & MOD_CTRL) press_ctrl(event.key);
            else press_key(event.key, event.modifiers & MOD_SHIFT);
        }
        if (event.type == EVENT_MOUSE_DOWN) click(event.x, event.y, event.modifiers);
        if (event.type == EVENT_SCROLL) scroll(event.key);
    }
}
