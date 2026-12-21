/* ============================================================================
 * include/path.h — File Paths (lib/path.c)
 * ============================================================================ */

#ifndef PATH_H
#define PATH_H

#define PATH_MAX  64    /* whole path, including the final '\0' */

/* Turn `arg` into a clean absolute path, relative to `cwd`. Handles ".",
 * ".." and repeated slashes. `out` holds PATH_MAX bytes.
 * Returns 0 on success, -1 if the path is too long. */
int path_resolve(const char *cwd, const char *arg, char *out);

/* Copy the directory part of `path` to `parent`; returns the name part. */
const char *path_split(const char *path, char *parent);

#endif /* PATH_H */
