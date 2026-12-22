/* ============================================================================
 * include/filesystem.h — Filesystem Interface
 *
 * Purpose : File and directory operations. Files live on the FAT16 disk if
 *           one is attached, otherwise in RAM (and are then lost at power
 *           off).
 *
 * All paths are absolute and already cleaned up by path_resolve(). Functions
 * return a negative ERR_ code from syscall.h if they fail.
 *
 * Other tasks run while the disk is busy, so every use of these functions
 * after booting has to be between fs_lock() and fs_unlock().
 * ============================================================================ */

#ifndef FILESYSTEM_H
#define FILESYSTEM_H

#include <stddef.h>
#include <stdint.h>
#include "path.h"
#include "syscall.h"

#define FS_OK  0

/* --------------------------------------------------------------------------
 * Storage backends (ramfs.c and fat.c)
 * -------------------------------------------------------------------------- */
typedef void (*fs_visit_t)(const file_info_t *info, void *ctx);

typedef struct {
    const char *name;
    int  (*stat)(const char *path, file_info_t *info);
    /* The caller has checked that the parent exists and the name is free */
    int  (*create)(const char *path, int is_dir);
    /* Returns the number of bytes read, or an error code */
    int  (*read)(const char *path, uint32_t offset, void *buf, uint32_t len);
    /* Replaces the whole contents; the old contents survive a failure */
    int  (*write)(const char *path, const void *data, uint32_t len);
    /* Adds to the end. `expected` is the size the file will have when all parts
     * are written */
    int  (*append)(const char *path, const void *data, uint32_t len, uint32_t expected);
    int  (*remove)(const char *path);
    /* The caller has checked that the new parent exists, that the name is free
     * (or differs only in upper and lower case) and not inside of `from` */
    int  (*move)(const char *from, const char *to);
    int  (*list)(const char *dir, fs_visit_t visit, void *ctx);
    void (*space)(uint32_t *total_kb, uint32_t *free_kb);
} fs_backend_t;

extern const fs_backend_t ramfs_backend;
extern const fs_backend_t fat_backend;

/* Use the FAT16 filesystem on the disk. Returns 0 on success, -1 if the disk
 * does not hold one. */
int fat_mount(void);

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/* Choose the storage and create /root — call once during kernel startup.
 * Returns a short description for the boot screen. */
const char *fs_init(void);

/* Wait until no other task uses the filesystem. Returns 0, or -1 if the
 * running task was killed while waiting; it then does not have the lock. */
int  fs_lock(void);
void fs_unlock(void);

/* The same without waiting: -1 if another task has it */
int  fs_try_lock(void);

/* Changes whenever something is created, deleted or moved */
uint32_t fs_changes(void);

/* Are files kept on a disk (1) or in RAM (0)? */
int fs_on_disk(void);

int fs_info(const char *path, file_info_t *info);
int fs_is_dir(const char *path);

/* Size in bytes; an error if `path` is not a file */
int fs_size(const char *path);

/* Create an empty file or directory. Returns 0 or an error. */
int fs_create(const char *path, int is_dir);

/* Replace the contents of a file. Returns `len` or an error. */
int fs_write(const char *path, const void *data, size_t len);

/* Add to the end of a file that will get `expected` bytes long. Fails at once if
 * there is no room for that. Returns `len` or an error. */
int fs_append(const char *path, const void *data, size_t len, uint32_t expected);

/* Read up to `len` bytes starting at `offset`. Returns the number of bytes
 * read or an error. */
int fs_read(const char *path, uint32_t offset, void *buf, size_t len);

/* Read a whole file into new memory; release it with kfree(). Returns the
 * size or an error. */
int fs_load(const char *path, void **data);

/* Delete a file or empty directory. Returns 0 or an error. */
int fs_delete(const char *path);

/* Move or rename a file or directory; never replaces another one. /bin,
 * /root and /desktop stay where they are. Returns 0 or an error. */
int fs_move(const char *from, const char *to);

/* Store up to `max` entries of a directory, in no particular order: the first `size`
 * bytes of the file_info_t of each. Returns how many there are, which may be more, or an error. */
int fs_list(const char *dir, void *entries, uint32_t size, int max);

/* What the files are stored on, and how much room there is */
const char *fs_storage(uint32_t *total_kb, uint32_t *free_kb);

#endif /* FILESYSTEM_H */
