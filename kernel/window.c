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
    return rect(w->x - 1, w->y - TITLE_HEIGHT, w->width + 2, w->height + TITLE_HEIGHT + 1);
}

rect_t window_content(const window_t *w) {
    return rect(w->x, w->y, w->width, w->height);
}

rect_t window_close_button(const window_t *w) {
    return rect(w->x + w->width - 22, w->y - TITLE_HEIGHT + 4, 18, 16);
}

window_t *window_front(void) {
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

void window_raise(window_t *w) {
    window_t *old = window_front();
    if (w == old) return;
    int i = 0;
    while (window_stack[i] != w) i++;
    for (; i < window_count - 1; i++) window_stack[i] = window_stack[i + 1];
    window_stack[window_count - 1] = w;
    desktop_redraw(window_frame(old));             /* its title bar turns grey */
    desktop_redraw(window_frame(w));
    redraw_taskbar();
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
    int room_x = gfx_width() - width - 1;
    int room_y = gfx_height() - TASKBAR_HEIGHT - height - 1;
    w->x = limit(40 + step, 1, room_x < 1 ? 1 : room_x);
    w->y = limit(TITLE_HEIGHT + 24 + step, TITLE_HEIGHT, room_y < TITLE_HEIGHT ? TITLE_HEIGHT : room_y);

    if (window_front()) desktop_redraw(window_frame(window_front()));
    window_stack[window_count++] = w;
    desktop_redraw(window_frame(w));
    redraw_taskbar();
    return w;
}

void window_remove(window_t *w) {
    int i = 0;
    while (i < window_count && window_stack[i] != w) i++;
    if (i < window_count) {
        window_count--;
        for (; i < window_count; i++) window_stack[i] = window_stack[i + 1];
        desktop_redraw(window_frame(w));
        if (window_front()) desktop_redraw(window_frame(window_front()));
        redraw_taskbar();
    }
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
        if (type == EVENT_MOUSE_MOVE && w->event_count && w->events[last].type == type) {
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
    if (!w->close_wanted) return 0;
    memset(event, 0, sizeof(*event));
    event->window = (int)(w - window_slots);
    event->type   = EVENT_CLOSE;
    w->close_wanted = 0;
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

int window_open(const char *title, int width, int height) {
    if (!desktop_is_on()) return ERR_NO_GRAPHICS;
    if (width < 1 || height < 1 || width > gfx_width() - 2 ||
        height > gfx_height() - TASKBAR_HEIGHT - TITLE_HEIGHT - 1) return ERR_FAILED;

    int count = 0;
    for (int i = 0; i < WINDOW_MAX; i++) {
        if (window_slots[i].used && window_slots[i].owner == task_id()) count++;
    }
    if (count == PER_TASK) return ERR_TOO_MANY;

    uint32_t pages = pages_for(width, height);
    if (pmm_free_kb() < RESERVED_KB + pages * (PAGE_SIZE / 1024)) return ERR_NO_MEMORY;
    uint32_t *pixels = pmm_alloc_pages(pages);
    if (!pixels) return ERR_NO_MEMORY;
    memset(pixels, 0, pages * PAGE_SIZE);

    window_t *w = window_new(title, width, height);
    if (!w) {
        pmm_free_pages(pixels, pages);
        return ERR_TOO_MANY;
    }
    w->owner   = task_id();
    w->content = surface(pixels, width, height);
    return (int)(w - window_slots);
}

int window_size(int id, int *width, int *height) {
    const window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    *width  = w->width;
    *height = w->height;
    return 0;
}

int window_draw(int id, const uint32_t *pixels, rect_t area) {
    window_t *w = own(id);
    if (!w) return ERR_NOT_FOUND;
    /* Limits first: huge numbers would overflow the calculations */
    if (area.x < 0 || area.y < 0 || area.x > w->width || area.y > w->height ||
        area.width > w->width || area.height > w->height) return ERR_FAILED;
    area = rect_overlap(area, w->content.clip);
    for (int y = area.y; y < area.y + area.height; y++) {
        memcpy(w->content.pixels + y * w->width + area.x, pixels + y * w->width + area.x,
               (uint32_t)area.width * sizeof(uint32_t));
    }
    desktop_redraw(rect(w->x + area.x, w->y + area.y, area.width, area.height));
    return 0;
}

static void destroy(window_t *w) {
    pmm_free_pages(w->content.pixels, pages_for(w->width, w->height));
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
