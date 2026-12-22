/* ============================================================================
 * include/drag.h — Files That Are Dragged With the Mouse
 *
 * Purpose : The paths, separated by tabs, and a short text to show next to the
 *           pointer. They stay until something else is dragged, so whoever
 *           gets them can read them after the mouse button was released.
 * ============================================================================ */

#ifndef DRAG_H
#define DRAG_H

#include <stdint.h>

#define DRAG_LABEL_MAX 80

/* A program wants to start dragging. The desktop decides in its main loop. */
int drag_request(const char *paths, uint32_t length, const char *label);

/* Accept the last request. Returns the task that made it, or 0 for none. */
int drag_accept(void);

/* The same without asking, for the desktop itself. `paths` may be "". */
int drag_set(const char *paths, const char *label);

const char *drag_label(void);
const char *drag_paths(void);            /* only for the desktop */

/* Copy up to `size` bytes of the paths; returns how many there are */
int drag_read(char *buffer, uint32_t size);

#endif /* DRAG_H */
