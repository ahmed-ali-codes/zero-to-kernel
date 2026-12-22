/* ============================================================================
 * kernel/icons.c — Icons on the Desktop
 * ============================================================================ */

#include "../include/icons.h"
#include "../include/filesystem.h"
#include "../include/string.h"
#include "../include/timer.h"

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

static file_info_t files[FILES_MAX];
static kind_t      kinds[FILES_MAX];
static int         file_count = 0;
static int         selected = -1;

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

static kind_t kind_of(const file_info_t *file) {
    static const char *const pictures[] = {".png", ".jpg", ".jpeg", ".bmp"};
    char path[PATH_MAX], start[4];
    if (file->is_dir) return FOLDER;
    if (has_ending(file->name, ".wav")) return SOUND;
    for (int i = 0; i < 4; i++) {
        if (has_ending(file->name, pictures[i])) return PICTURES;
    }
    if (path_resolve(DESKTOP_DIRECTORY, file->name, path) == 0 &&
        fs_read(path, 0, start, 4) == 4 && memcmp(start, "\x7F" "ELF", 4) == 0) return PROGRAM;
    return PAPER;
}

static void load(void) {
    char old[PATH_MAX] = "";
    if (selected >= APPS) strcpy(old, files[selected - APPS].name);

    int count = fs_list(DESKTOP_DIRECTORY, files, FILES_MAX);
    if (count > FILES_MAX) count = FILES_MAX;
    file_count = count < 0 ? 0 : count;
    for (int i = 1; i < file_count; i++) {
        file_info_t moving = files[i];
        int k = i;
        for (; k > 0 && strcmp(files[k - 1].name, moving.name) > 0; k--) files[k] = files[k - 1];
        files[k] = moving;
    }
    if (selected >= APPS) selected = -1;
    for (int i = 0; i < file_count; i++) {
        kinds[i] = kind_of(&files[i]);
        if (old[0] && strcmp(files[i].name, old) == 0) selected = APPS + i;
    }
}

int icons_update(void) {
    static uint32_t seen, last;
    static int      loaded = 0;
    uint32_t now = timer_get_ticks();
    if (loaded && (seen == fs_changes() || now - last < UPDATE_TICKS)) return 0;
    if (fs_try_lock() < 0) return 0;     /* later; the desktop must not wait */
    seen   = fs_changes();
    last   = now;
    loaded = 1;
    load();
    fs_unlock();
    return 1;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

/* From top to bottom, then the next column to the left */
static rect_t cell(rect_t area, int index) {
    int rows = area.height / CELL_HEIGHT;
    if (rows < 1) rows = 1;
    return rect(area.x + area.width - (index / rows + 1) * CELL_WIDTH,
                area.y + index % rows * CELL_HEIGHT, CELL_WIDTH, CELL_HEIGHT);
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

void icons_draw(const surface_t *s, rect_t area) {
    for (int i = 0; i < APPS + file_count; i++) {
        rect_t c = cell(area, i);
        if (c.x < area.x) return;
        if (rect_is_empty(rect_overlap(c, s->clip))) continue;
        draw_picture(s, i < APPS ? apps[i].kind : kinds[i - APPS],
                     c.x + (CELL_WIDTH - PICTURE) / 2, c.y + 8);
        draw_label(s, c, i < APPS ? apps[i].label : files[i - APPS].name, i == selected);
    }
}

/* --------------------------------------------------------------------------
 * Clicks
 * -------------------------------------------------------------------------- */
int icons_at(rect_t area, int x, int y) {
    for (int i = 0; i < APPS + file_count; i++) {
        rect_t c = cell(area, i);
        if (c.x < area.x) return -1;
        if (rect_has(rect(c.x + 8, c.y + 4, c.width - 16, c.height - 8), x, y)) return i;
    }
    return -1;
}

void icons_select(int index) { selected = index; }
int  icons_selected(void)    { return selected; }
int  icons_is_file(int index) { return index >= APPS; }

void icons_command(int index, int show, char *command) {
    if (index < APPS) {
        strcpy(command, apps[index].command);
        return;
    }
    strcpy(command, show ? "files -show " DESKTOP_DIRECTORY "/" : "open " DESKTOP_DIRECTORY "/");
    strncat(command, files[index - APPS].name, ICON_COMMAND_MAX - 1 - strlen(command));
}
