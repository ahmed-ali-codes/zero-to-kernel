/* ============================================================================
 * include/undo.h — What Can Be Undone
 *
 * Purpose : Keeps the last changes to files that were made on the desktop or in
 *           Files, so that any of them can take back what another one did.
 *           user/history.c writes and reads them; the kernel only stores the text.
 *           Nothing is kept after a restart.
 *
 * A change is one line that describes it, then a line for each step:
 *     M<old path>\t<new path>      moved or renamed
 *     C<path>                      something new: a copy or a folder
 * ============================================================================ */

#ifndef UNDO_H
#define UNDO_H

#include <stdint.h>

#define UNDO_MAX  20                     /* older changes are forgotten */

/* Returns 0 or an error */
int undo_push(const char *text, uint32_t length);

/* Copy the last change and forget it. If `size` is too small, do neither. Returns
 * its length, or ERR_NOT_FOUND. */
int undo_pop(char *buffer, uint32_t size);

int undo_count(void);

#endif /* UNDO_H */
