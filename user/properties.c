/* user/properties.c — see properties.h */

#include "properties.h"
#include "trash.h"

#define LINE        20
#define EDGE        12
#define TITLE       24
#define VALUES      (EDGE + 10 * FONT_WIDTH)      /* where the second column starts */

#define PAPER       0xFBFBFC
#define TITLE_BAR   0x2F6FDE
#define INK         0x1C232B
#define FAINT       0x6B7480

/* --------------------------------------------------------------------------
 * Counting
 * -------------------------------------------------------------------------- */
void properties_start(properties_t *p, int items) {
    memset(p, 0, sizeof(*p));
    p->items    = items;
    p->counting = 1;
}

static int count_directory(properties_t *p, const char *directory, int (*step)(void)) {
    file_info_t *entries;
    if (step()) return ERR_STOPPED;
    int count = read_directory(directory, &entries), result = 0;
    if (count < 0) return count;
    for (int i = 0; i < count && result == 0; i++) {
        char path[PATH_MAX];
        if (is_trash(directory) && strcmp(entries[i].name, TRASH_PLACES) == 0) continue;
        if (!entries[i].is_dir) {
            p->files++;
            p->bytes += entries[i].size;
            continue;
        }
        p->directories++;
        result = path_resolve(directory, entries[i].name, path) < 0
                     ? ERR_PATH_TOO_LONG : count_directory(p, path, step);
    }
    free(entries);
    return result;
}

void properties_add(properties_t *p, const char *path, int (*step)(void)) {
    file_info_t info;
    strcpy(p->path, path);
    int result = file_info(path, &info);
    if (result == 0) {
        p->modified = info.modified;
        if (info.is_dir) {
            p->is_dir = 1;
            if (p->items > 1) p->directories++;
            result = count_directory(p, path, step);
        } else {
            p->files++;
            p->bytes += info.size;
        }
    }
    if (result < 0) p->result = result;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static void add_number(char *text, uint32_t number) {
    char digits[11];
    int  n = sizeof(digits) - 1;
    digits[n] = '\0';
    do {
        digits[--n] = (char)('0' + number % 10);
        number /= 10;
    } while (number);
    strcat(text, digits + n);
}

static void add_two(char *text, const char *before, uint32_t number) {
    strcat(text, before);
    if (number < 10) strcat(text, "0");
    add_number(text, number);
}

void add_date(char *text, uint32_t time) {
    add_two(text, "", PACKED_YEAR(time));
    add_two(text, "-", PACKED_MONTH(time));
    add_two(text, "-", PACKED_DAY(time));
    add_two(text, " ", PACKED_HOUR(time));
    add_two(text, ":", PACKED_MINUTE(time));
}

static void add_count(char *text, int number, const char *what) {
    add_number(text, (uint32_t)number);
    strcat(text, what);
    if (number != 1) strcat(text, "s");
}

static void add_size(char *text, uint32_t bytes) {
    add_number(text, bytes);
    strcat(text, bytes == 1 ? " byte" : " bytes");
    if (bytes < 1024) return;
    int in_mb = bytes >= 1024 * 1024;
    uint32_t unit = in_mb ? 1024 * 1024 : 1024;
    strcat(text, " (");
    add_number(text, bytes / unit);
    strcat(text, ".");
    add_number(text, bytes % unit / (unit / 64) * 10 / 64);
    strcat(text, in_mb ? " MB)" : " KB)");
}

static const char *kind_of(const properties_t *p) {
    if (p->is_dir) return "Folder";
    if (is_picture(p->path)) return "Picture";
    return has_ending(p->path, ".wav") ? "Sound" : "File";
}

typedef struct {
    const surface_t *s;
    int              x, y;
} lines_t;

static void show_line(lines_t *l, const char *label, const char *value) {
    draw_text(l->s, l->x + EDGE, l->y, label, FAINT);
    draw_text(l->s, l->x + VALUES, l->y, value, INK);
    l->y += LINE;
}

static int is_root(const properties_t *p)     { return strcmp(p->path, "/") == 0; }
static int has_contents(const properties_t *p) { return p->is_dir || p->items > 1; }
static int has_date(const properties_t *p) {
    return p->items == 1 && p->modified && !is_root(p);
}

int properties_height(const properties_t *p) {
    int one = p->items == 1;
    return 2 * 8 + LINE * (3 + one + (one && !is_root(p)) + has_contents(p) + has_date(p));
}

void properties_text(const surface_t *s, int x, int y, const properties_t *p) {
    int     one = p->items == 1, root = is_root(p);
    char    text[PATH_MAX + 64], folder[PATH_MAX];
    lines_t l = {s, x, y + 8};

    draw_rect(s, rect(x, y, PROPERTIES_WIDTH, properties_height(p)), PAPER);
    if (one) {
        const char *name = path_split(p->path, folder);
        show_line(&l, "Name", root ? "/" : name);
        if (!root) show_line(&l, "Folder", folder);
        show_line(&l, "Kind", kind_of(p));
    } else {
        text[0] = '\0';
        add_count(text, p->items, " item");
        show_line(&l, "Selected", text);
    }
    text[0] = '\0';
    add_size(text, p->bytes);
    show_line(&l, "Size", text);
    if (has_contents(p)) {
        text[0] = '\0';
        add_count(text, p->files, " file");
        strcat(text, ", ");
        add_count(text, p->directories, " folder");
        show_line(&l, "Contains", text);
    }
    if (has_date(p)) {
        text[0] = '\0';
        add_date(text, p->modified);
        show_line(&l, "Modified", text);
    }
    if (p->result < 0) {
        strcpy(text, "Not everything was counted: ");
        strcat(text, error_text(p->result));
        draw_text(s, x + EDGE, l.y, text, 0xB02A2A);
    } else {
        draw_text(s, x + EDGE, l.y, p->counting ? "Counting...   Esc: stop"
                                                      : "Any key or a click closes this.", FAINT);
    }
}

void properties_draw(const surface_t *s, const properties_t *p) {
    int    height = TITLE + properties_height(p);
    rect_t box = rect((s->width - PROPERTIES_WIDTH) / 2, (s->height - height) / 2,
                      PROPERTIES_WIDTH, height);
    properties_text(s, box.x, box.y + TITLE, p);
    draw_rect(s, rect(box.x, box.y, box.width, TITLE), TITLE_BAR);
    draw_border(s, box, TITLE_BAR);
    draw_text(s, box.x + EDGE, box.y + 4, "Properties", 0xFFFFFF);
}
