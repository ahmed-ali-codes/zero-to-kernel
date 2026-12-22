/* ============================================================================
 * kernel/icons.c — Icons on the Desktop
 * ============================================================================ */

#include "../include/icons.h"
#include "../include/desktop.h"
#include "../include/filesystem.h"
#include "../include/keys.h"
#include "../include/memory.h"
#include "../include/string.h"
#include "../include/timer.h"
#include "../include/undo.h"

#define CELL_WIDTH    96
#define CELL_HEIGHT   84
#define PICTURE       32                 /* width and height */
#define LINE_LENGTH   11                 /* characters; a name has two lines */
#define FILES_MAX     64
#define UPDATE_TICKS  (TIMER_HZ / 2)

#define COLOR_LABEL     0xFFFFFF
#define COLOR_SHADOW    0x10161E
#define COLOR_SELECTED  0x2F6FDE

typedef enum { TERMINAL, NOTEPAD, PAINT, TRASH, FOLDER, PAPER, PICTURES, SOUND, PROGRAM } kind_t;

static const struct {
    const char *label, *command;
    kind_t      kind;
} apps[] = {
    {"Files", "files", FOLDER},
    {"Terminal", "", TERMINAL},
    {"Notepad", "notepad", NOTEPAD},
    {"Paint", "paint", PAINT},
    {"Trash", "files /trash", TRASH},
};
#define APPS ((int)(sizeof(apps) / sizeof(apps[0])))

typedef struct {
    char   key[PATH_MAX];                /* the path of a file, the label of an app */
    kind_t kind;
    int    column, row;                  /* column 0 is on the right; -1 = no room */
    int    marked;                       /* selected, maybe together with others */
    int    was_marked;                   /* before the user began to draw a frame */
} icon_t;

#define ICONS_MAX (APPS + FILES_MAX)
static icon_t icons[ICONS_MAX];          /* first the apps */
static int    icon_count = 0;
static int    selected = -1;             /* the marked one that was clicked last */
static int    target = -1;

static icon_t old_icons[ICONS_MAX];      /* where they were before */
static int    old_count = 0;
static icon_t expected;                  /* key "" = none */

static int    arranged = 0;              /* the user has moved one: keep all places */
static int    save_wanted = 0, forget_wanted = 0;

static int    renaming = 0;
static char   typed[PATH_MAX];
static char   rename_from[PATH_MAX] = "", rename_to[PATH_MAX];

/* --------------------------------------------------------------------------
 * The files
 * -------------------------------------------------------------------------- */
static int has_ending(const char *name, const char *ending) {
    size_t length = strlen(name), size = strlen(ending);
    if (length < size) return 0;
    for (name += length - size; *ending; name++, ending++) {
        char c = *name >= 'A' && *name <= 'Z' ? (char)(*name + 32) : *name;
        if (c != *ending) return 0;
    }
    return 1;
}

static kind_t kind_of(const file_info_t *file, const char *path) {
    static const char *const pictures[] = {".png", ".jpg", ".jpeg", ".bmp"};
    char start[4];
    if (file->is_dir) return FOLDER;
    if (has_ending(file->name, ".wav")) return SOUND;
    for (int i = 0; i < 4; i++) {
        if (has_ending(file->name, pictures[i])) return PICTURES;
    }
    if (fs_read(path, 0, start, 4) == 4 && memcmp(start, "\x7F" "ELF", 4) == 0) return PROGRAM;
    return PAPER;
}

/* The apps, then the files sorted by name; still without places */
static void find_icons(void) {
    static file_info_t files[FILES_MAX];
    icon_count = 0;
    for (int i = 0; i < APPS; i++) {
        icon_t *icon = &icons[icon_count++];
        icon->marked = icon->was_marked = 0;
        strcpy(icon->key, apps[i].label);
        icon->kind = apps[i].kind;
    }
    int count = fs_list(DESKTOP_DIRECTORY, files, sizeof(files[0]), FILES_MAX);
    if (count > FILES_MAX) count = FILES_MAX;
    for (int i = 0; i < count; i++) {
        icon_t icon = {0};
        if (path_resolve(DESKTOP_DIRECTORY, files[i].name, icon.key) < 0) continue;
        icon.kind = kind_of(&files[i], icon.key);
        int k = icon_count++;
        for (; k > APPS && strcmp(icons[k - 1].key, icon.key) > 0; k--) icons[k] = icons[k - 1];
        icons[k] = icon;
    }
}

/* --------------------------------------------------------------------------
 * Their places
 * -------------------------------------------------------------------------- */
static int columns(rect_t area) { return area.width / CELL_WIDTH; }
static int rows(rect_t area)    { return area.height / CELL_HEIGHT; }

/* The icon in a cell among the first `count`, or -1 */
static int icon_in(int column, int row, int count) {
    for (int i = 0; i < count; i++) {
        if (icons[i].column == column && icons[i].row == row) return i;
    }
    return -1;
}

static int find_key(const icon_t *list, int count, const char *key) {
    for (int i = 0; i < count; i++) {
        if (strcmp(list[i].key, key) == 0) return i;
    }
    return -1;
}

static int take_cell(rect_t area, icon_t *icon, int column, int row) {
    if (column < 0 || row < 0 || column >= columns(area) || row >= rows(area) ||
        icon_in(column, row, icon_count) >= 0) return 0;
    icon->column = column;
    icon->row    = row;
    return 1;
}

static void take_first_cell(rect_t area, icon_t *icon) {
    for (int k = 0; icon->column < 0 && k < columns(area) * rows(area); k++) {
        take_cell(area, icon, k / rows(area), k % rows(area));
    }
}

/* Icons keep their old places; new ones get the first free cell. Returns 1 if
 * there are other icons than before. */
static int place_icons(rect_t area) {
    int different = icon_count != old_count;
    for (int i = 0; i < icon_count; i++) icons[i].column = icons[i].row = -1;
    for (int i = 0; i < icon_count; i++) {
        int old = find_key(old_icons, old_count, icons[i].key);
        if (old >= 0) {
            take_cell(area, &icons[i], old_icons[old].column, old_icons[old].row);
            icons[i].marked     = old_icons[old].marked;
            icons[i].was_marked = old_icons[old].was_marked;
        } else if (strcmp(icons[i].key, expected.key) == 0) {
            take_cell(area, &icons[i], expected.column, expected.row);
            expected.key[0] = '\0';
        }
        if (old < 0) different = 1;
    }
    for (int i = 0; i < icon_count; i++) take_first_cell(area, &icons[i]);
    return different;
}

/* A line of ICONS_FILE is the column, the row and the key */
static void read_places(void) {
    void *data;
    int   size = fs_load(ICONS_FILE, &data);
    if (size < 0) return;
    char *line = data;
    line[size] = '\0';
    old_count = 0;
    while (*line && old_count < ICONS_MAX) {
        icon_t *icon = &old_icons[old_count];
        char *end = strchr(line, '\n'), *space = strchr(line, ' ');
        if (end) *end = '\0';
        char *name = space ? strchr(space + 1, ' ') : 0;
        if (name && strlen(name + 1) < PATH_MAX) {
            icon->column = atoi(line);
            icon->row    = atoi(space + 1);
            strcpy(icon->key, name + 1);
            old_count++;
        }
        if (!end) break;
        line = end + 1;
    }
    kfree(data);
    arranged = 1;
}

static int write_places(void) {
    char  number[12];
    char *text = kmalloc(ICONS_MAX * (PATH_MAX + 2 * sizeof(number)) + 1);
    if (!text) return ERR_NO_MEMORY;
    char *end = text;
    for (int i = 0; i < icon_count; i++) {
        if (icons[i].column < 0) continue;
        itoa(icons[i].column, number, 10);
        end += strlen(strcpy(end, number));
        *end++ = ' ';
        itoa(icons[i].row, number, 10);
        end += strlen(strcpy(end, number));
        *end++ = ' ';
        end += strlen(strcpy(end, icons[i].key));
        *end++ = '\n';
    }
    int result = fs_create(ICONS_FILE, 0);
    if (result == 0 || result == ERR_EXISTS) result = fs_write(ICONS_FILE, text, (size_t)(end - text));
    kfree(text);
    return result;
}

/* --------------------------------------------------------------------------
 * Everything that needs the filesystem
 * -------------------------------------------------------------------------- */
static void load(rect_t area) {
    static int loaded = 0;
    char old[PATH_MAX] = "";
    if (selected >= 0) strcpy(old, icons[selected].key);
    old_count = icon_count;
    memcpy(old_icons, icons, sizeof(icons));
    if (!loaded) read_places();
    if (forget_wanted) {
        fs_delete(ICONS_FILE);
        old_count = arranged = forget_wanted = 0;
    }
    find_icons();
    if (place_icons(area) && arranged && loaded) save_wanted = 1;
    loaded   = 1;
    target   = -1;
    selected = old[0] ? find_key(icons, icon_count, old) : -1;
    if (selected < 0) renaming = 0;
}

/* See undo.h */
static void remember_rename(void) {
    char text[4 * PATH_MAX + 40], parent[PATH_MAX];
    strcpy(text, path_split(rename_from, parent));
    strcat(text, ": renamed to ");
    strcat(text, path_split(rename_to, parent));
    strcat(text, "\nM");
    strcat(text, rename_from);
    strcat(text, "\t");
    strcat(text, rename_to);
    strcat(text, "\n");
    undo_push(text, strlen(text), CHANGE_NEW);
}

static void rename_file(void) {
    int index  = find_key(icons, icon_count, rename_from);
    int result = fs_move(rename_from, rename_to);
    if (result < 0) {
        desktop_notice(result == ERR_EXISTS ? "This name is already in use."
                                            : "This name is not possible.");
    } else {
        remember_rename();
        if (index >= 0) strcpy(icons[index].key, rename_to);  /* it stays where it is */
        if (index >= 0 && arranged) save_wanted = 1;
    }
    rename_from[0] = '\0';
}

int icons_update(rect_t area) {
    static uint32_t seen, last;
    static int      loaded = 0;
    uint32_t now = timer_get_ticks();
    int asked   = rename_from[0] || forget_wanted;
    int changed = !loaded || (seen != fs_changes() && now - last >= UPDATE_TICKS);
    if (!asked && !changed && !save_wanted) return 0;
    if (fs_try_lock() < 0) return 0;     /* later; the desktop must not wait */
    if (rename_from[0]) rename_file();
    if (asked || changed) {
        seen   = fs_changes();
        last   = now;
        loaded = 1;
        load(area);
    }
    if (save_wanted) {
        save_wanted = 0;
        if (write_places() < 0) desktop_notice("The places of the icons could not be saved.");
    }
    fs_unlock();
    return 1;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

static rect_t cell(rect_t area, const icon_t *icon) {
    return rect(area.x + area.width - (icon->column + 1) * CELL_WIDTH,
                area.y + icon->row * CELL_HEIGHT, CELL_WIDTH, CELL_HEIGHT);
}

static void draw_picture(const surface_t *s, kind_t kind, int x, int y) {
    #define BOX(left, top, width, height, color) \
        draw_rect(s, rect(x + (left), y + (top), width, height), color)
    switch (kind) {
        case TERMINAL:
            BOX(0, 3, 32, 26, 0x6B7480);
            BOX(2, 8, 28, 19, 0x101418);
            for (int i = 0; i < 2; i++) {
                draw_line(s, x + 5 + i, y + 12, x + 9 + i, y + 16, 0x7CDB7C);
                draw_line(s, x + 9 + i, y + 16, x + 5 + i, y + 20, 0x7CDB7C);
            }
            BOX(13, 20, 8, 2, 0x7CDB7C);
            break;
        case FOLDER:
            BOX(1, 4, 13, 6, 0xC98F28);
            BOX(1, 7, 30, 21, 0xC98F28);
            BOX(1, 11, 30, 17, 0xE5A93B);
            break;
        case TRASH:
            BOX(12, 1, 8, 3, 0xAEB8C4);
            BOX(4, 4, 24, 3, 0xAEB8C4);
            BOX(6, 9, 20, 21, 0xD5DAE1);
            for (int i = 0; i < 3; i++) BOX(10 + i * 5, 12, 2, 15, 0x6B7480);
            break;
        case PAINT:
            BOX(1, 3, 30, 26, 0xFFFFFF);
            BOX(5, 7, 9, 8, 0xE03131);
            BOX(17, 7, 9, 8, 0x2F6FDE);
            BOX(5, 17, 9, 8, 0xF2C037);
            BOX(17, 17, 9, 8, 0x37B24D);
            break;
        case PICTURES:
            BOX(1, 4, 30, 24, 0xFFFFFF);
            BOX(3, 6, 26, 20, 0x8EC5F0);
            BOX(21, 8, 5, 5, 0xF2C037);
            for (int i = 0; i < 10; i++) BOX(13 - i, 16 + i, 2 * i + 1, 1, 0x37874A);
            break;
        case PROGRAM:
            BOX(1, 4, 30, 24, 0xF5F6F8);
            BOX(1, 4, 30, 6, 0x2F6FDE);
            BOX(26, 6, 3, 2, 0xFFFFFF);
            for (int i = 0; i < 3; i++) BOX(5, 14 + i * 4, 18 - i * 4, 2, 0x6B7480);
            break;
        case NOTEPAD: case PAPER: case SOUND:
            BOX(5, 1, 22, 30, 0xFBFBF8);
            if (kind == NOTEPAD) BOX(5, 1, 22, 5, 0x2F6FDE);
            if (kind == SOUND) {
                BOX(14, 7, 2, 16, 0x6741D9);
                BOX(16, 7, 6, 3, 0x6741D9);
                BOX(10, 20, 6, 5, 0x6741D9);
            } else {
                for (int i = 0; i < 5; i++) BOX(9, 9 + i * 4, i == 4 ? 8 : 14, 1, 0x6B7480);
            }
            break;
    }
    #undef BOX
}

static void draw_line_of_label(const surface_t *s, rect_t c, int line, const char *text, int on) {
    int width = (int)strlen(text) * FONT_WIDTH;
    int x = c.x + (c.width - width) / 2, y = c.y + 8 + PICTURE + 4 + line * FONT_HEIGHT;
    if (!width) return;
    if (on) draw_rect(s, rect(x - 3, y, width + 6, FONT_HEIGHT), COLOR_SELECTED);
    else draw_text(s, x + 1, y + 1, text, COLOR_SHADOW);      /* readable on any picture */
    draw_text(s, x, y, text, COLOR_LABEL);
}

static void draw_label(const surface_t *s, rect_t c, const char *name, int on) {
    char line[LINE_LENGTH + 1] = "";
    int  length = (int)strlen(name), split = length;
    if (length > LINE_LENGTH) {
        split = LINE_LENGTH;                                  /* better at a space or dot */
        for (int i = LINE_LENGTH; i > 0; i--) {
            if (name[i] != ' ' && name[i] != '.') continue;
            split = i;
            break;
        }
    }
    strncpy(line, name, (size_t)split);
    line[split] = '\0';
    draw_line_of_label(s, c, 0, line, on);

    const char *rest = name + split;
    while (*rest == ' ') rest++;
    strncpy(line, rest, LINE_LENGTH);
    line[LINE_LENGTH] = '\0';
    if (strlen(rest) > LINE_LENGTH) strcpy(line + LINE_LENGTH - 2, "..");
    draw_line_of_label(s, c, 1, line, on);
}

/* The end of the new name, in one line that is as wide as the cell */
static void draw_typed(const surface_t *s, rect_t c) {
    char line[PATH_MAX + 1];
    int  length = (int)strlen(typed), start = length > LINE_LENGTH - 1 ? length - LINE_LENGTH + 1 : 0;
    strcpy(line, typed + start);
    strcat(line, "_");
    rect_t box = rect(c.x, c.y + 8 + PICTURE + 2, c.width, FONT_HEIGHT + 4);
    draw_rect(s, box, COLOR_LABEL);
    draw_border(s, box, COLOR_SELECTED);
    draw_text(s, c.x + 4, box.y + 2, line, COLOR_SHADOW);
}

void icons_draw(const surface_t *s, rect_t area) {
    for (int i = 0; i < icon_count; i++) {
        rect_t c = cell(area, &icons[i]);
        if (icons[i].column < 0 || rect_is_empty(rect_overlap(c, s->clip))) continue;
        if (i == target) {
            for (int k = 0; k < 2; k++) {
                draw_border(s, rect(c.x + 22 + k, c.y + 2 + k, c.width - 44 - 2 * k,
                                    PICTURE + 12 - 2 * k), COLOR_LABEL);
            }
        }
        draw_picture(s, icons[i].kind, c.x + (CELL_WIDTH - PICTURE) / 2, c.y + 8);
        if (i == selected && renaming) draw_typed(s, c);
        else draw_label(s, c, icons_name(i), icons[i].marked);
    }
}

/* --------------------------------------------------------------------------
 * Clicks
 * -------------------------------------------------------------------------- */
int icons_at(rect_t area, int x, int y) {
    for (int i = 0; i < icon_count; i++) {
        rect_t c = cell(area, &icons[i]);
        if (icons[i].column < 0) continue;
        if (rect_has(rect(c.x + 8, c.y + 4, c.width - 16, c.height - 8), x, y)) return i;
    }
    return -1;
}

void icons_select(int index) {
    for (int i = 0; i < icon_count; i++) icons[i].marked = i == index;
    selected = index;
    renaming = 0;
}

void icons_mark(int index, int on) {
    icons[index].marked = on;
    renaming = 0;
    if (on) {
        selected = index;
        return;
    }
    if (selected == index) selected = -1;
    for (int i = 0; i < icon_count && selected < 0; i++) {
        if (icons[i].marked) selected = i;
    }
}

int icons_is_marked(int index) { return icons[index].marked; }
int icons_selected(void)       { return selected; }

int icons_marked_count(void) {
    int count = 0;
    for (int i = 0; i < icon_count; i++) count += icons[i].marked;
    return count;
}

void icons_frame_start(void) {
    for (int i = 0; i < icon_count; i++) icons[i].was_marked = icons[i].marked;
}

int icons_frame(rect_t area, rect_t frame) {
    int different = 0;
    for (int i = 0; i < icon_count; i++) {
        rect_t c = cell(area, &icons[i]);
        rect_t inner = rect(c.x + 24, c.y + 8, c.width - 48, c.height - 24);
        int on = icons[i].was_marked ||
                 (icons[i].column >= 0 && !rect_is_empty(rect_overlap(inner, frame)));
        if (on == icons[i].marked) continue;
        icons_mark(i, on);
        different = 1;
    }
    return different;
}

const char *icons_marked_paths(void) {
    static char text[FILES_MAX * PATH_MAX];
    char *end = text;
    for (int i = APPS; i < icon_count; i++) {
        if (!icons[i].marked) continue;
        if (end > text) *end++ = '\t';
        end += strlen(strcpy(end, icons[i].key));
    }
    *end = '\0';
    return text;
}

const char *icons_path(int index) { return index >= APPS ? icons[index].key : 0; }

const char *icons_name(int index) {
    return index < APPS ? icons[index].key : icons[index].key + sizeof(DESKTOP_DIRECTORY);
}

void icons_command(int index, int show, char *command) {
    if (index < APPS) {
        strcpy(command, apps[index].command);
        return;
    }
    strcpy(command, show ? "files -show " : "open ");
    strcat(command, icons[index].key);
}

/* --------------------------------------------------------------------------
 * Moving
 * -------------------------------------------------------------------------- */
const char *icons_directory(int index) {
    if (index < 0) return 0;
    if (index < APPS) return icons[index].kind == TRASH ? "/trash" : 0;
    return icons[index].kind == FOLDER ? icons[index].key : 0;
}

void icons_set_target(int index) { target = index; }

/* The cell at a point. Next to the grid, it is the nearest one. */
static void cell_at(rect_t area, int x, int y, int *column, int *row) {
    *column = (area.x + area.width - 1 - x) / CELL_WIDTH;
    *row    = y < area.y ? 0 : (y - area.y) / CELL_HEIGHT;
    if (*column >= columns(area)) *column = columns(area) - 1;
    if (*row >= rows(area)) *row = rows(area) - 1;
}

/* All marked ones, by this many cells. Where that is not possible, they stay, or
 * go to the first free cell. */
static void move_marked(rect_t area, int columns_left, int rows_down) {
    static int from_column[ICONS_MAX], from_row[ICONS_MAX];
    for (int i = 0; i < icon_count; i++) {
        from_column[i] = icons[i].column;
        from_row[i]    = icons[i].row;
        if (icons[i].marked) icons[i].column = icons[i].row = -1;
    }
    for (int i = 0; i < icon_count; i++) {
        if (!icons[i].marked || from_column[i] < 0) continue;
        take_cell(area, &icons[i], from_column[i] + columns_left, from_row[i] + rows_down);
    }
    for (int i = 0; i < icon_count; i++) {
        if (icons[i].column < 0) take_cell(area, &icons[i], from_column[i], from_row[i]);
    }
    for (int i = 0; i < icon_count; i++) take_first_cell(area, &icons[i]);
}

void icons_put(rect_t area, int x, int y) {
    int column, row;
    if (selected < 0) return;
    icon_t *icon = &icons[selected];
    cell_at(area, x, y, &column, &row);
    if (icon->column == column && icon->row == row) return;
    int other = icon_in(column, row, icon_count);
    if (icons_marked_count() > 1) {
        move_marked(area, column - icon->column, row - icon->row);
    } else {
        if (other >= 0) {
            icons[other].column = icon->column;
            icons[other].row    = icon->row;
        }
        icon->column = column;
        icon->row    = row;
    }
    arranged = save_wanted = 1;
}

void icons_expect(rect_t area, int x, int y, const char *path) {
    int index = find_key(icons, icon_count, path);
    if (index >= 0) {                                         /* it is here already */
        icons_select(index);
        icons_put(area, x, y);
        return;
    }
    strcpy(expected.key, path);
    cell_at(area, x, y, &expected.column, &expected.row);
    arranged = 1;
}

void icons_arrange(void) { forget_wanted = 1; }

/* --------------------------------------------------------------------------
 * Renaming
 * -------------------------------------------------------------------------- */
void icons_rename(void) {
    if (selected < APPS) return;
    renaming = 1;
    strcpy(typed, icons_name(selected));
}

int  icons_is_renaming(void) { return renaming; }
void icons_rename_stop(void) { renaming = 0; }

void icons_rename_key(int key) {
    size_t length = strlen(typed);
    if (key == KEY_ESC) {
        renaming = 0;
    } else if (key == KEY_ENTER) {
        renaming = 0;
        if (!length || strcmp(typed, icons_name(selected)) == 0) return;
        if (path_resolve(DESKTOP_DIRECTORY, typed, rename_to) < 0) {
            desktop_notice("This name is too long.");
            return;
        }
        strcpy(rename_from, icons[selected].key);             /* icons_update() does it */
    } else if (key == KEY_BACKSPACE) {
        if (length) typed[length - 1] = '\0';
    } else if (key >= 32 && key < 127 && key != '/' && length < sizeof(typed) - 1) {
        typed[length]     = (char)key;
        typed[length + 1] = '\0';
    }
}
