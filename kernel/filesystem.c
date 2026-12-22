/* ============================================================================
 * kernel/filesystem.c — Filesystem Front End
 *
 * Purpose : The fs_* functions everything else uses. Checks the arguments;
 *           the backend chosen at boot (fat.c or ramfs.c) does the actual
 *           storage.
 * ============================================================================ */

#include "../include/filesystem.h"
#include "../include/ata.h"
#include "../include/icons.h"
#include "../include/memory.h"
#include "../include/task.h"

static const fs_backend_t *backend = &ramfs_backend;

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
    if (!fs_is_dir("/root")) fs_create("/root", 1);
    if (!fs_is_dir(DESKTOP_DIRECTORY)) fs_create(DESKTOP_DIRECTORY, 1);
    return description;
}

static int      locked = 0;
static uint32_t changes = 0;

uint32_t fs_changes(void) { return changes; }

int fs_lock(void) {
    while (locked) {
        if (task_is_killed()) return -1;
        task_wait(&locked);
    }
    locked = 1;
    return 0;
}

int fs_try_lock(void) {
    if (locked) return -1;
    locked = 1;
    return 0;
}

void fs_unlock(void) {
    locked = 0;
    task_wake(&locked);
}

int fs_on_disk(void) { return backend == &fat_backend; }

int fs_info(const char *path, file_info_t *info) {
    if (strcmp(path, "/") == 0) {
        memset(info, 0, sizeof(*info));
        info->is_dir = 1;
        return FS_OK;
    }
    return backend->stat(path, info);
}

int fs_is_dir(const char *path) {
    file_info_t info;
    return fs_info(path, &info) == FS_OK && info.is_dir;
}

int fs_size(const char *path) {
    file_info_t info;
    int result = fs_info(path, &info);
    if (result < 0) return result;
    return info.is_dir ? ERR_IS_DIRECTORY : info.size;
}

int fs_create(const char *path, int is_dir) {
    file_info_t info;
    char parent[PATH_MAX];

    int result = fs_info(path, &info);
    if (result == FS_OK) return ERR_EXISTS;
    if (result != ERR_NOT_FOUND) return result;
    path_split(path, parent);
    if (!fs_is_dir(parent)) return ERR_NO_DIRECTORY;
    changes++;
    return backend->create(path, is_dir);
}

int fs_write(const char *path, const void *data, size_t len) {
    int result = fs_size(path);
    if (result >= 0) result = backend->write(path, data, len);
    return result < 0 ? result : (int)len;
}

int fs_append(const char *path, const void *data, size_t len, uint32_t expected) {
    int size = fs_size(path);
    if (size < 0) return size;
    if (len > 0x7FFFFFFFu - (uint32_t)size) return ERR_NO_SPACE;
    if (expected < (uint32_t)size + len) expected = (uint32_t)size + len;
    int result = len ? backend->append(path, data, len, expected) : FS_OK;
    return result < 0 ? result : (int)len;
}

int fs_read(const char *path, uint32_t offset, void *buf, size_t len) {
    int result = fs_size(path);
    return result < 0 ? result : backend->read(path, offset, buf, len);
}

int fs_load(const char *path, void **data) {
    int size = fs_size(path);
    if (size < 0) return size;
    *data = kmalloc((size_t)size + 1);         /* + 1: files can be empty */
    if (!*data) return ERR_NO_MEMORY;
    int n = fs_read(path, 0, *data, (size_t)size);
    if (n != size) {
        kfree(*data);
        return n < 0 ? n : ERR_IO;
    }
    return size;
}

int fs_delete(const char *path) {
    if (strcmp(path, "/") == 0) return ERR_FAILED;
    changes++;
    return backend->remove(path);
}

static char fold(char c, int ignore_case) {
    return ignore_case && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* Does `path` start with all of `start`? The disk ignores upper and lower case. */
static int starts_with(const char *path, const char *start) {
    int ignore_case = fs_on_disk();
    while (*start && fold(*path, ignore_case) == fold(*start, ignore_case)) {
        path++;
        start++;
    }
    return !*start;
}

static int same_path(const char *a, const char *b) {
    return strlen(a) == strlen(b) && starts_with(a, b);
}

int fs_move(const char *from, const char *to) {
    file_info_t info;
    char parent[PATH_MAX];

    if (strcmp(from, "/") == 0) return ERR_FAILED;
    if (same_path(from, "/bin") || same_path(from, "/root") ||
        same_path(from, DESKTOP_DIRECTORY)) return ERR_FAILED;
    int result = fs_info(from, &info);
    if (result < 0) return result;
    if (strcmp(from, to) == 0) return FS_OK;
    if (info.is_dir && starts_with(to, from) && to[strlen(from)] == '/') return ERR_INTO_ITSELF;
    if (!same_path(from, to)) {
        result = fs_info(to, &info);
        if (result == FS_OK) return ERR_EXISTS;
        if (result != ERR_NOT_FOUND) return result;
    }
    path_split(to, parent);
    if (!fs_is_dir(parent)) return ERR_NO_DIRECTORY;
    changes++;
    return backend->move(from, to);
}

typedef struct {
    char *entries;
    uint32_t size;                       /* of one */
    int count, max;
} listing_t;

static void store_entry(const file_info_t *info, void *ctx) {
    listing_t *l = ctx;
    if (l->count < l->max) memcpy(l->entries + (uint32_t)l->count * l->size, info, l->size);
    l->count++;
}

int fs_list(const char *dir, void *entries, uint32_t size, int max) {
    listing_t l = {entries, size, 0, max};
    file_info_t info;
    int result = fs_info(dir, &info);
    if (result < 0) return result;
    if (!info.is_dir) return ERR_NO_DIRECTORY;
    result = backend->list(dir, store_entry, &l);
    return result < 0 ? result : l.count;
}

const char *fs_storage(uint32_t *total_kb, uint32_t *free_kb) {
    backend->space(total_kb, free_kb);
    return backend->name;
}
