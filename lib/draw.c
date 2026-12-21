/* ============================================================================
 * lib/draw.c — Drawing Into Memory
 * ============================================================================ */

#include "../include/draw.h"
#include "../include/string.h"

const uint32_t draw_text_colors[16] = {
    0x101418, 0x3465C4, 0x3BA13B, 0x2AA1B3, 0xC43C3C, 0xA355B5, 0xB5762A, 0xC6CBD1,
    0x6B7480, 0x6EA8FE, 0x7FE07F, 0x6FDDEB, 0xFF7B72, 0xE59BF0, 0xF9E27D, 0xFFFFFF,
};

/* --------------------------------------------------------------------------
 * Rectangles
 * -------------------------------------------------------------------------- */
static int smaller(int a, int b) { return a < b ? a : b; }
static int larger(int a, int b)  { return a > b ? a : b; }

rect_t rect(int x, int y, int width, int height) {
    rect_t r = {x, y, width, height};
    return r;
}

int rect_is_empty(rect_t r) { return r.width <= 0 || r.height <= 0; }

int rect_has(rect_t r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

int rect_covers(rect_t outer, rect_t inner) {
    return inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width &&
           inner.y + inner.height <= outer.y + outer.height;
}

rect_t rect_overlap(rect_t a, rect_t b) {
    int x = larger(a.x, b.x), y = larger(a.y, b.y);
    int width  = smaller(a.x + a.width, b.x + b.width) - x;
    int height = smaller(a.y + a.height, b.y + b.height) - y;
    if (width <= 0 || height <= 0) return rect(x, y, 0, 0);
    return rect(x, y, width, height);
}

rect_t rect_around(rect_t a, rect_t b) {
    if (rect_is_empty(a)) return b;
    if (rect_is_empty(b)) return a;
    int x = smaller(a.x, b.x), y = smaller(a.y, b.y);
    return rect(x, y, larger(a.x + a.width, b.x + b.width) - x,
                larger(a.y + a.height, b.y + b.height) - y);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
surface_t surface(uint32_t *pixels, int width, int height) {
    surface_t s = {pixels, width, height, {0, 0, width, height}};
    return s;
}

static uint32_t *at(const surface_t *s, int x, int y) {
    return s->pixels + y * s->width + x;
}

static void set_pixel(const surface_t *s, int x, int y, uint32_t color) {
    if (rect_has(s->clip, x, y)) *at(s, x, y) = color;
}

void draw_rect(const surface_t *s, rect_t r, uint32_t color) {
    r = rect_overlap(r, s->clip);
    for (int y = 0; y < r.height; y++) {
        uint32_t *p = at(s, r.x, r.y + y);
        for (int x = 0; x < r.width; x++) p[x] = color;
    }
}

void draw_border(const surface_t *s, rect_t r, uint32_t color) {
    draw_rect(s, rect(r.x, r.y, r.width, 1), color);
    draw_rect(s, rect(r.x, r.y + r.height - 1, r.width, 1), color);
    draw_rect(s, rect(r.x, r.y, 1, r.height), color);
    draw_rect(s, rect(r.x + r.width - 1, r.y, 1, r.height), color);
}

void draw_line(const surface_t *s, int x1, int y1, int x2, int y2, uint32_t color) {
    int dx = x2 > x1 ? x2 - x1 : x1 - x2, step_x = x2 > x1 ? 1 : -1;
    int dy = y2 > y1 ? y2 - y1 : y1 - y2, step_y = y2 > y1 ? 1 : -1;
    int error = dx - dy;
    for (;;) {
        set_pixel(s, x1, y1, color);
        if (x1 == x2 && y1 == y2) return;
        int twice = 2 * error;
        if (twice > -dy) { error -= dy; x1 += step_x; }
        if (twice < dx)  { error += dx; y1 += step_y; }
    }
}

void draw_text(const surface_t *s, int x, int y, const char *text, uint32_t color) {
    for (; *text; text++, x += FONT_WIDTH) {
        if (rect_is_empty(rect_overlap(rect(x, y, FONT_WIDTH, FONT_HEIGHT), s->clip))) continue;
        const uint8_t *glyph = font_glyph(*text);
        for (int row = 0; row < FONT_HEIGHT; row++) {
            for (int bit = 0; bit < FONT_WIDTH; bit++) {
                if (glyph[row] & (0x80 >> bit)) set_pixel(s, x + bit, y + row, color);
            }
        }
    }
}

void draw_cell(const surface_t *s, int x, int y, char c, uint32_t color,
               uint32_t background) {
    rect_t whole = rect(x, y, FONT_WIDTH, FONT_HEIGHT);
    rect_t r = rect_overlap(whole, s->clip);
    const uint8_t *glyph = font_glyph(c);
    for (int row = 0; row < r.height; row++) {
        uint32_t *p = at(s, r.x, r.y + row);
        unsigned bits = (unsigned)glyph[r.y - y + row] << (r.x - x);
        for (int i = 0; i < r.width; i++, bits <<= 1) p[i] = (bits & 0x80) ? color : background;
    }
}

void draw_surface(const surface_t *s, int x, int y, const surface_t *from) {
    rect_t r = rect_overlap(rect(x, y, from->width, from->height), s->clip);
    for (int row = 0; row < r.height; row++) {
        memcpy(at(s, r.x, r.y + row), at(from, r.x - x, r.y - y + row),
               (uint32_t)r.width * sizeof(uint32_t));
    }
}
