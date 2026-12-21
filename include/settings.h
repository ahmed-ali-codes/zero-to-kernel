/* ============================================================================
 * include/settings.h — What The User Has Chosen
 *
 * Purpose : Volume, time zone and colours. They are read from a text file at
 *           boot and can be changed by programs. The kernel's modules look up
 *           what they need in `settings`.
 * ============================================================================ */

#ifndef SETTINGS_H
#define SETTINGS_H

#include "syscall.h"     /* settings_t */

extern settings_t settings;

/* Read the file. Whatever is missing or makes no sense keeps its default. */
void settings_load(void);

/* Use these from now on, and write them to the file if `save`. Returns 0 or an
 * error; if only saving failed, they are used all the same. */
int  settings_change(const settings_t *wanted, int save);

#endif /* SETTINGS_H */
