/* ============================================================================
 * include/window.h — Windows
 *
 * Purpose : The list of windows, from back to front, and the events that wait
 *           to be read by the programs that own them. A window shows either a
 *           terminal or a picture that a program has drawn. Everything here
 *           is called from tasks, never from interrupts.
 * ============================================================================ */

#ifndef WINDOW_H
#define WINDOW_H

#include "draw.h"
#include "syscall.h"
#include "terminal.h"

#define WINDOW_MAX     16
#define TITLE_MAX      40
#define TITLE_HEIGHT   24
#define BORDER         4             /* left, right and below; can be dragged */
#define TASKBAR_HEIGHT 32
#define EVENT_QUEUE    32

typedef struct {
    int         used;
    char        title[TITLE_MAX];
    int         x, y;                /* of the content, below the title bar */
    int         width, height;       /* of the content */
    int         min_width, min_height;   /* 0 = the size is fixed */
    int         minimized;           /* only its button in the taskbar is left */

    terminal_t *terminal;            /* NULL if this is a program's window */
    int         closed;              /* waiting for the terminal's programs */
    uint32_t    restart_at;          /* tick to start a new shell, or 0 */

    int         owner;               /* task, 0 for a terminal */
    surface_t   content;             /* gets a new size a bit after the window */
    int         size_changed;        /* the program has not read this yet */
    int         close_wanted;        /* the program has not read this yet */
    event_t     events[EVENT_QUEUE];
    int         event_first, event_count;
} window_t;

/* The windows on the screen: [0] is at the back, the last one has the keyboard */
extern window_t *window_stack[WINDOW_MAX];
extern int       window_count;

/* All places for a window, used or not */
extern window_t  window_slots[WINDOW_MAX];

/* Put a new window in front. Returns NULL if there are too many. */
window_t *window_new(const char *title, int width, int height);

/* Take it off the screen; its place stays in use if `closed` is set */
void window_remove(window_t *w);

/* Bring to the front, also a minimized one */
void window_raise(window_t *w);
void window_minimize(window_t *w);
void window_move(window_t *w, int x, int y);

/* Change the size of the content, within the limits of the window. The left
 * side stays where it is, or the right side with `keep_right`. */
void window_resize(window_t *w, int width, int height, int keep_right);

/* The front window, or NULL */
window_t *window_front(void);

/* The user has clicked the desktop: no window is active until one is raised, or
 * until window_come_back() makes the topmost one active again */
void window_leave(void);
void window_come_back(void);

/* The window with this point, or NULL */
window_t *window_at(int x, int y);

/* The whole window including title bar and border, and its parts */
rect_t window_frame(const window_t *w);
rect_t window_content(const window_t *w);
rect_t window_close_button(const window_t *w);
rect_t window_minimize_button(const window_t *w);

/* Queue an event for the program that owns the window */
void window_send(window_t *w, int type, int x, int y, int key, int modifiers);

/* --------------------------------------------------------------------------
 * System calls of the running task; see syscall.h
 * -------------------------------------------------------------------------- */
int  window_open(const char *title, int width, int height);
int  window_size(int id, int *width, int *height);      /* error if not its own */
int  window_limits(int id, int min_width, int min_height);
int  window_set_size(int id, int width, int height);
int  window_draw(int id, const uint32_t *pixels, rect_t area);
int  window_close(int id);
int  window_next_event(event_t *event, int timeout_ms);

/* Close all windows of a task that ends */
void window_close_all_of(int task);

#endif /* WINDOW_H */
