/* ============================================================================
 * user/history.h — Undo and Redo for Changes to Files
 *
 * The changes are kept in the kernel (include/undo.h), so all windows and the
 * desktop share them. Between history_start() and history_finish(), trash_put(),
 * trash_restore() and the functions in dropped.h add their steps themselves.
 * ============================================================================ */

#ifndef HISTORY_H
#define HISTORY_H

#include "lib.h"

void history_start(void);
void history_moved(const char *from, const char *to);     /* or renamed */
void history_made(const char *path);                      /* a copy or a new folder */

/* `label` says what was done, e.g. "a.txt: moved to /root". Does nothing if
 * there were no steps. */
void history_finish(const char *label);

/* Undo the last change, or redo what was undone last. New things go to the trash;
 * redo gets them from there. `message` gets a sentence for the user and holds HISTORY_MESSAGE bytes. Returns 0 or an error. */
#define HISTORY_MESSAGE  (2 * PATH_MAX + 96)
int  history_undo(char *message);
int  history_redo(char *message);

/* All that the programs undo and redo do */
int  history_program(int argc, char **argv, int redo);

#endif /* HISTORY_H */
