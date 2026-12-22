/* ============================================================================
 * kernel/window.c — Windows
 *
 * Purpose : Keeps the list of windows and carries out the window system calls.
 *           desktop.c draws them.
 * ============================================================================ */

#include "../include/window.h"
#include "../include/desktop.h"
#include "../include/gfx.h"
#include "../include/memory.h"
#include "../include/pmm.h"
#include "../include/task.h"
#include "../include/timer.h"

#define PER_TASK      4
#define RESERVED_KB   1024           /* RAM that programs cannot use up */
#define ALWAYS_SEEN   48             /* pixels of a title bar kept on the screen */
#define CASCADE       28

window_t  window_slots[WINDOW_MAX];
window_t *window_stack[WINDOW_MAX];
int       window_count = 0;

static char new_event[TASK_MAX];     /* wake-up addresses, one per task */

/* --------------------------------------------------------------------------
 * The list
 * -------------------------------------------------------------------------- */
rect_t window_frame(const window_t *w) {
    return rect(w->x - BORDER, w->y - TITLE_HEIGHT, w->width + 2 * BORDER,
                w->height + TITLE_HEIGHT + BORDER);
}

rect_t window_content(const window_t *w) {
    return rect(w->x, w->y, w->width, w->height);
}

rect_t window_close_button(const window_t *w) {
    return rect(w->x + w->width - 22, w->y - TITLE_HEIGHT + 4, 18, 16);
}

rect_t window_minimize_button(const window_t *w) {
    rect_t r = window_close_button(w);
    r.x -= r.width + 4;
    return r;
}

static int on_desktop = 0;               /* the user works there: no window is active */

window_t *window_front(void) {
    if (on_desktop) return 0;
    return window_count ? window_stack[window_count - 1] : 0;
}

window_t *window_at(int x, int y) {
    for (int i = window_count - 1; i >= 0; i--) {
        if (rect_has(window_frame(window_stack[i]), x, y)) return window_stack[i];
    }
    return 0;
}

static int limit(int value, int min, int max) {
    if (value > max) value = max;
    return value < min ? min : value;
}

static void redraw_taskbar(void) {
    desktop_redraw(rect(0, gfx_height() - TASKBAR_HEIGHT, gfx_width(), TASKBAR_HEIGHT));
}

void window_move(window_t *w, int x, int y) {
    x = limit(x, ALWAYS_SEEN - w->width, gfx_width() - ALWAYS_SEEN);
    y = limit(y, TITLE_HEIGHT, gfx_height() - TASKBAR_HEIGHT);
    if (x == w->x && y == w->y) return;
    desktop_redraw(window_frame(w));
    w->x = x;
    w->y = y;
    desktop_redraw(window_frame(w));
}

void window_resize(window_t *w, int width, int height, int keep_right) {
    if (!w->min_width) return;
    width  = limit(width, w->min_width, gfx_width() - 2 * BORDER);
    height = limit(height, w->min_height, gfx_height() - TASKBAR_HEIGHT - TITLE_HEIGHT - BORDER);
    if (w->terminal) {                             /* whole characters only */
        width  = limit(width / FONT_WIDTH, 1, TERMINAL_MAX_COLS) * FONT_WIDTH;
        height = limit(height / FONT_HEIGHT, 1, TERMINAL_MAX_ROWS) * FONT_HEIGHT;
    }
    if (width == w->width && height == w->height) return;
    desktop_redraw(window_frame(w));
    if (keep_right) w->x += w->width - width;
    w->width  = width;
    w->height = height;
    desktop_redraw(window_frame(w));
    if (w->terminal) {
        terminal_resize(w->terminal, height / FONT_HEIGHT, width / FONT_WIDTH);
    } else {
        w->size_changed = 1;
        task_wake(&new_event[w->owner]);
    }
}

/* Take a window out of the list. Returns 0 if it was not in there. */
static int take_out(window_t *w) {
    int i = 0;
    while (i < window_count && window_stack[i] != w) i++;
    if (i == window_count) return 0;
    window_count--;
    for (; i < window_count; i++) window_stack[i] = window_stack[i + 1];
    return 1;
}

/* Title bars show which window is in front */
static void redraw_front(void) {
    if (window_front()) desktop_redraw(window_frame(window_front()));
    redraw_taskbar();
}

void window_leave(void) {
    if (on_desktop) return;
    redraw_front();
    on_desktop = 1;
}

void window_come_back(void) {
    if (!on_desktop) return;
    on_desktop = 0;
    redraw_front();
}

void window_raise(window_t *w) {
    if (w == window_front()) return;
    redraw_front();
    on_desktop = 0;
    redraw_front();
    take_out(w);
    window_stack[window_count++] = w;
    w->minimized = 0;
    redraw_front();
}

void window_minimize(window_t *w) {
    if (!take_out(w)) return;
    w->minimized = 1;
    desktop_redraw(window_frame(w));
    redraw_front();
    desktop_forget(w);
}

window_t *window_new(const char *title, int width, int height) {
    static int opened = 0;
    window_t *w = 0;
    for (int i = 0; i < WINDOW_MAX && !w; i++) {
        if (!window_slots[i].used) w = &window_slots[i];
    }
    if (!w) return 0;

    memset(w, 0, sizeof(*w));
    w->used = 1;
    strncpy(w->title, title, TITLE_MAX - 1);
    w->width  = width;
    w->height = height;

    /* Each a bit further down than the last one, as long as it fits */
    int step   = opened++ % 6 * CASCADE;
    int room_x = gfx_width() - width - BORDER;
    int room_y = gfx_height() - TASKBAR_HEIGHT - height - BORDER;
    w->x = limit(40 + step, BORDER, room_x < BORDER ? BORDER : room_x);
    w->y = limit(TITLE_HEIGHT + 24 + step, TITLE_HEIGHT, room_y < TITLE_HEIGHT ? TITLE_HEIGHT : room_y);

    window_raise(w);
    return w;
}

void window_remove(window_t *w) {
    if (take_out(w)) desktop_redraw(window_frame(w));
    redraw_front();
    desktop_forget(w);
    if (!w->closed) w->used = 0;
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
void window_send(window_t *w, int type, int x, int y, int key, int modifiers) {
    if (!w->owner) return;
    event_t event = {(int)(w - window_slots), type, x, y, key, modifiers};

    if (type == EVENT_CLOSE) {
        w->close_wanted = 1;                       /* never lost, even if full */
    } else {
        /* Of several moves in a row, only the last one matters */
        int last = (w->event_first + w->event_count - 1) % EVENT_QUEUE;
        if ((type == EVENT_MOUSE_MOVE || type == EVENT_DRAG) && w->event_count &&
            w->events[last].type == type) {
            w->events[last] = event;
        } else if (w->event_count < EVENT_QUEUE) {
            w->events[(w->event_first + w->event_count++) % EVENT_QUEUE] = event;
        }
    }
    task_wake(&new_event[w->owner]);
}

/* Returns 1 if there was one */
static int take_event(window_t *w, event_t *event) {
    if (w->event_count) {
        *event = w->events[w->event_first];
        w->event_first = (w->event_first + 1) % EVENT_QUEUE;
        w->event_count--;
        return 1;
    }
    if (!w->size_changed && !w->close_wanted) return 0;
    memset(event, 0, sizeof(*event));
    event->window = (int)(w - window_slots);
    if (w->size_changed) {
        event->type = EVENT_RESIZE;
        event->x    = w->width;
        event->y    = w->height;
        w->size_changed = 0;
    } else {
        event->type = EVENT_CLOSE;
        w->close_wanted = 0;
    }
    return 1;
}

int window_next_event(event_t *event, int timeout_ms) {
    uint32_t end = timer_get_ticks() + (uint32_t)timeout_ms / (1000 / TIMER_HZ) + 1;
    for (;;) {
        int windows = 0;
        for (int i = 0; i < WINDOW_MAX; i++) {
            window_t *w = &window_slots[i];
            if (!w->used || w->owner != task_id()) continue;
            windows++;
            if (take_event(w, event)) return 1;
        }
        if (!windows) return ERR_NOT_FOUND;
        if (timeout_ms == 0 || task_is_killed()) return 0;
        if (timeout_ms < 0) {
            task_wait(&new_event[task_id()]);
        } else {
            if ((int32_t)(timer_get_ticks() - end) >= 0) return 0;
            task_wait_until(&new_event[task_id()], end);
        }
    }
}

/* --------------------------------------------------------------------------
 * Windows of programs
 * -------------------------------------------------------------------------- */
static uint32_t pages_for(int width, int height) {
    return ((uint32_t)width * (uint32_t)height * sizeof(uint32_t) + PAGE_SIZE - 1) / PAGE_SIZE;
}

/* The running task's window with this id, or NULL */
static window_t *own(int id) {
    if (id < 0 || id >= WINDOW_MAX) return 0;
    window_t *w = &window_slots[id];
    return w->used && w->owner && w->owner == task_id() ? w : 0;
}

static int possible_size(int width, int height) {
    return width >= 1 && height >= 1 && width <= gfx_width() &&
           height <= gfx_height() - TASKBAR_HEIGHT - TITLE_HEIGHT;
}

/* Memory for a picture of this size, or NULL */
static uint32_t *new_pixels(int width, int height) {
    uint32_t pages = pages_for(width, height);
    if (pmm_free_kb() < RESERVED_KB + pages * (PAGE_SIZE / 1024)) return 0;
    uint32_t *pixels = pmm_alloc_pages(pages);
    if (pixels) memset(pixels, 0, pages * PAGE_SIZE);
    return pixels;
}

static void free_content(window_t *w) {
    pmm_free_pages(w->content.pixels, pages_for(w->content.width, w->content.height));
}

int window_open(const char *title, int width, int height) {
    if (!desktop_is_on()) return ERR_NO_GRAPHICS;
    if (!possible_size(width, height)) return ERR_FAILED;

    int count = 0;
    for (int i = 0; i < WINDOW_MAX; i++) {
        if (window_slots[i].used && window_slots[i].owner == task_id()) count++;
    }
    if (count == PER_TASK) return ERR_TOO_MANY;

    uint32_t *pixels = new_pixels(width, height);
    if (!pixels) return ERR_NO_MEMORY;

    window_t *w = window_new(title, width, height);
    if (!w) {
        pmm_free_pages(pixels, pages_for(width, height));
        return ERR_TOO_MANY;
    }
    w->owner   = task_id();
    w->content = surface(pixels, width, height);
    return (int)(w - window_slots);
}

int window_size(int id, int *width, int *height) {
    const window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    *width  = w->content.width;
    *height = w->content.height;
    return 0;
}

int window_limits(int id, int min_width, int min_height) {
    window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    if (!possible_size(min_width, min_height)) return ERR_FAILED;
    w->min_width  = min_width;
    w->min_height = min_height;
    return 0;
}

int window_set_size(int id, int width, int height) {
    window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    if (!possible_size(width, height)) return ERR_FAILED;

    int result = 0;
    if (width != w->content.width || height != w->content.height) {
        uint32_t *pixels = new_pixels(width, height);
        if (pixels) {
            /* Keep the old picture until the program has drawn a new one */
            surface_t content = surface(pixels, width, height);
            draw_surface(&content, 0, 0, &w->content);
            free_content(w);
            w->content = content;
        } else {
            result = ERR_NO_MEMORY;
        }
    }
    /* The user may already want the next size. If not, this is the final one. */
    if (!w->size_changed) {
        if (!w->minimized) desktop_redraw(window_frame(w));
        w->width  = w->content.width;
        w->height = w->content.height;
        if (!w->minimized) desktop_redraw(window_frame(w));
    }
    return result;
}

int window_draw(int id, const uint32_t *pixels, rect_t area) {
    window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    /* Limits first: huge numbers would overflow the calculations */
    int width = w->content.width, height = w->content.height;
    if (area.x < 0 || area.y < 0 || area.x > width || area.y > height ||
        area.width > width || area.height > height) return ERR_FAILED;
    area = rect_overlap(area, w->content.clip);
    for (int y = area.y; y < area.y + area.height; y++) {
        memcpy(w->content.pixels + y * width + area.x, pixels + y * width + area.x,
               (uint32_t)area.width * sizeof(uint32_t));
    }
    area = rect_overlap(rect(w->x + area.x, w->y + area.y, area.width, area.height),
                        window_content(w));
    if (!w->minimized) desktop_redraw(area);
    return 0;
}

static void destroy(window_t *w) {
    free_content(w);
    window_remove(w);
}

int window_close(int id) {
    window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    destroy(w);
    return 0;
}

void window_close_all_of(int task) {
    for (int i = 0; i < WINDOW_MAX; i++) {
        if (window_slots[i].used && window_slots[i].owner == task) destroy(&window_slots[i]);
    }
}
