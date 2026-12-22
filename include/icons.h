/* ============================================================================
 * include/icons.h — Icons on the Desktop
 *
 * Purpose : Some apps, and everything in the directory /desktop. The icons
 *           stand in the cells of a grid. At first they fill it from the right
 *           side, because windows open on the left. Once the user has moved
 *           one, all places are kept in ICONS_FILE.
 *           Only used by desktop.c. `area` is always the space for the grid.
 * ============================================================================ */

#ifndef ICONS_H
#define ICONS_H

#include "draw.h"
#include "syscall.h"

#define DESKTOP_DIRECTORY "/desktop"
#define ICONS_FILE        "/icons.txt"
#define ICON_COMMAND_MAX  (PATH_MAX + 16)

/* Read the directory again if files have changed, and do what had to wait for
 * the filesystem. Call it often. Returns 1 if the icons have to be drawn again. */
int  icons_update(rect_t area);

void icons_draw(const surface_t *s, rect_t area);

/* The icon at a point, or -1 */
int  icons_at(rect_t area, int x, int y);

/* Select only this one; -1 = none */
void icons_select(int index);

/* Add one to the others, or take it out */
void icons_mark(int index, int on);
int  icons_is_marked(int index);
int  icons_marked_count(void);
int  icons_selected(void);               /* the one that was clicked last, or -1 */

/* The user draws a frame: select what it touches, and what was selected at its
 * start. Returns 1 if that has changed. */
void icons_frame_start(void);
int  icons_frame(rect_t area, rect_t frame);

/* The paths of the selected files with a tab in between; "" for only apps */
const char *icons_marked_paths(void);

const char *icons_name(int index);

/* The path of a file in /desktop, or NULL for an app */
const char *icons_path(int index);

/* The command that opens it, or shows where the file is. "" = a new terminal. */
void icons_command(int index, int show, char *command);

/* --------------------------------------------------------------------------
 * Moving
 * -------------------------------------------------------------------------- */

/* The directory that files go to when they are dropped on this icon, or NULL */
const char *icons_directory(int index);

/* Show that something would go there; -1 = nowhere */
void icons_set_target(int index);

/* Put the selected icon here. If there is another one, they change places. If
 * several are selected, they keep their distances, as far as there is room. */
void icons_put(rect_t area, int x, int y);

/* A file with this path will appear in /desktop; its icon belongs here */
void icons_expect(rect_t area, int x, int y, const char *path);

/* Back to the places they had at first */
void icons_arrange(void);

/* --------------------------------------------------------------------------
 * Renaming: the keys change the name below the selected icon
 * -------------------------------------------------------------------------- */
void icons_rename(void);
int  icons_is_renaming(void);
void icons_rename_key(int key);          /* Enter and Escape end it */
void icons_rename_stop(void);

#endif /* ICONS_H */
