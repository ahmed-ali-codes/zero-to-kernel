/* ============================================================================
 * user/trash.h — Deleting With a Way Back
 *
 * Deleted files and directories are moved to TRASH. The file .places in there
 * says where each of them came from.
 *
 * Paths start with '/'. Functions that return an int return a negative ERR_
 * code on failure.
 * ============================================================================ */

#ifndef TRASH_H
#define TRASH_H

#include "lib.h"

#define TRASH         "/trash"
#define TRASH_PLACES  ".places"

int is_trash(const char *path);                  /* the trash itself */
int is_in_trash(const char *path);               /* something in it */

/* Move to the trash. Fails if the disk is full or the path gets too long. */
int trash_put(const char *path);

/* Where the entry `name` of the trash came from */
int trash_origin(const char *name, char *path);

/* Move it back; missing directories are made again. If there is another file
 * by now, it gets a new name. `path` receives where it is. */
int trash_restore(const char *name, char *path);

/* After deleting something in the trash: forget where it was from */
int trash_tidy(void);

/* Delete everything in the trash for good */
int trash_empty(void);

#endif /* TRASH_H */
