/* ============================================================================
 * include/filesystem.h — Filesystem Interface
 *
 * Purpose : File and directory operations used by the shell, the editor and
 *           user programs. Files live on the FAT16 disk if one is attached,
 *           otherwise in RAM (and are then lost at power off).
 *
 * All paths are absolute and already cleaned up by fs_resolve().
 * ============================================================================ */

#ifndef FILESYSTEM_H
#define FILESYSTEM_H

#include <stddef.h>
#include <stdint.h>

#define FS_MAX_FILENAME   64   /* whole path, including the final '\0' */

/* --------------------------------------------------------------------------
 * Storage backends (ramfs.c and fat.c)
 * -------------------------------------------------------------------------- */
typedef struct {
    char name[FS_MAX_FILENAME];   /* without the directory part */
    int  size;
    int  is_dir;
} fs_info_t;

/* Result codes of the backends */
#define FS_OK          0
#define FS_NOT_FOUND  -1
#define FS_NOT_EMPTY  -2
#define FS_NO_SPACE   -3
#define FS_IO_ERROR   -4
#define FS_BAD_NAME   -5

typedef void (*fs_visit_t)(const fs_info_t *info, void *ctx);

typedef struct {
    const char *name;
    int  (*stat)(const char *path, fs_info_t *info);
    /* The caller has checked that the parent exists and the name is free */
    int  (*create)(const char *path, int is_dir);
    /* Returns the number of bytes read, or an error code */
    int  (*read)(const char *path, uint32_t offset, void *buf, uint32_t len);
    /* Replaces the whole contents; the old contents survive a failure */
    int  (*write)(const char *path, const void *data, uint32_t len);
    int  (*remove)(const char *path);
    int  (*list)(const char *dir, fs_visit_t visit, void *ctx);
    void (*space)(uint32_t *total_kb, uint32_t *free_kb);
} fs_backend_t;

extern const fs_backend_t ramfs_backend;
extern const fs_backend_t fat_backend;

/* Use the FAT16 filesystem on the disk. Returns 0 on success, -1 if the disk
 * does not hold one. */
int fat_mount(void);

/* Copy the directory part of `path` to `parent`; returns the name part. */
const char *fs_split(const char *path, char *parent);

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/* Choose the storage and create /root — call once during kernel startup.
 * Returns a short description for the boot screen. */
const char *fs_init(void);

/* Turn `arg` into a clean absolute path, relative to `cwd`. Handles ".",
 * ".." and repeated slashes. `out` holds FS_MAX_FILENAME bytes.
 * Returns 0 on success, -1 if the path is too long. */
int fs_resolve(const char *cwd, const char *arg, char *out);

/* Create a new empty file. Returns 0 on success, -1 on error. */
int fs_create(const char *name);

/* Create a new directory. Returns 0 on success, -1 on error. */
int fs_create_dir(const char *name);

/* Check if a given path is a directory. Returns 1 if true, 0 if false. */
int fs_is_dir(const char *name);

/* Size of a file in bytes, or -1 if there is no such file. */
int fs_size(const char *name);

/* Write data to a file, replacing its contents.
 * Returns number of bytes written, or -1 on error. */
int fs_write(const char *name, const char *data, size_t len);

/* Read up to `len` bytes starting at `offset`.
 * Returns number of bytes read, or -1 on error. */
int fs_read(const char *name, uint32_t offset, void *buf, size_t len);

/* Read a whole file into new memory and add a final '\0'. Release it with
 * kfree(). Returns NULL if the file is missing or does not fit in memory. */
char *fs_load(const char *name, int *size);

/* List all files directly under the specified directory to the terminal */
void fs_list_dir(const char *dir);

/* List only note files (starting with note_) in the specified directory */
void fs_list_notes(const char *dir);

/* Get the total number of files and directories currently stored */
int fs_get_total_files(void);

/* Delete a file or empty directory. Returns 0 on success, -1 if not found,
 * -2 if it is a directory that still has entries. */
int fs_delete(const char *name);

/* Print a hierarchical directory tree starting from the given directory */
void fs_print_tree(const char *dir);

/* Print where files are stored and how much space is left */
void fs_print_usage(void);

#endif /* FILESYSTEM_H */
