/* ============================================================================
 * user/complete.h — The Tab Key in the Shell
 *
 * Purpose : Finds the commands, programs and files that the word before the
 *           cursor could become.
 * ============================================================================ */

#ifndef COMPLETE_H
#define COMPLETE_H

#include "lib.h"

typedef struct {
    int          start;                  /* the text between here and the cursor... */
    char         text[2 * PATH_MAX];     /* ...becomes this, which is never shorter */
    int          count;                  /* how many names fit */
    file_info_t *names;                  /* they are sorted; free() them */
} completion_t;

/* `directory` is where relative paths start. `commands` are the names of the
 * built-in ones, each with a space after it. Returns 0 or an error. */
int complete(const char *line, int cursor, const char *directory, const char *commands,
             completion_t *result);

#endif /* COMPLETE_H */
