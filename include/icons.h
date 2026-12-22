/* ============================================================================
 * include/icons.h — Icons on the Desktop
 *
 * Purpose : Some apps, and everything in the directory /desktop. The icons
 *           stand in columns that start on the right side, because windows
 *           open on the left. Only used by desktop.c.
 * ============================================================================ */

#ifndef ICONS_H
#define ICONS_H

#include "draw.h"
#include "syscall.h"

#define DESKTOP_DIRECTORY "/desktop"
#define ICON_COMMAND_MAX  (PATH_MAX + 16)

/* Read the directory again if files have changed. Call it often. Returns 1 if
 * the icons have to be drawn again. */
int  icons_update(void);

/* Draw them in an area that ends above the taskbar */
void icons_draw(const surface_t *s, rect_t area);

/* The icon at a point, or -1 */
int  icons_at(rect_t area, int x, int y);

/* Only one icon can be selected; -1 = none */
void icons_select(int index);
int  icons_selected(void);

/* Is this a file in /desktop, not an app? */
int  icons_is_file(int index);

/* The command that opens it, or shows where the file is. "" = a new terminal. */
void icons_command(int index, int show, char *command);

#endif /* ICONS_H */
