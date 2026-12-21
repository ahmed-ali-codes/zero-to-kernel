/* ============================================================================
 * kernel/desktop.c — The Desktop
 *
 * Purpose : Interrupts put key presses and mouse movements in a queue. Task 0
 *           handles them, then draws the parts of the screen that changed.
 *           Each part is put together in memory, from the background to the
 *           mouse pointer, and copied to the screen when it is finished.
 * ============================================================================ */

#include "../include/desktop.h"
#include "../include/gfx.h"
#include "../include/idt.h"
#include "../include/keys.h"
#include "../include/memory.h"
#include "../include/pmm.h"
#include "../include/program.h"
#include "../include/rtc.h"
#include "../include/task.h"
#include "../include/timer.h"
#include "../include/window.h"

#define FRAME_TICKS    2                 /* at most 50 pictures per second */
#define NOTICE_TICKS   (4 * TIMER_HZ)
#define RESTART_TICKS  (TIMER_HZ / 2)
#define MINIMUM_KB     2048              /* RAM to leave for programs */
#define SCROLL_LINES   3

#define COLOR_TOP      0x1B2A41          /* of the background */
#define COLOR_BOTTOM   0x3F6B7D
#define COLOR_BAR      0x1A2029
#define COLOR_BUTTON   0x323D4B
#define COLOR_ACTIVE   0x2F6FDE
#define COLOR_INACTIVE 0x5A6472
#define COLOR_FRAME    0x11161C
#define COLOR_TEXT     0xFFFFFF
#define COLOR_DIM      0xC3CAD3
#define COLOR_CLOSE    0xD64541

static int running = 0;
static surface_t screen;                 /* the picture in memory */

int desktop_is_on(void) { return running; }
void desktop_stop(void) { running = 0; }

/* --------------------------------------------------------------------------
 * What has to be drawn again
 * -------------------------------------------------------------------------- */
#define PARTS_MAX 8
static rect_t parts[PARTS_MAX];
static int    part_count = 0;

static int  changed = 0;                 /* there is something new to draw */
static int  idle    = 0;                 /* task 0 waits for `changed` */
static char wake_up;                     /* event: input, or something changed */

static void set_changed(void) {
    changed = 1;
    if (idle) task_wake(&wake_up);       /* if not, it is waiting for its next frame */
}

void desktop_redraw(rect_t area) {
    if (!running) return;
    area = rect_overlap(area, screen.clip);
    if (rect_is_empty(area)) return;
    set_changed();
    for (int i = 0; i < part_count; i++) {
        if (rect_covers(parts[i], area)) return;
    }
    if (part_count < PARTS_MAX) parts[part_count++] = area;
    else parts[PARTS_MAX - 1] = rect_around(parts[PARTS_MAX - 1], area);
}

void desktop_terminal_changed(void) { set_changed(); }
void desktop_task_ended(void)       { set_changed(); }

/* --------------------------------------------------------------------------
 * The taskbar
 * -------------------------------------------------------------------------- */
static const struct {
    const char *label;
    const char *program;                 /* NULL = a new terminal */
} launchers[] = {
    {"Terminal", 0},
    {"Files", "files"},
    {"Clock", "clock"},
    {"Snake", "snake"},
};
#define LAUNCHERS     ((int)(sizeof(launchers) / sizeof(launchers[0])))
#define GAP           6
#define WINDOW_BUTTON 120

static char clock_text[8] = "";
static char notice_text[64] = "";
static uint32_t notice_end;

static rect_t bar(void) {
    return rect(0, screen.height - TASKBAR_HEIGHT, screen.width, TASKBAR_HEIGHT);
}

static rect_t launcher_button(int index) {
    int x = GAP;
    for (int i = 0; i < index; i++) x += (int)strlen(launchers[i].label) * FONT_WIDTH + 16 + GAP;
    return rect(x, bar().y + 4, (int)strlen(launchers[index].label) * FONT_WIDTH + 16,
                TASKBAR_HEIGHT - 8);
}

static rect_t clock_area(void) {
    int width = 5 * FONT_WIDTH + 2 * GAP;
    return rect(screen.width - width, bar().y, width, TASKBAR_HEIGHT);
}

/* The button of the window in this slot; they shrink if there are many */
static rect_t window_button(const window_t *w) {
    int index = 0;
    for (const window_t *other = window_slots; other < w; other++) {
        if (other->used && !other->closed) index++;
    }
    rect_t last = launcher_button(LAUNCHERS - 1);
    int start = last.x + last.width + 4 * GAP;
    int width = window_count ? (clock_area().x - start) / window_count - GAP : 0;
    if (width > WINDOW_BUTTON) width = WINDOW_BUTTON;
    return rect(start + index * (width + GAP), bar().y + 4, width, TASKBAR_HEIGHT - 8);
}

static rect_t notice_area(void) {
    int width = (int)strlen(notice_text) * FONT_WIDTH + 24;
    return rect(screen.width - width - 10, bar().y - 42, width, 32);
}

void desktop_notice(const char *text) {
    if (!running) return;
    if (notice_text[0]) desktop_redraw(notice_area());
    strncpy(notice_text, text, sizeof(notice_text) - 1);
    notice_end = timer_get_ticks() + NOTICE_TICKS;
    desktop_redraw(notice_area());
}

/* Called about once per second */
static void update_clock(void) {
    rtc_time_t t;
    char now[8] = "";
    if (rtc_read(&t) < 0) return;
    now[0] = (char)('0' + t.hour / 10);
    now[1] = (char)('0' + t.hour % 10);
    now[2] = ':';
    now[3] = (char)('0' + t.minute / 10);
    now[4] = (char)('0' + t.minute % 10);
    if (strcmp(now, clock_text) == 0) return;
    strcpy(clock_text, now);
    desktop_redraw(clock_area());
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
#define POINTER_WIDTH   12
#define POINTER_HEIGHT  19
static const char *const pointer[POINTER_HEIGHT] = {     /* # = white, . = black */
    ".           ", "..          ", ".#.         ", ".##.        ", ".###.       ",
    ".####.      ", ".#####.     ", ".######.    ", ".#######.   ", ".########.  ",
    ".#########. ", ".######.....", ".###.##.    ", ".##..##.    ", ".#.  .##.   ",
    "..   .##.   ", ".     .##.  ", "      .##.  ", "       ..   ",
};
static int mouse_x, mouse_y;

static rect_t pointer_area(void) {
    return rect(mouse_x, mouse_y, POINTER_WIDTH, POINTER_HEIGHT);
}

static void draw_pointer(void) {
    rect_t r = rect_overlap(pointer_area(), screen.clip);
    for (int y = r.y; y < r.y + r.height; y++) {
        for (int x = r.x; x < r.x + r.width; x++) {
            char c = pointer[y - mouse_y][x - mouse_x];
            if (c != ' ') screen.pixels[y * screen.width + x] = c == '#' ? 0xFFFFFF : 0x000000;
        }
    }
}

static int blend(int from, int to, int at, int of) {
    return from + (to - from) * at / of;
}

static void draw_background(void) {
    int bottom = screen.height;
    for (int y = screen.clip.y; y < screen.clip.y + screen.clip.height; y++) {
        int red   = blend(COLOR_TOP >> 16, COLOR_BOTTOM >> 16, y, bottom);
        int green = blend(COLOR_TOP >> 8 & 0xFF, COLOR_BOTTOM >> 8 & 0xFF, y, bottom);
        int blue  = blend(COLOR_TOP & 0xFF, COLOR_BOTTOM & 0xFF, y, bottom);
        draw_rect(&screen, rect(0, y, screen.width, 1), (uint32_t)(red << 16 | green << 8 | blue));
    }
}

static void draw_terminal(const window_t *w) {
    const terminal_t *t = w->terminal;
    rect_t r = rect_overlap(window_content(w), screen.clip);
    if (rect_is_empty(r)) return;
    int first_row = (r.y - w->y) / FONT_HEIGHT, last_row = (r.y + r.height - 1 - w->y) / FONT_HEIGHT;
    int first_col = (r.x - w->x) / FONT_WIDTH,  last_col = (r.x + r.width - 1 - w->x) / FONT_WIDTH;

    for (int row = first_row; row <= last_row; row++) {
        for (int col = first_col; col <= last_col; col++) {
            uint16_t cell = terminal_cell(t, row, col);
            draw_cell(&screen, w->x + col * FONT_WIDTH, w->y + row * FONT_HEIGHT, (char)cell,
                      draw_text_colors[cell >> 8 & 15], draw_text_colors[cell >> 12 & 15]);
        }
    }
    if (t->view) return;
    rect_t cursor = rect(w->x + t->col * FONT_WIDTH, w->y + t->row * FONT_HEIGHT,
                         FONT_WIDTH, FONT_HEIGHT);
    if (w == window_front()) draw_rect(&screen, rect(cursor.x, cursor.y + 13, FONT_WIDTH, 2), COLOR_TEXT);
    else draw_border(&screen, cursor, COLOR_INACTIVE);
}

static void draw_window(const window_t *w) {
    int front = w == window_front();
    rect_t frame = window_frame(w);
    if (rect_is_empty(rect_overlap(frame, screen.clip))) return;

    draw_border(&screen, frame, COLOR_FRAME);
    draw_rect(&screen, rect(frame.x, frame.y, frame.width, TITLE_HEIGHT),
              front ? COLOR_ACTIVE : COLOR_INACTIVE);

    /* The title must not run into the close button */
    rect_t close = window_close_button(w), all = screen.clip;
    screen.clip = rect_overlap(all, rect(w->x, frame.y, close.x - w->x - 4, TITLE_HEIGHT));
    draw_text(&screen, w->x + 8, frame.y + 4, w->title, front ? COLOR_TEXT : COLOR_DIM);
    screen.clip = all;

    draw_rect(&screen, close, front ? COLOR_CLOSE : COLOR_BUTTON);
    for (int i = 0; i < 2; i++) {
        draw_line(&screen, close.x + 4 + i, close.y + 4, close.x + 12 + i, close.y + 12, COLOR_TEXT);
        draw_line(&screen, close.x + 12 + i, close.y + 4, close.x + 4 + i, close.y + 12, COLOR_TEXT);
    }

    if (w->terminal) draw_terminal(w);
    else draw_surface(&screen, w->x, w->y, &w->content);
}

static void draw_button(rect_t r, const char *label, uint32_t color) {
    rect_t all = screen.clip;
    draw_rect(&screen, r, color);
    screen.clip = rect_overlap(all, rect(r.x + 4, r.y, r.width - 8, r.height));
    draw_text(&screen, r.x + 8, r.y + 4, label, COLOR_TEXT);
    screen.clip = all;
}

static void draw_taskbar(void) {
    if (rect_is_empty(rect_overlap(bar(), screen.clip))) return;
    draw_rect(&screen, bar(), COLOR_BAR);
    for (int i = 0; i < LAUNCHERS; i++) {
        draw_button(launcher_button(i), launchers[i].label, COLOR_BUTTON);
    }
    for (int i = 0; i < window_count; i++) {
        const window_t *w = window_stack[i];
        draw_button(window_button(w), w->title, w == window_front() ? COLOR_ACTIVE : COLOR_INACTIVE);
    }
    draw_text(&screen, clock_area().x + GAP, bar().y + 8, clock_text, COLOR_TEXT);
}

static void draw_part(rect_t area) {
    screen.clip = area;

    /* Nothing behind a window that covers the whole area can be seen */
    int first = window_count - 1;
    while (first >= 0 && !rect_covers(window_frame(window_stack[first]), area)) first--;
    if (first < 0) {
        draw_background();
        first = 0;
    }
    for (int i = first; i < window_count; i++) draw_window(window_stack[i]);

    draw_taskbar();
    if (notice_text[0]) {
        draw_rect(&screen, notice_area(), COLOR_CLOSE);
        draw_text(&screen, notice_area().x + 12, notice_area().y + 8, notice_text, COLOR_TEXT);
    }
    draw_pointer();
    screen.clip = rect(0, 0, screen.width, screen.height);
    gfx_show(&screen, area, 0, 0);
}

static void draw_changes(void) {
    for (int i = 0; i < window_count; i++) {
        const window_t *w = window_stack[i];
        terminal_t *t = w->terminal;
        if (!t || t->dirty_last < t->dirty_first) continue;
        desktop_redraw(rect(w->x, w->y + t->dirty_first * FONT_HEIGHT, w->width,
                            (t->dirty_last - t->dirty_first + 1) * FONT_HEIGHT));
        t->dirty_first = TERMINAL_ROWS;
        t->dirty_last  = -1;
    }
    for (int i = 0; i < part_count; i++) draw_part(parts[i]);
    part_count = 0;
    changed    = 0;
}

/* --------------------------------------------------------------------------
 * Terminals and programs
 * -------------------------------------------------------------------------- */
static void print_in(terminal_t *t, const char *text) {
    task_set_terminal(t);
    terminal_setcolor(COLOR_YELLOW, COLOR_BLACK);
    terminal_writestring(text);
    task_set_terminal(0);
}

static int add_terminal(terminal_t *t, const char *command) {
    window_t *w = window_new("Terminal", TERMINAL_COLS * FONT_WIDTH, TERMINAL_ROWS * FONT_HEIGHT);
    if (!w) return ERR_TOO_MANY;
    w->terminal = t;
    int id = program_start_shell(t, command);
    if (id < 0) {
        w->terminal = 0;
        window_remove(w);
        return id;
    }
    return 0;
}

int desktop_open_terminal(const char *command) {
    if (!running) return ERR_NO_GRAPHICS;
    terminal_t *t = kmalloc(sizeof(*t));
    if (!t) return ERR_NO_MEMORY;
    terminal_init(t);
    int result = add_terminal(t, command);
    if (result < 0) kfree(t);
    return result;
}

/* The programs in a terminal end with it. It is released once none of them
 * uses it any more. */
static void close_terminal(window_t *w) {
    task_kill_users_of(w->terminal);
    w->closed = 1;
    window_remove(w);
    set_changed();
}

static void look_after_terminals(void) {
    for (window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
        if (!w->used || !w->terminal) continue;
        if (w->closed && !task_uses_terminal(w->terminal)) {
            if (w->terminal != &boot_terminal) kfree(w->terminal);
            w->used = 0;
        } else if (w->restart_at && (int32_t)(timer_get_ticks() - w->restart_at) >= 0) {
            w->restart_at = 0;
            if (program_start_shell(w->terminal, "") < 0) {
                print_in(w->terminal, "Could not start the shell.\n");
            }
        }
    }
}

/* Release programs that nobody else waits for, and replace lost shells */
static void collect_tasks(void) {
    task_result_t result;
    int id;
    while ((id = task_collect(&result)) > 0) {
        for (window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
            if (!w->used || w->closed || !w->terminal || w->terminal->shell != id) continue;
            w->terminal->shell = 0;
            if (result.end == TASK_FINISHED) {
                close_terminal(w);
            } else {
                print_in(w->terminal, "\nStarting a new shell.\n");
                w->restart_at = (timer_get_ticks() + RESTART_TICKS) | 1;
            }
        }
    }
}

static void launch(int index) {
    int result = launchers[index].program ? program_start_builtin(launchers[index].program)
                                          : desktop_open_terminal("");
    if (result == ERR_NO_MEMORY) desktop_notice("Not enough memory.");
    else if (result < 0) desktop_notice("Too many programs are running.");
}

/* --------------------------------------------------------------------------
 * Keys and clicks
 * -------------------------------------------------------------------------- */
static window_t *dragged = 0;            /* its title bar is held */
static window_t *grabbed = 0;            /* its content is held */
static window_t *closing = 0;            /* its close button is held */
static int drag_x, drag_y;               /* from the pointer to the window */
static int button = 0;

void desktop_forget(const void *window) {
    if (dragged == window) dragged = 0;
    if (grabbed == window) grabbed = 0;
    if (closing == window) closing = 0;
}

static void ask_to_close(window_t *w) {
    if (w->terminal) close_terminal(w);
    else if (w->close_wanted) task_kill(w->owner);     /* it does not listen */
    else window_send(w, EVENT_CLOSE, 0, 0, 0, 0);
}

static void send_mouse(window_t *w, int type, int wheel) {
    window_send(w, type, mouse_x - w->x, mouse_y - w->y, wheel, 0);
}

static void handle_key(char key, int modifiers) {
    window_t *front = window_front();
    if (!front) return;
    if (modifiers & MOD_ALT) {
        if (key == KEY_TAB) window_raise(window_stack[0]);
        if (key == KEY_F4)  ask_to_close(front);
    } else if (front->terminal) {
        terminal_key(front->terminal, key, modifiers);
    } else {
        window_send(front, EVENT_KEY, 0, 0, (uint8_t)key, modifiers);
    }
}

static void press_taskbar(void) {
    for (int i = 0; i < LAUNCHERS; i++) {
        if (rect_has(launcher_button(i), mouse_x, mouse_y)) launch(i);
    }
    for (int i = 0; i < window_count; i++) {
        if (!rect_has(window_button(window_stack[i]), mouse_x, mouse_y)) continue;
        window_raise(window_stack[i]);
        return;
    }
}

static void press(void) {
    if (rect_has(bar(), mouse_x, mouse_y)) {
        press_taskbar();
        return;
    }
    window_t *w = window_at(mouse_x, mouse_y);
    if (!w) return;
    window_raise(w);
    if (rect_has(window_close_button(w), mouse_x, mouse_y)) {
        closing = w;
    } else if (rect_has(window_content(w), mouse_x, mouse_y)) {
        grabbed = w;
        send_mouse(w, EVENT_MOUSE_DOWN, 0);
    } else {
        dragged = w;
        drag_x  = w->x - mouse_x;
        drag_y  = w->y - mouse_y;
    }
}

static void release(void) {
    if (grabbed) send_mouse(grabbed, EVENT_MOUSE_UP, 0);
    if (closing && rect_has(window_close_button(closing), mouse_x, mouse_y)) ask_to_close(closing);
    dragged = grabbed = closing = 0;
}

static int within(int value, int size) {
    if (value < 0) return 0;
    return value < size ? value : size - 1;
}

static void handle_mouse(int dx, int dy, int wheel, int left_button) {
    if (dx || dy) {
        desktop_redraw(pointer_area());
        mouse_x = within(mouse_x + dx, screen.width);
        mouse_y = within(mouse_y + dy, screen.height);
        desktop_redraw(pointer_area());

        window_t *w = grabbed ? grabbed : window_at(mouse_x, mouse_y);
        if (dragged) window_move(dragged, mouse_x + drag_x, mouse_y + drag_y);
        else if (w && (grabbed || rect_has(window_content(w), mouse_x, mouse_y))) {
            send_mouse(w, EVENT_MOUSE_MOVE, 0);
        }
    }
    if (left_button != button) {
        button = left_button;
        if (button) press(); else release();
    }
    window_t *under = wheel ? window_at(mouse_x, mouse_y) : 0;
    if (under && under->terminal) terminal_scroll(under->terminal, -wheel * SCROLL_LINES);
    else if (under) send_mouse(under, EVENT_SCROLL, wheel);
}

/* --------------------------------------------------------------------------
 * Input queue, filled by interrupts
 * -------------------------------------------------------------------------- */
typedef struct {
    int is_key;
    int key, modifiers;
    int dx, dy, wheel, left_button;
} input_t;

#define INPUT_QUEUE 64
static input_t input[INPUT_QUEUE];
static volatile uint32_t input_head = 0, input_tail = 0;

static void add_input(const input_t *i) {
    if (input_head - input_tail == INPUT_QUEUE) return;           /* lost */
    input[input_head % INPUT_QUEUE] = *i;
    input_head++;
    task_wake(&wake_up);
}

void desktop_key(char key, int modifiers) {
    if (running) {
        input_t i = {1, key, modifiers, 0, 0, 0, 0};
        add_input(&i);
    } else if (!(modifiers & MOD_ALT)) {
        terminal_key(&boot_terminal, key, modifiers);
    }
}

void desktop_mouse(int dx, int dy, int wheel, int left_button) {
    if (!running) {
        if (wheel) terminal_scroll(&boot_terminal, -wheel * SCROLL_LINES);
        return;
    }
    /* Movements in a row become one */
    input_t *last = &input[(input_head - 1) % INPUT_QUEUE];
    if (input_head != input_tail && !last->is_key && last->left_button == left_button) {
        last->dx    += dx;
        last->dy    += dy;
        last->wheel += wheel;
        return;
    }
    input_t i = {0, 0, 0, dx, dy, wheel, left_button};
    add_input(&i);
}

/* Returns 1 if there was any */
static int handle_input(void) {
    int any = 0;
    for (;;) {
        uint32_t flags = interrupts_off();
        input_t  i;
        int found = input_head != input_tail;
        if (found) i = input[input_tail++ % INPUT_QUEUE];
        interrupts_restore(flags);
        if (!found) return any;
        any = 1;
        if (i.is_key) handle_key((char)i.key, i.modifiers);
        else handle_mouse(i.dx, i.dy, i.wheel, i.left_button);
    }
}

/* --------------------------------------------------------------------------
 * Main loop
 * -------------------------------------------------------------------------- */
static int prepare(void) {
    uint32_t bytes = (uint32_t)gfx_width() * (uint32_t)gfx_height() * sizeof(uint32_t);
    uint32_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    if (!gfx_width() || pmm_free_kb() < MINIMUM_KB + bytes / 1024) return -1;
    uint32_t *pixels = pmm_alloc_pages(pages);
    if (!pixels) return -1;

    screen  = surface(pixels, gfx_width(), gfx_height());
    mouse_x = screen.width / 2;
    mouse_y = screen.height / 2;
    running = 1;
    task_set_terminal(0);
    desktop_redraw(screen.clip);
    return 0;
}

void desktop_run(void) {
    if (prepare() < 0) return;
    if (add_terminal(&boot_terminal, "") < 0) {
        running = 0;
        task_set_terminal(&boot_terminal);
        return;
    }

    uint32_t last_frame = 0, last_second = 0;
    while (running) {
        int input_handled = handle_input();
        collect_tasks();
        look_after_terminals();

        uint32_t now = timer_get_ticks();
        if (now - last_second >= TIMER_HZ || !clock_text[0]) {
            last_second = now;
            update_clock();
        }
        if (notice_text[0] && (int32_t)(now - notice_end) >= 0) {
            desktop_redraw(notice_area());
            notice_text[0] = '\0';
        }

        /* Answer the user at once; everything else can wait for its turn */
        if (changed && (input_handled || now - last_frame >= FRAME_TICKS)) {
            draw_changes();
            last_frame = now;
        }

        uint32_t flags = interrupts_off();
        if (input_head == input_tail) {
            idle = !changed;
            task_wait_until(&wake_up, idle ? now + TIMER_HZ / 4 : last_frame + FRAME_TICKS);
            idle = 0;
        }
        interrupts_restore(flags);
    }
}
