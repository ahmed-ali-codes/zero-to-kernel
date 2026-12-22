/* ============================================================================
 * user/dropped.h — Move or copy a list of files into a directory
 *
 * For files that were dragged with the mouse or are in the clipboard. If a name
 * is taken, the user has to decide, so the caller has to ask:
 *
 *     result = transfer_start(&t, paths, directory, how);
 *     while (transfer_run(&t)) transfer_answer(&t, <key the user pressed>);
 *     show t.message, then transfer_end(&t)
 *
 * Before transfer_run(), t.progress can be set. It is called again and again while
 * files are copied. If it does not return 0, copying stops.
 * ============================================================================ */

#ifndef DROPPED_H
#define DROPPED_H

#include "lib.h"

#define PATH_SEPARATOR '\t'     /* nobody can type a tab into a name */

/* Take the first path out of a list and go on to the next one. `path` holds
 * PATH_MAX bytes. Returns 0 at the end. */
int next_path(char **list, char *path);

typedef enum {
    MOVE,
    COPY_ASK,                   /* ask if a name is taken, except in the same directory */
    COPY_NUMBERED,              /* then the new one is called "name 2" */
} transfer_how_t;

typedef struct {
    char  directory[PATH_MAX];
    int   how;
    char *paths, *rest;         /* the list, and what is left of it */
    char *names;                /* the new names; each ends with '\0' */
    int   names_size;
    char  path[PATH_MAX];       /* the current file */
    int   again;                /* its turn is not over */
    int   replace, replace_all; /* what the user has answered */
    int   found, done, replaced, from_trash;
    int (*progress)(void);      /* or NULL */
    uint32_t total_kb, copied_kb;
    int   result;               /* 0, or the error that ended it */
    char  message[2 * PATH_MAX + 80];
} transfer_t;

/* `paths` has to come from malloc(); it belongs to `t` from now on. If
 * `directory` is the trash, everything is moved there. Returns 0 or an error. */
int  transfer_start(transfer_t *t, char *paths, const char *directory, transfer_how_t how);

/* Go on. Returns 1 if there already is something with the name of `t->path`, or 0
 * at the end or after a problem. Then `message` has a sentence for the user, or ""
 * if there was nothing to do. */
int  transfer_run(transfer_t *t);

/* 'y' replaces it, 'a' also all others, 'n' leaves this one out, anything else
 * stops here. What gets replaced goes to the trash. */
void transfer_answer(transfer_t *t, int key);

/* Is this the name of something that has been moved or copied? */
int  transfer_has(const transfer_t *t, const char *name);

/* How much is copied, 0-100 */
int  transfer_percent(const transfer_t *t);

void transfer_end(transfer_t *t);

#endif /* DROPPED_H */
