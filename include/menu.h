/* ============================================================================
 * include/menu.h — Right-Click Menus (lib/menu.c)
 *
 * Purpose : A small menu that is drawn on a surface. Shared by the desktop and
 *           the programs. While it is open, its owner passes on mouse and keys.
 * ============================================================================ */

#ifndef MENU_H
#define MENU_H

#include "draw.h"

#define MENU_MAX 12

typedef struct {
    int         open;
    int         count;
    const char *labels[MENU_MAX];        /* must stay valid while it is open */
    int         ids[MENU_MAX];           /* what the caller calls them, from 0 on */
    int         selected;                /* index, or -1 */
    int         x, y, width;
} menu_t;

/* Start a new menu, add its items, then open it at a point inside of `bounds` */
void menu_clear(menu_t *m);
void menu_add(menu_t *m, const char *label, int id);
void menu_open(menu_t *m, int x, int y, rect_t bounds);

rect_t menu_area(const menu_t *m);       /* empty if it is closed */
void   menu_draw(const surface_t *s, const menu_t *m);

/* The mouse moved. Returns 1 if the menu looks different now. */
int menu_move(menu_t *m, int x, int y);

/* A click anywhere closes the menu. Returns the id of the item, or -1. */
int menu_click(menu_t *m, int x, int y);

/* Up, down, Enter and Escape. Returns the id of the chosen item, or -1. */
int menu_key(menu_t *m, int key);

#endif /* MENU_H */
