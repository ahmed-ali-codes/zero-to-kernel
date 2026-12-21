/* ============================================================================
 * include/draw.h — Drawing Into Memory
 *
 * Purpose : Rectangles, text and lines on a "surface": a block of pixels
 *           somewhere in memory. Shared by the kernel and the programs; the
 *           result still has to be shown on the screen.
 *
 * Colours are 0xRRGGBB. Everything outside the surface's clip rectangle is
 * left alone, so coordinates need no checks.
 * ============================================================================ */

#ifndef DRAW_H
#define DRAW_H

#include <stdint.h>
#include "font.h"

typedef struct {
    int x, y, width, height;
} rect_t;

typedef struct {
    uint32_t *pixels;            /* row by row */
    int       width, height;
    rect_t    clip;              /* always inside the surface */
} surface_t;

/* --------------------------------------------------------------------------
 * Rectangles
 * -------------------------------------------------------------------------- */
rect_t rect(int x, int y, int width, int height);
int    rect_is_empty(rect_t r);
int    rect_has(rect_t r, int x, int y);
int    rect_covers(rect_t outer, rect_t inner);
rect_t rect_overlap(rect_t a, rect_t b);          /* empty if there is none */
rect_t rect_around(rect_t a, rect_t b);           /* the smallest with both */

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

/* A surface for `width` x `height` pixels; the clip is all of it */
surface_t surface(uint32_t *pixels, int width, int height);

void draw_rect(const surface_t *s, rect_t r, uint32_t color);
void draw_border(const surface_t *s, rect_t r, uint32_t color);   /* 1 pixel */
void draw_line(const surface_t *s, int x1, int y1, int x2, int y2, uint32_t color);

/* Text; the background shows through. Every character is FONT_WIDTH wide. */
void draw_text(const surface_t *s, int x, int y, const char *text, uint32_t color);

/* One character with its background */
void draw_cell(const surface_t *s, int x, int y, char c, uint32_t color,
               uint32_t background);

/* Copy all of `from` to (x, y) */
void draw_surface(const surface_t *s, int x, int y, const surface_t *from);

/* The 16 text colours, see colors.h */
extern const uint32_t draw_text_colors[16];

#endif /* DRAW_H */
