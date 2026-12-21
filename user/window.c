/* user/window.c — Windows for MiniOS programs */

#include "window.h"

static int call(int number, const void *a, const void *b, const void *c) {
    int result;
    __asm__ volatile ("int $0x80" : "=a"(result)
                      : "a"(number), "b"(a), "c"(b), "d"(c) : "memory");
    return result;
}

int window_open(window_t *w, const char *title, int width, int height) {
    w->id = call(SYS_WINDOW_OPEN, title, (void *)width, (void *)height);
    w->surface.pixels = NULL;
    if (w->id < 0) return w->id;
    uint32_t *pixels = malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (!pixels) {
        window_close(w);
        return ERR_NO_MEMORY;
    }
    w->surface = surface(pixels, width, height);
    draw_rect(&w->surface, w->surface.clip, 0x000000);
    return 0;
}

void window_resizable(window_t *w, int min_width, int min_height) {
    call(SYS_WINDOW_LIMITS, (void *)w->id, (void *)min_width, (void *)min_height);
}

/* Returns 0, or -1 if there is not enough memory */
static int set_size(window_t *w, int width, int height) {
    uint32_t *pixels = malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (pixels && call(SYS_WINDOW_SIZE, (void *)w->id, (void *)width, (void *)height) == 0) {
        w->surface = surface(pixels, width, height);
        return 0;
    }
    free(pixels);
    return -1;
}

void window_resized(window_t *w, const event_t *event) {
    int width = w->surface.width, height = w->surface.height;
    free(w->surface.pixels);
    /* If there is no memory for the new size, the old one still fits */
    if (set_size(w, event->x, event->y) < 0 && set_size(w, width, height) < 0) exit(1);
}

void window_close(window_t *w) {
    call(SYS_WINDOW_CLOSE, (void *)w->id, 0, 0);
    free(w->surface.pixels);
    w->surface.pixels = NULL;
}

void window_show_part(window_t *w, rect_t part) {
    part = rect_overlap(part, rect(0, 0, w->surface.width, w->surface.height));
    call(SYS_WINDOW_DRAW, (void *)w->id, w->surface.pixels, &part);
}

void window_show(window_t *w) {
    window_show_part(w, rect(0, 0, w->surface.width, w->surface.height));
}

int next_event(event_t *event, int timeout_ms) {
    return call(SYS_WINDOW_EVENT, event, (void *)timeout_ms, 0);
}

int open_terminal(const char *command) {
    return call(SYS_TERMINAL, command, 0, 0);
}

void draw_centered(const surface_t *s, rect_t r, const char *text, uint32_t color) {
    int width = (int)strlen(text) * FONT_WIDTH;
    draw_text(s, r.x + (r.width - width) / 2, r.y + (r.height - FONT_HEIGHT) / 2, text, color);
}

void draw_button(const surface_t *s, rect_t r, const char *label, int on) {
    draw_rect(s, r, on ? 0x2F6FDE : 0x3B4757);
    draw_centered(s, r, label, 0xFFFFFF);
}
