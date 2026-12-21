/* ============================================================================
 * user/window.h — Windows for MiniOS programs
 *
 * Draw on w.surface with the functions in include/draw.h, then call
 * window_show(). Wait for keys and clicks with next_event():
 *
 *     window_t w;
 *     event_t  e;
 *     if (window_open(&w, "Hello", 200, 100) < 0) return 1;
 *     draw_text(&w.surface, 20, 40, "Hello!", 0xFFFFFF);
 *     window_show(&w);
 *     while (next_event(&e, -1) > 0 && e.type != EVENT_CLOSE) { }
 * ============================================================================ */

#ifndef WINDOW_H
#define WINDOW_H

#include "lib.h"
#include "../include/draw.h"

typedef struct {
    int       id;
    surface_t surface;
} window_t;

/* Open a black window; the size does not include the title bar. Returns 0 or
 * an error, e.g. because MiniOS runs in text mode. */
int  window_open(window_t *w, const char *title, int width, int height);
void window_close(window_t *w);

/* Let the user change the size, but not below this. From then on, call
 * window_resized() for every EVENT_RESIZE and draw everything again. */
void window_resizable(window_t *w, int min_width, int min_height);
void window_resized(window_t *w, const event_t *event);

/* Show what has been drawn, everywhere or in one place */
void window_show(window_t *w);
void window_show_part(window_t *w, rect_t part);

/* Wait for something to happen in one of our windows. Returns 1 if it did, 0
 * after `timeout_ms` milliseconds (-1 waits forever), or an error if there is
 * no window. */
int  next_event(event_t *event, int timeout_ms);

/* Open a terminal window that runs a command */
int  open_terminal(const char *command);

/* Draw text in the middle of a rectangle */
void draw_centered(const surface_t *s, rect_t r, const char *text, uint32_t color);

/* Draw a button, a bit lighter if `on` */
void draw_button(const surface_t *s, rect_t r, const char *label, int on);

#endif /* WINDOW_H */
