/* ============================================================================
 * kernel/ramfs.c — In-Memory Filesystem Backend
 *
 * Purpose : Keeps files on the heap. Used when no disk is attached, so
 *           everything is lost at power off. Files may be as large as the
 *           free RAM allows.
 * ============================================================================ */

#include "../include/filesystem.h"
#include "../include/memory.h"
#include "../include/rtc.h"
#include "../include/pmm.h"

typedef struct node {
    char         path[PATH_MAX];
    char        *data;
    uint32_t     size;
    uint32_t     room;             /* bytes that `data` has */
    int          is_dir;
    uint32_t     modified;         /* as in file_info_t */
    struct node *next;
} node_t;

static node_t *nodes = 0;

static node_t *find(const char *path) {
    for (node_t *n = nodes; n; n = n->next) {
        if (strcmp(n->path, path) == 0) return n;
    }
    return 0;
}

/* Name of `n` inside `dir`, or NULL if it is not directly in there */
static const char *child_name(const node_t *n, const char *dir) {
    size_t len = strcmp(dir, "/") == 0 ? 0 : strlen(dir);
    if (strncmp(n->path, dir, len) != 0 || n->path[len] != '/') return 0;
    const char *name = n->path + len + 1;
    return strchr(name, '/') ? 0 : name;
}

static void fill_info(const node_t *n, file_info_t *info) {
    strcpy(info->name, strrchr(n->path, '/') + 1);
    info->size   = (int)n->size;
    info->is_dir = n->is_dir;
    info->modified = n->modified;
}

static int ram_stat(const char *path, file_info_t *info) {
    node_t *n = find(path);
    if (!n) return ERR_NOT_FOUND;
    fill_info(n, info);
    return FS_OK;
}

static int ram_create(const char *path, int is_dir) {
    node_t *n = kmalloc(sizeof(*n));
    if (!n) return ERR_NO_SPACE;
    memset(n, 0, sizeof(*n));
    strcpy(n->path, path);
    n->is_dir = is_dir;
    n->modified = rtc_packed();
    n->next   = nodes;
    nodes     = n;
    return FS_OK;
}

static int ram_read(const char *path, uint32_t offset, void *buf, uint32_t len) {
    node_t *n = find(path);
    if (!n) return ERR_NOT_FOUND;
    if (offset >= n->size) return 0;
    if (len > n->size - offset) len = n->size - offset;
    memcpy(buf, n->data + offset, len);
    return (int)len;
}

static int ram_write(const char *path, const void *data, uint32_t len) {
    node_t *n = find(path);
    if (!n) return ERR_NOT_FOUND;
    char *copy = 0;
    if (len > 0) {
        copy = kmalloc(len);
        if (!copy) return ERR_NO_SPACE;
        memcpy(copy, data, len);
    }
    kfree(n->data);
    n->data = copy;
    n->size = n->room = len;
    n->modified = rtc_packed();
    return FS_OK;
}

static int ram_append(const char *path, const void *data, uint32_t len, uint32_t expected) {
    node_t *n = find(path);
    if (!n) return ERR_NOT_FOUND;
    if (n->room - n->size < len) {
        char *bigger = kmalloc(expected);
        if (!bigger) return ERR_NO_SPACE;
        memcpy(bigger, n->data, n->size);
        kfree(n->data);
        n->data = bigger;
        n->room = expected;
    }
    memcpy(n->data + n->size, data, len);
    n->size += len;
    n->modified = rtc_packed();
    return FS_OK;
}

static int ram_remove(const char *path) {
    node_t *n = find(path);
    if (!n) return ERR_NOT_FOUND;
    if (n->is_dir) {
        for (node_t *c = nodes; c; c = c->next) {
            if (child_name(c, path)) return ERR_NOT_EMPTY;
        }
    }
    node_t **link = &nodes;
    while (*link != n) link = &(*link)->next;
    *link = n->next;
    kfree(n->data);
    kfree(n);
    return FS_OK;
}

/* The rest of the path of `n` if it is `dir` or anywhere inside of it, or NULL */
static const char *path_below(const node_t *n, const char *dir) {
    size_t len = strlen(dir);
    if (strncmp(n->path, dir, len) != 0) return 0;
    return n->path[len] == '\0' || n->path[len] == '/' ? n->path + len : 0;
}

static int ram_move(const char *from, const char *to) {
    for (node_t *n = nodes; n; n = n->next) {
        const char *rest = path_below(n, from);
        if (rest && strlen(to) + strlen(rest) >= PATH_MAX) return ERR_PATH_TOO_LONG;
    }
    for (node_t *n = nodes; n; n = n->next) {
        const char *rest = path_below(n, from);
        char path[PATH_MAX];
        if (!rest) continue;
        strcpy(path, to);
        strcat(path, rest);
        strcpy(n->path, path);
    }
    return FS_OK;
}

static int ram_list(const char *dir, fs_visit_t visit, void *ctx) {
    for (node_t *n = nodes; n; n = n->next) {
        if (child_name(n, dir)) {
            file_info_t info;
            fill_info(n, &info);
            visit(&info, ctx);
        }
    }
    return FS_OK;
}

static void ram_space(uint32_t *total_kb, uint32_t *free_kb) {
    *total_kb = pmm_ram_kb();
    *free_kb  = pmm_free_kb();
}

const fs_backend_t ramfs_backend = {
    "RAM (lost at power off)",
    ram_stat, ram_create, ram_read, ram_write, ram_append, ram_remove, ram_move,
    ram_list, ram_space
};
