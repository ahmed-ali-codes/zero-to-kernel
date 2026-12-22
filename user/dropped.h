/* ============================================================================
 * user/dropped.h — Move the files that were dragged with the mouse
 * ============================================================================ */

#ifndef DROPPED_H
#define DROPPED_H

#include "lib.h"

#define PATH_SEPARATOR '\t'     /* nobody can type a tab into a name */

/* Take the first path out of a list and go on to the next one. `path` holds
 * PATH_MAX bytes. Returns 0 at the end. */
int next_path(char **list, char *path);

/* Move what was dropped into a directory, or to the trash if it is that one. Stops
 * at the first problem. `message` gets a sentence for the user, or "" if everything
 * was there already; it needs 2 * PATH_MAX + 80 bytes. Returns how many were moved,
 * or an error. */
int move_dropped(const char *directory, char *message);

#endif /* DROPPED_H */
