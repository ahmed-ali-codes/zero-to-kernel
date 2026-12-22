/* files [directory] — file manager in a window
 *
 * Double click or Enter opens: directories here, programs directly, and all
 * other files in Notepad. Sounds are played, pictures shown.
 *
 * Ctrl+C, Ctrl+X and Ctrl+V copy and move. The path of the file goes to the
 * clipboard that all programs share, so this works between two windows.
 *
 * Delete moves to the trash, see trash.h. Shift+Delete and Delete in the trash
 * delete for good. */

#include "trash.h"
#include "window.h"

#define WIDTH       window.surface.width
#define HEIGHT      window.surface.height
#define TOOLBAR     36
#define PATH_LINE   24
#define ROW         20
#define STATUS      26
#define LIST_TOP    (TOOLBAR + PATH_LINE)
#define ROWS        ((HEIGHT - LIST_TOP - STATUS) / ROW)
#define DOUBLE_MS   450
#define REFRESH_MS  2000

#define BACKGROUND  0xF5F6F8
#define STRIPE      0xE9ECF0
#define BAR         0x2A333F
#define TEXT        0x1C232B
#define FAINT       0x6B7480
#define SELECTED    0x2F6FDE
#define FOLDER      0xE5A93B
#define PAPER       0x9AA6B4

static window_t     window;
static char         directory[PATH_MAX] = "/";
static file_info_t *entries = NULL;
static int          count = 0;
static int          selected = -1;
static int          first = 0;                /* row at the top of the list */
static char         message[2 * PATH_MAX + 80] = "";
static int          trash_error = 0;           /* why it has to be deleted for good */

static enum { BROWSING, NAMING, RENAMING, DELETING, EMPTYING } mode = BROWSING;
static char         new_name[PATH_MAX];

#define CUT "cut:"                            /* before the path in the clipboard */

enum { UP, NEW_FOLDER, DELETE, OPEN, COPY, CUTTING, PASTE, RENAME, GO_TO_TRASH,
       RESTORE, EMPTY, BUTTONS };
static const char *const labels[BUTTONS] = {"Up", "New folder", "Delete", "Open",
                                            "Copy", "Cut", "Paste", "Rename", "Trash",
                                            "Restore", "Empty trash"};

/* The buttons for the current directory, from left to right */
static const signed char normal_buttons[] = {UP, NEW_FOLDER, DELETE, OPEN, COPY, CUTTING,
                                             PASTE, RENAME, GO_TO_TRASH, -1};
static const signed char trash_buttons[]  = {UP, RESTORE, DELETE, OPEN, COPY, EMPTY, -1};
static const signed char inside_buttons[] = {UP, DELETE, OPEN, COPY, -1};

static const signed char *buttons(void) {
    if (is_trash(directory)) return trash_buttons;
    return is_in_trash(directory) ? inside_buttons : normal_buttons;
}

/* The place of a button; empty if it is not there now */
static rect_t button(int index) {
    int x = 8;
    for (const signed char *b = buttons(); *b >= 0; b++) {
        int width = (int)strlen(labels[*b]) * FONT_WIDTH + 20;
        if (*b == index) return rect(x, 6, width, TOOLBAR - 12);
        x += width + 6;
    }
    return rect(0, 0, 0, 0);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static void draw_entry(const surface_t *s, int index, int y) {
    const file_info_t *e = &entries[index];
    int on = index == selected;
    draw_rect(s, rect(0, y, WIDTH, ROW), on ? SELECTED : index % 2 ? STRIPE : BACKGROUND);
    if (e->is_dir) {
        draw_rect(s, rect(10, y + 4, 6, 2), FOLDER);
        draw_rect(s, rect(10, y + 6, 14, 10), FOLDER);
    } else {
        draw_rect(s, rect(12, y + 3, 10, 14), PAPER);
        for (int i = 0; i < 3; i++) draw_rect(s, rect(14, y + 6 + i * 3, 6, 1), 0xFFFFFF);
    }
    draw_text(s, 32, y + 2, e->name, on ? 0xFFFFFF : TEXT);
    if (e->is_dir) return;
    char size[24];
    itoa(e->size, size, 10);
    strcat(size, " bytes");
    int x = WIDTH - 12 - (int)strlen(size) * FONT_WIDTH;
    draw_rect(s, rect(x - 8, y, WIDTH - x + 8, ROW), on ? SELECTED : index % 2 ? STRIPE : BACKGROUND);
    draw_text(s, x, y + 2, size, on ? 0xFFFFFF : FAINT);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, BACKGROUND);
    draw_rect(s, rect(0, 0, WIDTH, TOOLBAR), BAR);
    for (const signed char *b = buttons(); *b >= 0; b++) {
        draw_button(s, button(*b), labels[*b], 0);
    }
    draw_rect(s, rect(0, TOOLBAR, WIDTH, PATH_LINE), 0xD5DAE1);
    draw_text(s, 10, TOOLBAR + 4, directory, TEXT);

    for (int i = 0; i < ROWS && first + i < count; i++) draw_entry(s, first + i, LIST_TOP + i * ROW);
    if (count == 0) draw_text(s, 32, LIST_TOP + 8, "(empty)", FAINT);

    rect_t status = rect(0, HEIGHT - STATUS, WIDTH, STATUS);
    char text[2 * PATH_MAX + 80], origin[PATH_MAX];
    if (mode == NAMING || mode == RENAMING) {
        strcpy(text, mode == NAMING ? "New folder: " : "New name: ");
        strcat(text, new_name);
        strcat(text, "_");
    } else if (mode == DELETING) {
        text[0] = '\0';
        if (trash_error) {
            strcpy(text, "Trash: ");
            strcat(text, error_text(trash_error));
            strcat(text, ". ");
        }
        strcat(text, "Y: delete \"");
        strcat(text, entries[selected].name);
        strcat(text, "\" for good   any other key: no");
    } else if (mode == EMPTYING) {
        strcpy(text, "Y: delete everything in the trash for good   any other key: no");
    } else if (message[0]) {
        strcpy(text, message);
    } else if (is_trash(directory) && selected >= 0 &&
               trash_origin(entries[selected].name, origin) == 0) {
        strcpy(text, "Was ");
        strcat(text, origin);
    } else {
        itoa(count, text, 10);
        strcat(text, count == 1 ? " item" : " items");
        if (count > ROWS) strcat(text, "  (scroll for more)");
    }
    draw_rect(s, status, mode == BROWSING ? BAR : 0x8A3B12);
    draw_text(s, 10, status.y + 5, text, 0xFFFFFF);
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

/* Read the directory again. The entry called `name` ends up selected. */
static void load(const char *name) {
    char wanted[PATH_MAX] = "";
    if (name) strcpy(wanted, name);
    else if (selected >= 0) strcpy(wanted, entries[selected].name);

    file_info_t *list;
    int result = read_directory(directory, &list);
    free(entries);
    entries  = result < 0 ? NULL : list;
    count    = result < 0 ? 0 : result;
    selected = -1;
    if (result < 0) say(directory, result);

    /* The list of old places is no business of the user */
    for (int i = 0; is_trash(directory) && i < count; i++) {
        if (strcmp(entries[i].name, TRASH_PLACES) != 0) continue;
        count--;
        for (; i < count; i++) entries[i] = entries[i + 1];
    }

    /* Directories first; both parts are already sorted by name */
    for (int i = 0, directories = 0; i < count; i++) {
        if (!entries[i].is_dir) continue;
        file_info_t moving = entries[i];
        for (int k = i; k > directories; k--) entries[k] = entries[k - 1];
        entries[directories++] = moving;
    }
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].name, wanted) == 0) selected = i;
    }
}

static void go_to(const char *path, const char *select) {
    char old[PATH_MAX];
    strcpy(old, directory);
    strcpy(directory, path);
    first = 0;
    if (!is_directory(directory)) strcpy(directory, "/");
    load(select ? select : "");
    if (count && selected < 0) selected = 0;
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

/* These open their own window; the others need a terminal */
static int has_window(const char *name) {
    static const char *const names[] = {"files", "notepad", "clock", "snake",
                                        "settings", "pictures", "paint",
                                        "calculator"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(name, names[i]) == 0) return 1;
    }
    return 0;
}

static void open_selected(void) {
    char path[PATH_MAX], magic[4], command[PATH_MAX + 12] = "";
    if (selected < 0) return;
    const file_info_t *e = &entries[selected];
    int result = path_resolve(directory, e->name, path);
    if (result < 0) {
        say(e->name, ERR_PATH_TOO_LONG);
        return;
    }
    if (e->is_dir) {
        go_to(path, NULL);
        return;
    }
    int program = read_file(path, 0, magic, 4) == 4 && memcmp(magic, "\x7F" "ELF", 4) == 0;
    if (program && has_window(e->name)) {
        result = start_program(path, e->name);
    } else if (program) {
        result = open_terminal(path);
    } else if (has_ending(e->name, ".wav")) {
        strcpy(command, "play ");
        strcat(command, path);
        result = open_terminal(command);
    } else if (is_picture(e->name)) {
        strcpy(command, "pictures ");
        strcat(command, path);
        result = start_program("/bin/pictures", command);
    } else {
        strcpy(command, "notepad ");
        strcat(command, path);
        result = start_program("/bin/notepad", command);
    }
    if (result < 0) say(e->name, result);
}

/* The selected entry is gone: select the next one */
static void after_removal(void) {
    int at = selected;
    load(NULL);
    selected = at < count ? at : count - 1;
    keep_in_view();
}

static void delete_for_good(void) {
    char path[PATH_MAX], name[PATH_MAX];
    strcpy(name, entries[selected].name);
    strcpy(message, "Deleting...");
    draw();
    message[0] = '\0';
    int result = path_resolve(directory, name, path) < 0 ? ERR_PATH_TOO_LONG : delete_all(path);
    if (result < 0) {
        load(NULL);                              /* some of it may be gone */
        say(name, result);
        return;
    }
    after_removal();
}

/* Move to the trash. If that is not possible or not wanted, ask first. */
static void delete_selected(int for_good) {
    char path[PATH_MAX];
    const char *name = entries[selected].name;
    if (path_resolve(directory, name, path) < 0) {
        say(name, ERR_PATH_TOO_LONG);
        return;
    }
    if (same_path(path, "/bin") || same_path(path, "/root")) {
        strcpy(message, name);
        strcat(message, ": MiniOS needs this folder");
        return;
    }
    trash_error = 0;
    if (is_trash(path)) {
        mode = EMPTYING;
        return;
    }
    if (!for_good && !is_in_trash(path)) {
        trash_error = trash_put(path);
        if (trash_error == 0) {
            char gone[PATH_MAX];
            strcpy(gone, name);
            after_removal();
            strcpy(message, gone);
            strcat(message, ": moved to the trash");
            return;
        }
    }
    mode = DELETING;
}

static void empty_trash(void) {
    strcpy(message, "Deleting...");
    draw();
    message[0] = '\0';
    int result = trash_empty();
    if (is_trash(directory)) make_directory(TRASH);        /* we are still in it */
    load(NULL);
    keep_in_view();
    if (result < 0) say("Trash", result);
    else strcpy(message, "The trash is empty");
}

static void restore_selected(void) {
    char name[PATH_MAX], path[PATH_MAX];
    strcpy(name, entries[selected].name);
    int result = trash_restore(name, path);
    if (result < 0) {
        say(name, result);
        return;
    }
    after_removal();
    strcpy(message, "Restored: ");
    strcat(message, path);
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
    load(new_name);
    keep_in_view();
}

static void rename_selected(void) {
    char old_path[PATH_MAX], new_path[PATH_MAX];
    if (!new_name[0]) return;
    int result = path_resolve(directory, entries[selected].name, old_path) < 0 ||
                 path_resolve(directory, new_name, new_path) < 0 ? ERR_PATH_TOO_LONG
                                                                 : move_file(old_path, new_path);
    if (result < 0) {
        say(new_name, result);
        return;
    }
    load(new_name);
    keep_in_view();
}

static void copy_selected(int cut) {
    char path[PATH_MAX + sizeof(CUT)] = "";
    const char *name = entries[selected].name;
    if (cut) strcpy(path, CUT);
    int result = ERR_PATH_TOO_LONG;
    if (path_resolve(directory, name, path + strlen(path)) == 0) result = copy_text(path, strlen(path));
    if (result < 0) {
        say(name, result);
        return;
    }
    strcpy(message, name);
    strcat(message, cut ? ": go to a folder and paste to move it" : ": can be pasted now");
}

static void paste(void) {
    char *text, from[PATH_MAX], to[PATH_MAX], parent[PATH_MAX];
    file_info_t info;
    int length = paste_text(&text);
    int cut    = length > 0 && strncmp(text, CUT, strlen(CUT)) == 0;
    const char *path = length > 0 ? text + (cut ? strlen(CUT) : 0) : "";
    int found = path[0] == '/' && path_resolve("/", path, from) == 0 && strcmp(from, "/") != 0 &&
                file_info(from, &info) == 0;
    if (length >= 0) free(text);
    if (!found) {
        strcpy(message, "Copy or cut a file or folder first");
        return;
    }

    const char *name = path_split(from, parent);
    int result;
    if (cut && strcmp(parent, directory) == 0) {
        strcpy(message, name);
        strcat(message, ": is here already");
        return;
    }
    strcpy(message, cut ? "Moving..." : "Copying...");
    draw();
    message[0] = '\0';
    if (cut) {
        result = path_resolve(directory, name, to) < 0 ? ERR_PATH_TOO_LONG : move_file(from, to);
        if (result == 0) copy_text("", 0);        /* its old path is no use any more */
    } else {
        result = free_name(directory, name, to);
        if (result == 0) result = copy_file(from, to);
    }
    if (result < 0) {
        say(name, result);
        return;
    }
    load(path_split(to, parent));
    keep_in_view();
}

static void press_button(int index) {
    if (rect_is_empty(button(index))) return;
    if (index == GO_TO_TRASH) {
        int result = is_directory(TRASH) ? 0 : make_directory(TRASH);
        if (result < 0) say("Trash", result);
        else go_to(TRASH, NULL);
    }
    if (index == RESTORE && selected >= 0) restore_selected();
    if (index == EMPTY && count > 0) mode = EMPTYING;
    if (index == UP) go_up();
    if (index == OPEN) open_selected();
    if (index == DELETE && selected >= 0) delete_selected(0);
    if (index == COPY && selected >= 0) copy_selected(0);
    if (index == CUTTING && selected >= 0) copy_selected(1);
    if (index == PASTE) paste();
    if (index == RENAME && selected >= 0) {
        mode = RENAMING;
        strcpy(new_name, entries[selected].name);
    }
    if (index == NEW_FOLDER) {
        mode = NAMING;
        new_name[0] = '\0';
    }
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
static void type_name(int key) {
    int length = strlen(new_name);
    if (key == KEY_ENTER) {
        int renaming = mode == RENAMING;
        mode = BROWSING;
        if (renaming) rename_selected();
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

static void select_entry(int index) {
    if (index >= count) index = count - 1;
    if (index < 0) index = count ? 0 : -1;
    selected = index;
    keep_in_view();
}

static void press_key(int key, int shift) {
    if (mode == NAMING || mode == RENAMING) {
        type_name(key);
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
        case KEY_UP_ARROW:   select_entry(selected - 1);    break;
        case KEY_DOWN_ARROW: select_entry(selected + 1);    break;
        case KEY_PAGE_UP:    select_entry(selected - ROWS); break;
        case KEY_PAGE_DOWN:  select_entry(selected + ROWS); break;
        case KEY_ENTER:      open_selected();               break;
        case KEY_BACKSPACE:  go_up();                       break;
        case KEY_DELETE:
            if (selected >= 0) delete_selected(shift);
            break;
        case KEY_F2:         press_button(RENAME);          break;
    }
}

static void press_ctrl(int key) {
    if (mode != BROWSING) return;
    if (key == 'c') press_button(COPY);
    if (key == 'x') press_button(CUTTING);
    if (key == 'v') press_button(PASTE);
}

static void click(int x, int y) {
    static uint32_t last_time = 0;
    static int last_row = -1;

    mode = BROWSING;
    for (int i = 0; i < BUTTONS; i++) {
        if (rect_has(button(i), x, y)) press_button(i);
    }
    int row = -1;
    if (y >= LIST_TOP && y < LIST_TOP + ROWS * ROW) row = first + (y - LIST_TOP) / ROW;
    if (row >= count) row = -1;
    if (row >= 0) {
        selected = row;
        if (row == last_row && uptime_ms() - last_time < DOUBLE_MS) {
            open_selected();
            row = -1;                            /* a third click starts anew */
        }
    }
    last_row  = row;
    last_time = uptime_ms();
}

static void scroll(int steps) {
    first += steps * 3;
    if (first > count - ROWS) first = count - ROWS;
    if (first < 0) first = 0;
}

int main(int argc, char **argv) {
    char start[PATH_MAX];
    if (argc < 2 || path_resolve("/", argv[1], start) < 0) strcpy(start, "/");
    int result = window_open(&window, "Files", 610, 420);
    if (result < 0) {
        printf("files: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&window, 606, 200);
    go_to(start, NULL);

    for (;;) {
        event_t event;
        task_result_t ended;
        draw();
        do {
            result = next_event(&event, REFRESH_MS);
        } while (result > 0 && (event.type == EVENT_MOUSE_MOVE || event.type == EVENT_MOUSE_UP));

        while (collect(&ended) > 0) { }          /* programs we started */
        if (result <= 0) {
            /* Something else may have changed the files */
            if (mode == BROWSING) load(NULL);
            continue;
        }
        if (event.type == EVENT_CLOSE) return 0;
        if (event.type == EVENT_RESIZE) {
            window_resized(&window, &event);
            keep_in_view();
            continue;
        }
        message[0] = '\0';
        if (event.type == EVENT_KEY) {
            if (event.modifiers & MOD_CTRL) press_ctrl(event.key);
            else press_key(event.key, event.modifiers & MOD_SHIFT);
        }
        if (event.type == EVENT_MOUSE_DOWN) click(event.x, event.y);
        if (event.type == EVENT_SCROLL) scroll(event.key);
    }
}
