/* ============================================================================
 * include/screen.h — Showing Terminals on the Screen
 * ============================================================================ */

#ifndef SCREEN_H
#define SCREEN_H

#include "terminal.h"

/* Clear the screen — before anything is printed */
void screen_init(void);

/* Draw what changed in a terminal, if it is one that is visible */
void screen_update(terminal_t *t);

/* Show the boot terminal on the whole screen from now on */
void screen_emergency(void);

#endif /* SCREEN_H */
