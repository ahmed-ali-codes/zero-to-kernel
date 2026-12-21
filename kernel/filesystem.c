/* ============================================================================
 * kernel/filesystem.c — Filesystem Front End
 *
 * Purpose : The fs_* functions everything else uses. Checks arguments,
 *           reports errors and formats listings; the backend chosen at boot
 *           (fat.c or ramfs.c) does the actual storage.
 * ============================================================================ */

#include "../include/filesystem.h"
#include "../include/ata.h"
#include "../include/memory.h"
#include "../include/screen.h"

static const fs_backend_t *backend = &ramfs_backend;

/* --------------------------------------------------------------------------
 * Paths
 * -------------------------------------------------------------------------- */
int fs_resolve(const char *cwd, const char *arg, char *out) {
    size_t len = 0;                 /* `out` holds "" or "/a/b" while building */
    const char *parts[2] = {arg[0] == '/' ? "" : cwd, arg};

    for (int i = 0; i < 2; i++) {
        const char *p = parts[i];
        while (*p) {
            while (*p == '/') p++;
            size_t n = 0;
            while (p[n] && p[n] != '/') n++;
            if (n == 2 && p[0] == '.' && p[1] == '.') {
                while (len > 0 && out[--len] != '/') { }
            } else if (n > 0 && !(n == 1 && p[0] == '.')) {
                if (len + 1 + n >= FS_MAX_FILENAME) return -1;
                out[len++] = '/';
                memcpy(out + len, p, n);
                len += n;
            }
            p += n;
        }
    }
    if (len == 0) out[len++] = '/';
    out[len] = '\0';
    return 0;
}

const char *fs_split(const char *path, char *parent) {
    const char *name = strrchr(path, '/') + 1;
    size_t len = (size_t)(name - path) - 1;
    if (len == 0) len = 1;          /* directly under "/" */
    memcpy(parent, path, len);
    parent[len] = '\0';
    return name;
}

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */
static int stat(const char *path, fs_info_t *info) {
    if (strcmp(path, "/") == 0) {
        memset(info, 0, sizeof(*info));
        info->is_dir = 1;
        return FS_OK;
    }
    return backend->stat(path, info);
}

static void print_error(int code, const char *path) {
    const char *why = "disk error";
    if (code == FS_NOT_FOUND) why = "not found";
    if (code == FS_NO_SPACE)  why = "no space left";
    if (code == FS_BAD_NAME)  why = "name has a character the disk does not allow";
    terminal_printf("Error: '%s': %s.\n", path, why);
}

/* The entries of a directory, sorted by name */
typedef struct {
    fs_info_t *items;
    int count;
    int capacity;
    int out_of_memory;
} listing_t;

static void collect(const fs_info_t *info, void *ctx) {
    listing_t *l = ctx;
    if (l->count == l->capacity) {
        int capacity = l->capacity ? l->capacity * 2 : 16;
        fs_info_t *bigger = kmalloc((size_t)capacity * sizeof(fs_info_t));
        if (!bigger) {
            l->out_of_memory = 1;
            return;
        }
        if (l->count) memcpy(bigger, l->items, (size_t)l->count * sizeof(fs_info_t));
        kfree(l->items);
        l->items    = bigger;
        l->capacity = capacity;
    }
    /* Insertion sort */
    int i = l->count++;
    while (i > 0 && strcmp(l->items[i - 1].name, info->name) > 0) {
        l->items[i] = l->items[i - 1];
        i--;
    }
    l->items[i] = *info;
}

static listing_t read_dir(const char *dir) {
    listing_t l = {0, 0, 0, 0};
    int result = backend->list(dir, collect, &l);
    if (result < 0) print_error(result, dir);
    if (l.out_of_memory) terminal_writestring("Error: list is incomplete, out of memory.\n");
    return l;
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */
const char *fs_init(void) {
    const char *description;
    if (ata_init() < 0) {
        description = "Filesystem in RAM (no disk attached)";
    } else if (fat_mount() < 0) {
        description = "Filesystem in RAM (disk is not FAT16)";
    } else {
        backend     = &fat_backend;
        description = "Filesystem on disk (FAT16)";
    }
    if (!fs_is_dir("/root")) fs_create_dir("/root");
    return description;
}

static int create(const char *name, int is_dir) {
    fs_info_t info;
    char parent[FS_MAX_FILENAME];

    int result = stat(name, &info);
    if (result == FS_OK) {
        terminal_printf("Error: '%s' already exists.\n", name);
        return -1;
    }
    if (result == FS_NOT_FOUND) {
        fs_split(name, parent);
        if (!fs_is_dir(parent)) {
            terminal_printf("Error: no such directory for '%s'.\n", name);
            return -1;
        }
        result = backend->create(name, is_dir);
    }
    if (result < 0) {
        print_error(result, name);
        return -1;
    }
    return 0;
}

int fs_create(const char *name)     { return create(name, 0); }
int fs_create_dir(const char *name) { return create(name, 1); }

int fs_is_dir(const char *name) {
    fs_info_t info;
    return stat(name, &info) == FS_OK && info.is_dir;
}

int fs_size(const char *name) {
    fs_info_t info;
    if (stat(name, &info) != FS_OK || info.is_dir) return -1;
    return info.size;
}

int fs_write(const char *name, const char *data, size_t len) {
    fs_info_t info;
    int result = stat(name, &info);
    if (result == FS_OK && info.is_dir) {
        terminal_printf("Error: '%s' is a directory.\n", name);
        return -1;
    }
    if (result == FS_OK) result = backend->write(name, data, len);
    if (result < 0) {
        print_error(result, name);
        return -1;
    }
    return (int)len;
}

int fs_read(const char *name, uint32_t offset, void *buf, size_t len) {
    if (fs_size(name) < 0) return -1;
    int n = backend->read(name, offset, buf, len);
    return n < 0 ? -1 : n;
}

char *fs_load(const char *name, int *size) {
    int n = fs_size(name);
    if (n < 0) return 0;
    char *buf = kmalloc((size_t)n + 1);
    if (!buf) return 0;
    if (fs_read(name, 0, buf, (size_t)n) != n) {
        kfree(buf);
        return 0;
    }
    buf[n] = '\0';
    if (size) *size = n;
    return buf;
}

void fs_list_dir(const char *dir) {
    listing_t l = read_dir(dir);
    for (int i = 0; i < l.count; i++) {
        if (l.items[i].is_dir) {
            terminal_setcolor(COLOR_LIGHT_BLUE, COLOR_BLACK);
            terminal_printf("  %-24s  <DIR>\n", l.items[i].name);
            terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
        } else {
            terminal_printf("  %-24s  (%d bytes)\n", l.items[i].name, l.items[i].size);
        }
    }
    if (l.count == 0) terminal_writestring("  (no files)\n");
    else terminal_printf("  %d item(s)\n", l.count);
    kfree(l.items);
}

void fs_list_notes(const char *dir) {
    int count = 0;
    listing_t l = read_dir(dir);
    for (int i = 0; i < l.count; i++) {
        if (!l.items[i].is_dir && strncmp(l.items[i].name, "note_", 5) == 0) {
            terminal_printf("  %-24s  (%d bytes)\n", l.items[i].name + 5, l.items[i].size);
            count++;
        }
    }
    if (count == 0) terminal_writestring("  (no notes)\n");
    else terminal_printf("  %d note(s)\n", count);
    kfree(l.items);
}

int fs_delete(const char *name) {
    if (strcmp(name, "/") == 0) return -1;
    int result = backend->remove(name);
    if (result == FS_IO_ERROR) print_error(result, name);
    if (result == FS_NOT_EMPTY) return -2;
    return result < 0 ? -1 : 0;
}

static int count_below(const char *dir) {
    listing_t l = read_dir(dir);
    int total = l.count;
    for (int i = 0; i < l.count; i++) {
        char path[FS_MAX_FILENAME];
        if (l.items[i].is_dir && fs_resolve(dir, l.items[i].name, path) == 0) {
            total += count_below(path);
        }
    }
    kfree(l.items);
    return total;
}

int fs_get_total_files(void) {
    return count_below("/");
}

/* `last` has one flag per level: was that ancestor the last one in its list? */
#define MAX_DEPTH (FS_MAX_FILENAME / 2)

static void print_tree_level(const char *dir, int depth, char *last) {
    listing_t l = read_dir(dir);
    for (int k = 0; k < l.count; k++) {
        for (int d = 0; d < depth; d++) {
            if (last[d]) terminal_writestring("    ");
            else terminal_printf("%c   ", 179);                    /* │ */
        }
        last[depth] = (k == l.count - 1);
        terminal_printf("%c%c%c ", last[depth] ? 192 : 195, 196, 196); /* └── or ├── */

        if (!l.items[k].is_dir) {
            terminal_printf("%s\n", l.items[k].name);
            continue;
        }
        terminal_setcolor(COLOR_LIGHT_BLUE, COLOR_BLACK);
        terminal_printf("%s/\n", l.items[k].name);
        terminal_setcolor(COLOR_WHITE, COLOR_BLACK);

        char path[FS_MAX_FILENAME];
        if (depth + 1 < MAX_DEPTH && fs_resolve(dir, l.items[k].name, path) == 0) {
            print_tree_level(path, depth + 1, last);
        }
    }
    kfree(l.items);
}

void fs_print_tree(const char *dir) {
    char last[MAX_DEPTH];
    terminal_setcolor(COLOR_LIGHT_BLUE, COLOR_BLACK);
    terminal_printf("%s\n", dir);
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    print_tree_level(dir, 0, last);
}

void fs_print_usage(void) {
    uint32_t total_kb, free_kb;
    backend->space(&total_kb, &free_kb);
    terminal_printf("Storage : %s\n", backend->name);
    terminal_printf("Size    : %u KB\n", (unsigned)total_kb);
    terminal_printf("Free    : %u KB\n", (unsigned)free_kb);
    terminal_printf("Items   : %d\n", fs_get_total_files());
}
