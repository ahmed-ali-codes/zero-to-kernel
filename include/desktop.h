/* ============================================================================
 * include/desktop.h — The Desktop
 *
 * Purpose : Draws the windows, the taskbar and the mouse pointer, and hands
 *           keys and clicks to the right window. It is run by task 0. Without
 *           a graphics mode there is no desktop, and one terminal fills the
 *           screen.
 * ============================================================================ */

#ifndef DESKTOP_H
#define DESKTOP_H

#include "draw.h"
#include "syscall.h"     /* screen_info_t */
#include "terminal.h"

/* Show the desktop with one terminal and handle everything that happens there.
 * Returns if there is no graphics mode or too little memory. */
void desktop_run(void);

/* Is the desktop in charge of the screen? */
int  desktop_is_on(void);

/* Leave the screen to screen.c, because the system is about to halt */
void desktop_stop(void);

/* A part of the screen, or a terminal, has to be drawn again */
void desktop_redraw(rect_t area);
void desktop_terminal_changed(void);

/* Another task ended */
void desktop_task_ended(void);

/* Show a short message above the taskbar for a few seconds */
void desktop_notice(const char *text);

/* Open a terminal window. Its shell first runs `command`, which may be "".
 * Returns 0 or an error. */
int  desktop_open_terminal(const char *command);

/* The size of the screen. Returns 0, or an error without a desktop. */
int  desktop_screen(screen_info_t *info);

/* Copy the screen without the mouse pointer. Returns 0, or an error without a desktop. */
int  desktop_screenshot(uint32_t *pixels);

/* Show these pixels behind the windows; there have to be as many as on the
 * screen. 0 = the colours from the settings. Returns 0 or an error. */
int  desktop_wallpaper(const uint32_t *pixels);

/* A program wants to start dragging files, see drag.h */
void desktop_drag_requested(void);

/* A window is gone: forget about dragging or clicking it */
void desktop_forget(const void *window);

/* --------------------------------------------------------------------------
 * For the keyboard and mouse drivers (called from interrupts)
 * -------------------------------------------------------------------------- */
void desktop_key(char key, int modifiers);

/* Movement to the right and down, wheel towards the user */
/* `buttons` are the ones held down now. They have the bits of a PS/2 packet. */
#define MOUSE_LEFT   1
#define MOUSE_RIGHT  2
void desktop_mouse(int dx, int dy, int wheel, int buttons);

/* The colours or the time zone may be different now */
void desktop_settings_changed(void);

#endif /* DESKTOP_H */
