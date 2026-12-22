/* ============================================================================
 * user/open_path.h — Open any file with the right program
 * ============================================================================ */

#ifndef OPEN_PATH_H
#define OPEN_PATH_H

#include "lib.h"

/* Programs are started, sounds played, pictures shown, directories opened in
 * Files, and all other files in Notepad. The path has to start with '/'.
 * Returns the id of a program, 0, or an error. */
int open_path(const char *path);

#endif /* OPEN_PATH_H */
