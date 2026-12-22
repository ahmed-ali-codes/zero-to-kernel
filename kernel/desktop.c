/* ============================================================================
 * kernel/desktop.c — The Desktop
 *
 * Purpose : Interrupts put key presses and mouse movements in a queue. Task 0
 *           handles them, then draws the parts of the screen that changed.
 *           Each part is put together in memory, from the background to the
 *           mouse pointer, and copied to the screen when it is finished.
 * ============================================================================ */

#include "../include/desktop.h"
#include "../include/clipboard.h"
#include "../include/drag.h"
#include "../include/filesystem.h"
#include "../include/gfx.h"
#include "../include/icons.h"
#include "../include/idt.h"
#include "../include/keyboard.h"
#include "../include/keys.h"
#include "../include/memory.h"
#include "../include/menu.h"
#include "../include/pmm.h"
#include "../include/power.h"
#include "../include/program.h"
#include "../include/rtc.h"
#include "../include/settings.h"
#include "../include/task.h"
#include "../include/timer.h"
#include "../include/undo.h"
#include "../include/window.h"

#define FRAME_TICKS    2                 /* at most 50 pictures per second */
#define NOTICE_TICKS   (4 * TIMER_HZ)
#define RESTART_TICKS  (TIMER_HZ / 2)
#define MINIMUM_KB     2048              /* RAM to leave for programs */
#define SCROLL_LINES   3
#define DOUBLE_TICKS   (TIMER_HZ * 45 / 100)
#define DRAG_DISTANCE  6                 /* less is only a click */
#define WALLPAPER_FILE "/wallpaper.bmp"  /* see user/picture.h */

#define COLOR_TOP      settings.background_top
#define COLOR_BOTTOM   settings.background_bottom
#define COLOR_BAR      0x1A2029
#define COLOR_BUTTON   0x323D4B
#define COLOR_ACTIVE   settings.accent
#define COLOR_INACTIVE 0x5A6472
#define COLOR_FRAME    0x11161C
#define COLOR_BORDER   0x3A4452
#define COLOR_TEXT     0xFFFFFF
#define COLOR_DIM      0xC3CAD3
#define COLOR_CLOSE    0xD64541
#define COLOR_SELECTED 0x34588F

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
 * The picture behind the windows
 * -------------------------------------------------------------------------- */
static uint32_t *wallpaper = 0;
static int       wallpaper_on = 0;

static uint32_t screen_pages(void) {
    uint32_t bytes = (uint32_t)(screen.width * screen.height) * sizeof(uint32_t);
    return (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
}

int desktop_screen(screen_info_t *info) {
    if (!running) return ERR_NO_GRAPHICS;
    info->width  = screen.width;
    info->height = screen.height;
    info->has_wallpaper = wallpaper_on;
    return 0;
}

int desktop_wallpaper(const uint32_t *pixels) {
    uint32_t pages = screen_pages();
    uint32_t flags = interrupts_off();   /* two programs could try at once */
    if (pixels && !wallpaper && pmm_free_kb() >= MINIMUM_KB + pages * (PAGE_SIZE / 1024)) {
        wallpaper = pmm_alloc_pages(pages);
    }
    int result = pixels && !wallpaper ? ERR_NO_MEMORY : 0;
    if (result == 0) {
        wallpaper_on = pixels != 0;
        if (pixels) memcpy(wallpaper, pixels, (size_t)(screen.width * screen.height) * sizeof(uint32_t));
    }
    interrupts_restore(flags);
    desktop_redraw(rect(0, 0, screen.width, screen.height));
    return result;
}

/* Only the main loop may do this, because it could be drawing it */
static void release_wallpaper(void) {
    uint32_t  flags = interrupts_off();
    uint32_t *unused = wallpaper_on ? 0 : wallpaper;
    if (unused) wallpaper = 0;
    interrupts_restore(flags);
    if (unused) pmm_free_pages(unused, screen_pages());
}

/* --------------------------------------------------------------------------
 * The taskbar
 * -------------------------------------------------------------------------- */
static const struct {
    const char *label;
    const char *program;                 /* "" = a new terminal */
} launchers[] = {
    {"Start", 0},                        /* opens the menu */
    {"Terminal", ""},
    {"Files", "files"},
    {"Notepad", "notepad"},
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
    int index = 0, count = 0;
    for (const window_t *other = window_slots; other < window_slots + WINDOW_MAX; other++) {
        if (!other->used || other->closed) continue;
        if (other < w) index++;
        count++;
    }
    rect_t last = launcher_button(LAUNCHERS - 1);
    int start = last.x + last.width + 4 * GAP;
    int width = (clock_area().x - start) / (count ? count : 1) - GAP;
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

void desktop_settings_changed(void) {
    if (!running) return;
    clock_text[0] = '\0';                /* the main loop reads the time at once */
    desktop_redraw(rect(0, 0, screen.width, screen.height));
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

/* Sides of a window that move when it is dragged here */
#define SIDE_LEFT     1
#define SIDE_RIGHT    2
#define SIDE_BOTTOM   4
#define CORNER        14
#define ARROW_SIZE    9                  /* from the middle to the edge */
static int sides = 0;                    /* 0 = the normal pointer */

static rect_t pointer_area(void) {
    if (sides) {
        return rect(mouse_x - ARROW_SIZE, mouse_y - ARROW_SIZE, 2 * ARROW_SIZE + 1, 2 * ARROW_SIZE + 1);
    }
    return rect(mouse_x, mouse_y, POINTER_WIDTH, POINTER_HEIGHT);
}

/* An arrow with two heads, in the directions the sides can move */
static void draw_arrow(int x, int y, uint32_t color) {
    int left_right = (sides & (SIDE_LEFT | SIDE_RIGHT)) != 0, down = (sides & SIDE_BOTTOM) != 0;
    int length = left_right && down ? 5 : 7;
    int dx = left_right ? length : 0, dy = down ? length : 0;
    if (sides & SIDE_LEFT) dx = -dx;
    draw_line(&screen, x - dx, y - dy, x + dx, y + dy, color);

    for (int end = -1; end <= 1; end += 2) {
        int tip_x = x + end * dx, tip_y = y + end * dy;
        int back_x = dx > 0 ? -4 * end : 4 * end, back_y = -4 * end;
        if (left_right && down) {
            draw_line(&screen, tip_x, tip_y, tip_x + back_x, tip_y, color);
            draw_line(&screen, tip_x, tip_y, tip_x, tip_y + back_y, color);
        } else {
            for (int side = -1; side <= 1; side += 2) {
                draw_line(&screen, tip_x, tip_y, tip_x + (left_right ? back_x : 3 * side),
                          tip_y + (left_right ? 3 * side : back_y), color);
            }
        }
    }
}

static void draw_pointer(void) {
    if (sides) {
        for (int i = 0; i < 9; i++) draw_arrow(mouse_x + i % 3 - 1, mouse_y + i / 3 - 1, 0x000000);
        draw_arrow(mouse_x, mouse_y, 0xFFFFFF);
        return;
    }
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
        if (wallpaper_on) {
            int start = y * screen.width + screen.clip.x;
            memcpy(screen.pixels + start, wallpaper + start,
                   (size_t)screen.clip.width * sizeof(uint32_t));
            continue;
        }
        int red   = blend((int)(COLOR_TOP >> 16), (int)(COLOR_BOTTOM >> 16), y, bottom);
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
            uint32_t background = terminal_is_selected(t, row, col) ? COLOR_SELECTED
                                                            : draw_text_colors[cell >> 12 & 15];
            draw_cell(&screen, w->x + col * FONT_WIDTH, w->y + row * FONT_HEIGHT, (char)cell,
                      draw_text_colors[cell >> 8 & 15], background);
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

    draw_rect(&screen, frame, COLOR_BORDER);
    draw_border(&screen, frame, COLOR_FRAME);
    draw_rect(&screen, rect(frame.x, frame.y, frame.width, TITLE_HEIGHT),
              front ? COLOR_ACTIVE : COLOR_INACTIVE);

    /* The title must not run into the buttons */
    rect_t close = window_close_button(w), minimize = window_minimize_button(w);
    rect_t all = screen.clip;
    screen.clip = rect_overlap(all, rect(w->x, frame.y, minimize.x - w->x - 4, TITLE_HEIGHT));
    draw_text(&screen, w->x + 8, frame.y + 4, w->title, front ? COLOR_TEXT : COLOR_DIM);
    screen.clip = all;

    draw_rect(&screen, close, front ? COLOR_CLOSE : COLOR_BUTTON);
    for (int i = 0; i < 2; i++) {
        draw_line(&screen, close.x + 4 + i, close.y + 4, close.x + 12 + i, close.y + 12, COLOR_TEXT);
        draw_line(&screen, close.x + 12 + i, close.y + 4, close.x + 4 + i, close.y + 12, COLOR_TEXT);
    }

    draw_rect(&screen, minimize, COLOR_BUTTON);
    draw_rect(&screen, rect(minimize.x + 4, minimize.y + 11, minimize.width - 8, 2), COLOR_TEXT);

    if (w->terminal) {
        draw_terminal(w);
        return;
    }
    /* After a change of size, the picture can be too large or too small */
    screen.clip = rect_overlap(all, window_content(w));
    if (w->content.width < w->width || w->content.height < w->height) {
        draw_rect(&screen, window_content(w), COLOR_FRAME);
    }
    draw_surface(&screen, w->x, w->y, &w->content);
    screen.clip = all;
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
        draw_button(launcher_button(i), launchers[i].label, i == 0 ? COLOR_ACTIVE : COLOR_BUTTON);
    }
    for (const window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
        if (!w->used || w->closed) continue;
        draw_button(window_button(w), w->title, w == window_front() ? COLOR_ACTIVE
                                                : w->minimized ? COLOR_BUTTON : COLOR_INACTIVE);
    }
    draw_text(&screen, clock_area().x + GAP, bar().y + 8, clock_text, COLOR_TEXT);
}

/* What the Start menu offers above "Restart" and "Power off" */
static const struct {
    const char *label, *program;         /* "" = a new terminal */
} start_items[] = {
    {"Terminal", ""},
    {"Files", "files"},
    {"Notepad", "notepad"},
    {"Paint", "paint"},
    {"Pictures", "pictures"},
    {"Calculator", "calculator"},
    {"Clock", "clock"},
    {"Snake", "snake"},
    {"Settings", "settings"},
    {"Search files", "files -search"},
    {"Trash", "files /trash"},
};
#define START_ITEMS ((int)(sizeof(start_items) / sizeof(start_items[0])))

/* The Start menu, or the one after a right click on the background, an icon or a
 * terminal. START_ITEMS ids from MENU_START on are for the table above. */
static menu_t    menu;
static window_t *menu_window = 0;        /* the terminal it belongs to, or NULL */
enum { MENU_TERMINAL, MENU_FILES, MENU_SEARCH, MENU_TRASH, MENU_SETTINGS, MENU_DESKTOP,
       MENU_ARRANGE, MENU_UNDO, MENU_REDO, MENU_NO_PICTURE, MENU_OPEN, MENU_SHOW, MENU_RENAME, MENU_DELETE, MENU_PROPERTIES,
       MENU_COPY, MENU_PASTE, MENU_CLOSE, MENU_RESTART, MENU_POWER_OFF, MENU_RESTART_NOW,
       MENU_POWER_OFF_NOW, MENU_UNSAVED, MENU_CLOSE_NOW, MENU_CANCEL, MENU_START };

/* Where the icons are */
static rect_t icon_area(void) { return rect(0, 8, screen.width, bar().y - 8); }

/* Files or an icon are being dragged: a label at the pointer */
static int carrying = 0;
static int copying = 0;                  /* because Ctrl is held down */
#define COPY_LABEL "Copy: "

static rect_t label_area(void) {
    int width = (int)strlen(drag_label()) * FONT_WIDTH + 16;
    if (copying) width += (int)strlen(COPY_LABEL) * FONT_WIDTH;
    int x = mouse_x + 14;
    if (x + width > screen.width) x = screen.width - width;
    return rect(x, mouse_y + 12, width, 22);
}

static void draw_label(void) {
    if (!carrying) return;
    draw_rect(&screen, label_area(), COLOR_BAR);
    draw_border(&screen, label_area(), COLOR_DIM);
    int x = label_area().x + 8, y = label_area().y + 3;
    if (copying) {
        draw_text(&screen, x, y, COPY_LABEL, COLOR_TEXT);
        x += (int)strlen(COPY_LABEL) * FONT_WIDTH;
    }
    draw_text(&screen, x, y, drag_label(), COLOR_TEXT);
}

/* Ctrl may be pressed or released at any time */
static void update_copying(void) {
    int now = carrying && drag_paths()[0] && (keyboard_modifiers() & MOD_CTRL);
    if (now == copying) return;
    desktop_redraw(label_area());
    copying = now;
    desktop_redraw(label_area());
}

/* The user draws a frame on the background to select icons */
static int framing = 0;
static int frame_x, frame_y;             /* where that started */

static rect_t frame(void) {
    int x = mouse_x < frame_x ? mouse_x : frame_x, y = mouse_y < frame_y ? mouse_y : frame_y;
    return rect(x, y, mouse_x + frame_x - 2 * x + 1, mouse_y + frame_y - 2 * y + 1);
}

/* Everything but the pointer */
static void compose(rect_t area) {
    screen.clip = area;

    /* Nothing behind a window that covers the whole area can be seen */
    int first = window_count - 1;
    while (first >= 0 && !rect_covers(window_frame(window_stack[first]), area)) first--;
    if (first < 0) {
        draw_background();
        icons_draw(&screen, icon_area());
        if (framing) draw_border(&screen, frame(), COLOR_TEXT);
        first = 0;
    }
    for (int i = first; i < window_count; i++) draw_window(window_stack[i]);

    draw_taskbar();
    if (notice_text[0]) {
        draw_rect(&screen, notice_area(), COLOR_CLOSE);
        draw_text(&screen, notice_area().x + 12, notice_area().y + 8, notice_text, COLOR_TEXT);
    }
    menu_draw(&screen, &menu);
    draw_label();
}

static void draw_part(rect_t area) {
    compose(area);
    draw_pointer();
    screen.clip = rect(0, 0, screen.width, screen.height);
    gfx_show(&screen, area, 0, 0);
}

/* The program that asks for it runs now, so the desktop is not drawing */
int desktop_screenshot(uint32_t *pixels) {
    rect_t all = rect(0, 0, screen.width, screen.height);
    if (!running) return ERR_NO_GRAPHICS;
    compose(all);
    memcpy(pixels, screen.pixels, (size_t)(screen.width * screen.height) * sizeof(uint32_t));
    desktop_redraw(all);                     /* with the pointer */
    return 0;
}

static void draw_changes(void) {
    for (int i = 0; i < window_count; i++) {
        const window_t *w = window_stack[i];
        terminal_t *t = w->terminal;
        if (!t || t->dirty_last < t->dirty_first) continue;
        desktop_redraw(rect(w->x, w->y + t->dirty_first * FONT_HEIGHT, w->width,
                            (t->dirty_last - t->dirty_first + 1) * FONT_HEIGHT));
        t->dirty_first = TERMINAL_MAX_ROWS;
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
    window_t *w = window_new("Terminal", t->cols * FONT_WIDTH, t->rows * FONT_HEIGHT);
    if (!w) return ERR_TOO_MANY;
    w->terminal   = t;
    w->min_width  = TERMINAL_MIN_COLS * FONT_WIDTH;
    w->min_height = TERMINAL_MIN_ROWS * FONT_HEIGHT;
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

/* Undo and redo are programs. They run one after another, because each needs what the
 * one before it has done. */
static int  undo_task = 0;               /* the one that is running */
static char undo_waiting[8] = "";        /* 'z' = undo, 'y' = redo */

static void next_undo(void) {
    if (undo_task || !undo_waiting[0]) return;
    int id = program_start_builtin(undo_waiting[0] == 'z' ? "undo -desktop" : "redo -desktop");
    for (char *p = undo_waiting; (*p = p[1]) != '\0'; p++) { }
    if (id > 0) undo_task = id;
    else desktop_notice("Undo is not possible now.");
}

static void ask_undo(char key) {
    char more[2] = {key, '\0'};
    if (strlen(undo_waiting) + 1 < sizeof(undo_waiting)) strcat(undo_waiting, more);
    next_undo();
}

/* Release programs that nobody else waits for, and replace lost shells */
static void collect_tasks(void) {
    task_result_t result;
    int id;
    while ((id = task_collect(&result)) > 0) {
        if (id == undo_task) undo_task = 0;
        for (window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
            if (!w->used || w->closed || !w->terminal || w->terminal->shell != id) continue;
            w->terminal->shell = 0;
            int unsaved = task_with_unsaved(w->terminal);
            if (result.end == TASK_FINISHED && !unsaved) {
                close_terminal(w);
            } else {
                if (result.end == TASK_FINISHED) {
                    print_in(w->terminal, task_name(unsaved));
                    print_in(w->terminal, " has unsaved work, so this terminal stays open.");
                }
                print_in(w->terminal, "\nStarting a new shell.\n");
                w->restart_at = (timer_get_ticks() + RESTART_TICKS) | 1;
            }
        }
    }
    next_undo();
}

/* "" = a new terminal */
static void launch(const char *program) {
    int result = program[0] ? program_start_builtin(program) : desktop_open_terminal("");
    if (result == ERR_NO_MEMORY) desktop_notice("Not enough memory.");
    else if (result < 0) desktop_notice("Too many programs are running.");
}

/* --------------------------------------------------------------------------
 * Keys and clicks
 * -------------------------------------------------------------------------- */
static window_t *dragged = 0;            /* its title bar is held */
static window_t *grabbed = 0;            /* its content is held */
static window_t *closing = 0;            /* its close button is held */
static window_t *minimizing = 0;         /* its minimize button is held */
static window_t *resized = 0;            /* its border is held, at `sides` */
static int drag_x, drag_y;               /* from the pointer to the window */
static int drag_width, drag_height;      /* the size if the pointer were at 0, 0 */
static int button = 0, right_button = 0;

static int       last_icon = -1;         /* clicked before, for double clicks */
/* The selected icon is held, but not dragged yet: releasing the button now selects
 * only this one, does nothing, or takes it out */
static enum { NOT_HELD, SELECT_ONE, KEEP, TAKE_OUT } icon_held = NOT_HELD;
static int       icon_carried = 0;       /* `carrying` icons, not files of a program */
static int       held_x, held_y;         /* where the button went down */
static window_t *hovered = 0;            /* the window that files are dragged over */
static window_t *released = 0;           /* the last one that was `grabbed`, */
static int       released_x, released_y; /* where the button went up, */
static int       released_modifiers;     /* and what was held then */
static int       drag_wanted = 0;        /* a program has called drag_request() */

void desktop_drag_requested(void) {
    drag_wanted = 1;
    set_changed();
}

void desktop_forget(const void *window) {
    if (dragged == window) dragged = 0;
    if (grabbed == window) grabbed = 0;
    if (closing == window) closing = 0;
    if (minimizing == window) minimizing = 0;
    if (resized == window) resized = 0;
    if (hovered == window) hovered = 0;
    if (released == window) released = 0;
    if (menu.open && menu_window == window) {
        desktop_redraw(menu_area(&menu));
        menu.open = 0;
    }
}

/* The sides of the window at the pointer that can be dragged there */
static int sides_here(void) {
    const window_t *w = window_at(mouse_x, mouse_y);
    if (!w || !w->min_width || rect_has(bar(), mouse_x, mouse_y)) return 0;
    int from_left = mouse_x - w->x, from_right = w->x + w->width - 1 - mouse_x;
    int from_bottom = w->y + w->height - 1 - mouse_y;
    int found = (from_left < 0 ? SIDE_LEFT : 0) | (from_right < 0 ? SIDE_RIGHT : 0) |
                (from_bottom < 0 ? SIDE_BOTTOM : 0);
    if (!found) return 0;
    if (from_bottom < CORNER) found |= SIDE_BOTTOM;           /* near a corner: both */
    if ((found & SIDE_BOTTOM) && from_left < CORNER)  found |= SIDE_LEFT;
    if ((found & SIDE_BOTTOM) && from_right < CORNER) found |= SIDE_RIGHT;
    return found;
}

/* The pointer shows them */
static void update_sides(void) {
    desktop_redraw(pointer_area());
    sides = sides_here();
    desktop_redraw(pointer_area());
}

static void drag_border(void) {
    int dx = sides & SIDE_LEFT ? -mouse_x : sides & SIDE_RIGHT ? mouse_x : 0;
    int dy = sides & SIDE_BOTTOM ? mouse_y : 0;
    window_resize(resized, drag_width + dx, drag_height + dy, sides & SIDE_LEFT);
}

static int within(int value, int size) {
    if (value < 0) return 0;
    return value < size ? value : size - 1;
}

/* The task that the user is asked about */
static int unsaved_task = 0;

/* Its own window, or else its terminal */
static window_t *unsaved_window(void) {
    window_t *found = 0;
    for (window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
        if (!w->used || w->closed) continue;
        if (w->owner == unsaved_task) found = w;
        else if (!found && w->terminal && w->terminal == task_terminal_of(unsaved_task)) found = w;
    }
    return found;
}

/* If a program has unsaved work, name it. `terminal` as in task_with_unsaved(). */
static int warn_about_unsaved(const terminal_t *terminal) {
    char text[TASK_NAME_MAX + 24];
    unsaved_task = task_with_unsaved(terminal);
    if (!unsaved_task) return 0;
    strcpy(text, task_name(unsaved_task));
    strcat(text, " has unsaved work.");
    desktop_notice(text);
    return 1;
}

/* All programs in the terminal end with it */
static void ask_to_close_terminal(window_t *w) {
    if (!warn_about_unsaved(w->terminal)) {
        close_terminal(w);
        return;
    }
    rect_t from = window_close_button(w);
    menu_clear(&menu);
    if (unsaved_window() != w) menu_add(&menu, "Show unsaved work", MENU_UNSAVED);
    menu_add(&menu, "Close, do not save", MENU_CLOSE_NOW);
    menu_add(&menu, "Cancel", MENU_CANCEL);
    menu_window = w;
    menu_open(&menu, from.x, from.y + from.height, rect(0, 0, screen.width, bar().y));
    desktop_redraw(menu_area(&menu));
}

static void ask_to_close(window_t *w) {
    if (w->terminal) ask_to_close_terminal(w);
    else if (w->close_wanted) task_kill(w->owner);     /* it does not listen */
    else window_send(w, EVENT_CLOSE, 0, 0, 0, 0);
}

static void send_mouse(window_t *w, int type, int wheel, int modifiers) {
    window_send(w, type, mouse_x - w->x, mouse_y - w->y, wheel, modifiers);
}

static void show_menu(window_t *w) {
    menu_window = w;
    menu_open(&menu, mouse_x, mouse_y, rect(0, 0, screen.width, bar().y));
    desktop_redraw(menu_area(&menu));
}

static void select_icon(int index) {
    icons_select(index);
    desktop_redraw(icon_area());
}

static void open_icon(int show) {
    char command[ICON_COMMAND_MAX];
    if (icons_selected() < 0) return;          /* the file is gone meanwhile */
    icons_command(icons_selected(), show, command);
    launch(command);
}

/* --------------------------------------------------------------------------
 * Dragging files and icons
 * -------------------------------------------------------------------------- */

/* The window of a program whose content is at this point, or NULL */
static window_t *program_at(int x, int y) {
    if (rect_has(bar(), x, y)) return 0;
    window_t *w = window_at(x, y);
    return w && w->owner && rect_has(window_content(w), x, y) ? w : 0;
}

static int is_background(int x, int y) {
    return !rect_has(bar(), x, y) && !window_at(x, y);
}

/* The icon of a directory or the trash at a point, or -1. An icon cannot be
 * dropped on itself. */
static int directory_at(int x, int y) {
    if (!is_background(x, y) || !drag_paths()[0]) return -1;
    int icon = icons_at(icon_area(), x, y);
    if (icon < 0 || !icons_directory(icon)) return -1;
    return icon_carried && icons_is_marked(icon) ? -1 : icon;
}

/* The pointer has moved: tell the window below it, or mark the icon there */
static void hover(void) {
    static int marked = -1;
    window_t *w = carrying && drag_paths()[0] ? program_at(mouse_x, mouse_y) : 0;
    if (hovered && hovered != w) window_send(hovered, EVENT_DRAG, -1, -1, 0, 0);
    hovered = w;
    if (w) send_mouse(w, EVENT_DRAG, 0, 0);

    int icon = carrying ? directory_at(mouse_x, mouse_y) : -1;
    icons_set_target(icon);
    if (icon != marked) desktop_redraw(icon_area());
    marked = icon;
}

static void start_carrying(int icon) {
    icon_held    = NOT_HELD;
    icon_carried = icon;
    carrying     = 1;
    desktop_redraw(label_area());
    hover();
}

static void stop_carrying(void) {
    if (!carrying) return;
    desktop_redraw(label_area());
    carrying = copying = 0;
    hover();
}

/* Programs do the work, because they may have to wait for the disk */
static void drop_at(int x, int y, int modifiers) {
    int copy = (modifiers & MOD_CTRL) && drag_paths()[0];
    window_t *w = drag_paths()[0] ? program_at(x, y) : 0;
    if (w) {
        window_raise(w);
        window_send(w, EVENT_DROP, x - w->x, y - w->y, 0, modifiers);
        return;
    }
    if (!is_background(x, y)) return;
    int icon = directory_at(x, y);
    if (icon >= 0) {
        char command[ICON_COMMAND_MAX + 8];
        strcpy(command, copy ? "drop -copy " : "drop ");
        strcat(command, icons_directory(icon));
        launch(command);
    } else if (icon_carried && copy) {
        launch("drop -copy " DESKTOP_DIRECTORY);
    } else if (icon_carried) {
        icons_put(icon_area(), x, y);
        desktop_redraw(icon_area());
    } else {
        /* The first file gets its icon here, the others where there is room */
        char path[PATH_MAX], first[PATH_MAX], parent[PATH_MAX];
        const char *end = strchr(drag_paths(), '\t');
        size_t length = end ? (size_t)(end - drag_paths()) : strlen(drag_paths());
        if (length >= PATH_MAX) return;
        memcpy(first, drag_paths(), length);
        first[length] = '\0';
        if (first[0] == '/' && path_resolve(DESKTOP_DIRECTORY, path_split(first, parent), path) == 0 &&
            !(copy && strcmp(first, path) == 0)) {            /* its copy has another name */
            icons_expect(icon_area(), x, y, path);
            desktop_redraw(icon_area());
        }
        launch(copy ? "drop -copy " DESKTOP_DIRECTORY : "drop " DESKTOP_DIRECTORY);
    }
}

/* If the button is up again already, the files were dropped there */
static void start_wanted_drag(void) {
    drag_wanted = 0;
    int task = drag_accept();
    if (!task) return;
    icon_carried = 0;
    if (grabbed && grabbed->owner == task) start_carrying(0);
    else if (!button && released && released->owner == task) drop_at(released_x, released_y, released_modifiers);
    released = 0;
}

/* "3 items" */
static void describe_icons(char *text) {
    itoa(icons_marked_count(), text, 10);
    strcat(text, " items");
}

static void drag_icon(void) {
    int dx = mouse_x - held_x, dy = mouse_y - held_y, icon = icons_selected();
    char label[24];
    if (dx * dx + dy * dy <= DRAG_DISTANCE * DRAG_DISTANCE) return;
    icon_held = NOT_HELD;
    last_icon = -1;                            /* this was no click */
    if (icon < 0) return;
    describe_icons(label);
    if (drag_set(icons_marked_paths(), icons_marked_count() > 1 ? label : icons_name(icon)) == 0) {
        start_carrying(1);
    }
}

static void press_icon(int modifiers) {
    static uint32_t last_time = 0;
    int icon = icons_at(icon_area(), mouse_x, mouse_y), ctrl = modifiers & MOD_CTRL;
    held_x = mouse_x;
    held_y = mouse_y;
    if (icon < 0) {
        if (!ctrl) select_icon(-1);
        icons_frame_start();
        framing   = 1;
        frame_x   = mouse_x;
        frame_y   = mouse_y;
        last_icon = -1;
        return;
    }
    if (ctrl) icon_held = icons_is_marked(icon) ? TAKE_OUT : KEEP;
    else icon_held = SELECT_ONE;
    /* Several could be dragged, so they stay selected until the button is up */
    if (ctrl || icons_is_marked(icon)) icons_mark(icon, 1);
    else icons_select(icon);
    desktop_redraw(icon_area());

    if (!ctrl && icon == last_icon && timer_get_ticks() - last_time < DOUBLE_TICKS) {
        select_icon(icon);
        open_icon(0);
        icon_held = NOT_HELD;
        icon = -1;                             /* a third click starts anew */
    }
    last_icon = ctrl ? -1 : icon;
    last_time = timer_get_ticks();
}

static void release_icon(void) {
    int icon = icons_selected();
    if (icon >= 0 && icon_held == SELECT_ONE) select_icon(icon);
    if (icon >= 0 && icon_held == TAKE_OUT) {
        icons_mark(icon, 0);
        desktop_redraw(icon_area());
    }
    icon_held = NOT_HELD;
    if (framing) desktop_redraw(frame());
    framing = 0;
}

static void change_frame(rect_t old) {
    desktop_redraw(rect_around(old, frame()));
    if (icons_frame(icon_area(), frame())) desktop_redraw(icon_area());
}

static void open_terminal_menu(window_t *w) {
    menu_clear(&menu);
    if (w->terminal->selected) menu_add(&menu, "Copy", MENU_COPY);
    if (clipboard_length()) menu_add(&menu, "Paste", MENU_PASTE);
    menu_add(&menu, "New terminal", MENU_TERMINAL);
    menu_add(&menu, "Close", MENU_CLOSE);
    show_menu(w);
}

static void open_icon_menu(int icon) {
    menu_clear(&menu);
    if (icons_is_marked(icon) && icons_marked_count() > 1 && icons_marked_paths()[0]) {
        menu_add(&menu, "Delete", MENU_DELETE);
        menu_add(&menu, "Properties", MENU_PROPERTIES);
        show_menu(0);
        return;
    }
    select_icon(icon);
    menu_add(&menu, "Open", MENU_OPEN);
    if (icons_path(icon)) {
        menu_add(&menu, "Show in folder", MENU_SHOW);
        menu_add(&menu, "Rename", MENU_RENAME);
        menu_add(&menu, "Delete", MENU_DELETE);
        menu_add(&menu, "Properties", MENU_PROPERTIES);
    }
    show_menu(0);
}

static void open_menu(void) {
    select_icon(-1);
    menu_clear(&menu);
    menu_add(&menu, "New terminal", MENU_TERMINAL);
    menu_add(&menu, "Files", MENU_FILES);
    menu_add(&menu, "Search files", MENU_SEARCH);
    menu_add(&menu, "Trash", MENU_TRASH);
    menu_add(&menu, "Settings", MENU_SETTINGS);
    menu_add(&menu, "Desktop folder", MENU_DESKTOP);
    if (undo_count(0)) menu_add(&menu, "Undo", MENU_UNDO);
    if (undo_count(1)) menu_add(&menu, "Redo", MENU_REDO);
    menu_add(&menu, "Arrange icons", MENU_ARRANGE);
    if (wallpaper_on) menu_add(&menu, "Remove picture", MENU_NO_PICTURE);
    show_menu(0);
}

static void show_above_start(void) {
    menu_window = 0;
    menu_open(&menu, launcher_button(0).x, bar().y, rect(0, 0, screen.width, bar().y));
    desktop_redraw(menu_area(&menu));
}

static void open_start_menu(void) {
    menu_clear(&menu);
    for (int i = 0; i < START_ITEMS; i++) menu_add(&menu, start_items[i].label, MENU_START + i);
    menu_add(&menu, "Restart", MENU_RESTART);
    menu_add(&menu, "Power off", MENU_POWER_OFF);
    show_above_start();
}

/* One click is not enough, and work that is not saved must not get lost */
static void ask_first(int restart) {
    menu_clear(&menu);
    if (warn_about_unsaved(0)) {
        menu_add(&menu, "Show unsaved work", MENU_UNSAVED);
        menu_add(&menu, restart ? "Restart, do not save" : "Power off, do not save",
                 restart ? MENU_RESTART_NOW : MENU_POWER_OFF_NOW);
    } else {
        menu_add(&menu, restart ? "Restart now" : "Power off now",
                 restart ? MENU_RESTART_NOW : MENU_POWER_OFF_NOW);
    }
    menu_add(&menu, "Cancel", MENU_CANCEL);
    show_above_start();
}

static void delete_icons(void) {
    const char *paths = icons_marked_paths();
    if (paths[0] && drag_set(paths, "") == 0) launch("drop /trash");
}

static void show_properties(void) {
    const char *paths = icons_marked_paths();
    if (paths[0] && drag_set(paths, "") == 0) launch("info -dragged");
}

static void choose(int id) {
    if (id >= MENU_START) {
        launch(start_items[id - MENU_START].program);
        return;
    }
    switch (id) {
        case MENU_TERMINAL:   launch("");               break;
        case MENU_FILES:      launch("files");         break;
        case MENU_SEARCH:     launch("files -search"); break;
        case MENU_TRASH:      launch("files /trash");  break;
        case MENU_SETTINGS:   launch("settings");      break;
        case MENU_DESKTOP:    launch("files " DESKTOP_DIRECTORY);    break;
        case MENU_UNDO:       ask_undo('z');  break;
        case MENU_REDO:       ask_undo('y');  break;
        case MENU_ARRANGE:    icons_arrange();         break;
        case MENU_RENAME:
            icons_rename();
            desktop_redraw(icon_area());
            break;
        case MENU_DELETE:     delete_icons();          break;
        case MENU_PROPERTIES: show_properties();       break;
        case MENU_RESTART:    ask_first(1);            break;
        case MENU_POWER_OFF:  ask_first(0);            break;
        case MENU_UNSAVED:
            if (unsaved_window()) window_raise(unsaved_window());
            break;
        case MENU_RESTART_NOW: case MENU_POWER_OFF_NOW:
            if (fs_lock() < 0) break;                  /* not halfway a write */
            if (id == MENU_RESTART_NOW) power_restart();
            power_off();
        case MENU_NO_PICTURE: launch("wallpaper off"); break;
        case MENU_OPEN:       open_icon(0);            break;
        case MENU_SHOW:       open_icon(1);            break;
        case MENU_COPY:       terminal_copy(menu_window->terminal);  break;
        case MENU_PASTE:      terminal_paste(menu_window->terminal); break;
        case MENU_CLOSE:      ask_to_close(menu_window);             break;
        case MENU_CLOSE_NOW:  close_terminal(menu_window);           break;
    }
}

/* Dragging in a terminal selects text. Above or below it, scroll. */
static void select_text(const window_t *w, int start) {
    terminal_t *t = w->terminal;
    int row = (mouse_y - w->y) / FONT_HEIGHT, col = (mouse_x - w->x) / FONT_WIDTH;
    if (start) {
        terminal_select_from(t, row, col);
        set_changed();
        return;
    }
    if (mouse_y < w->y) terminal_scroll(t, 1);
    if (row >= t->rows) terminal_scroll(t, -1);
    terminal_select_to(t, within(row, t->rows), within(col, t->cols));
    set_changed();
}

static void handle_key(char key, int modifiers) {
    if (key == KEY_PRINT) {                    /* an open menu stays, to be in the picture */
        launch("screenshot");
        return;
    }
    if (menu.open && !(modifiers & MOD_ALT)) {
        desktop_redraw(menu_area(&menu));
        if (key == KEY_START) menu.open = 0;
        else choose(menu_key(&menu, key));
        return;
    }
    if (key == KEY_START) {
        icons_rename_stop();
        open_start_menu();
        return;
    }
    if (carrying) {
        if (key == KEY_ESC) stop_carrying();
        return;
    }
    if (icons_is_renaming() && !(modifiers & (MOD_ALT | MOD_CTRL))) {
        icons_rename_key((uint8_t)key);
        desktop_redraw(icon_area());
        return;
    }
    if (!window_front() && !(modifiers & MOD_ALT)) {
        if ((modifiers & MOD_CTRL) && (key == 'z' || key == 'y')) {
            ask_undo((char)key);
            return;
        }
        if ((modifiers & MOD_CTRL) && key == 'i' && icons_marked_paths()[0]) {
            show_properties();
            return;
        }
        window_come_back();                    /* all other keys are for a window */
    }
    window_t *front = window_front();
    if (!front) {
        if (key == KEY_TAB) window_come_back();
        return;
    }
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
        if (!rect_has(launcher_button(i), mouse_x, mouse_y)) continue;
        if (launchers[i].program) launch(launchers[i].program);
        else open_start_menu();
    }
    for (window_t *w = window_slots; w < window_slots + WINDOW_MAX; w++) {
        if (!w->used || w->closed || !rect_has(window_button(w), mouse_x, mouse_y)) continue;
        if (w == window_front()) window_minimize(w);
        else window_raise(w);
        return;
    }
}

static void press(int modifiers) {
    released = 0;
    if (icons_is_renaming()) select_icon(-1);
    if (menu.open) {
        desktop_redraw(menu_area(&menu));
        choose(menu_click(&menu, mouse_x, mouse_y));
        return;
    }
    if (rect_has(bar(), mouse_x, mouse_y)) {
        press_taskbar();
        return;
    }
    window_t *w = window_at(mouse_x, mouse_y);
    if (!w) {
        window_leave();
        press_icon(modifiers);
        return;
    }
    window_raise(w);
    update_sides();
    if (rect_has(window_close_button(w), mouse_x, mouse_y)) {
        closing = w;
    } else if (rect_has(window_minimize_button(w), mouse_x, mouse_y)) {
        minimizing = w;
    } else if (rect_has(window_content(w), mouse_x, mouse_y)) {
        grabbed = w;
        if (w->terminal) select_text(w, 1);
        else send_mouse(w, EVENT_MOUSE_DOWN, 0, modifiers);
    } else if (sides) {
        resized     = w;
        drag_width  = w->width + (sides & SIDE_LEFT ? mouse_x : -mouse_x);
        drag_height = w->height - mouse_y;
        if (!(sides & (SIDE_LEFT | SIDE_RIGHT))) drag_width = w->width;
        if (!(sides & SIDE_BOTTOM)) drag_height = w->height;
    } else {
        dragged = w;
        drag_x  = w->x - mouse_x;
        drag_y  = w->y - mouse_y;
    }
}

static void press_right(int modifiers) {
    if (menu.open) {
        desktop_redraw(menu_area(&menu));
        menu.open = 0;
    }
    if (button || rect_has(bar(), mouse_x, mouse_y)) return;
    window_t *w = window_at(mouse_x, mouse_y);
    if (!w) {
        window_leave();
        int icon = icons_at(icon_area(), mouse_x, mouse_y);
        if (icon >= 0) open_icon_menu(icon);
        else open_menu();
        return;
    }
    window_raise(w);
    update_sides();
    if (!rect_has(window_content(w), mouse_x, mouse_y)) return;
    if (w->terminal) open_terminal_menu(w);
    else send_mouse(w, EVENT_RIGHT_DOWN, 0, modifiers);
}

static void release(int modifiers) {
    if (carrying) {
        stop_carrying();
        drop_at(mouse_x, mouse_y, modifiers);
    }
    release_icon();
    released   = grabbed;
    released_x = mouse_x;
    released_y = mouse_y;
    released_modifiers = modifiers;
    if (grabbed) send_mouse(grabbed, EVENT_MOUSE_UP, 0, 0);
    if (closing && rect_has(window_close_button(closing), mouse_x, mouse_y)) ask_to_close(closing);
    if (minimizing && rect_has(window_minimize_button(minimizing), mouse_x, mouse_y)) {
        window_minimize(minimizing);
    }
    dragged = grabbed = closing = minimizing = resized = 0;
    update_sides();
}

static void handle_mouse(int dx, int dy, int wheel, int buttons, int modifiers) {
    if (dx || dy) {
        desktop_redraw(pointer_area());
        if (carrying) desktop_redraw(label_area());
        rect_t old_frame = frame();
        mouse_x = within(mouse_x + dx, screen.width);
        mouse_y = within(mouse_y + dy, screen.height);
        if (!button) sides = sides_here();
        desktop_redraw(pointer_area());

        window_t *w = grabbed ? grabbed : window_at(mouse_x, mouse_y);
        if (menu.open) {
            if (menu_move(&menu, mouse_x, mouse_y)) desktop_redraw(menu_area(&menu));
        } else if (carrying) {
            desktop_redraw(label_area());
            hover();
        } else if (icon_held) drag_icon();
        else if (framing) change_frame(old_frame);
        else if (dragged) window_move(dragged, mouse_x + drag_x, mouse_y + drag_y);
        else if (resized) drag_border();
        else if (grabbed && grabbed->terminal) select_text(grabbed, 0);
        else if (w && (grabbed || rect_has(window_content(w), mouse_x, mouse_y))) {
            send_mouse(w, EVENT_MOUSE_MOVE, 0, 0);
        }
    }
    if ((buttons & MOUSE_LEFT) != button) {
        button = buttons & MOUSE_LEFT;
        if (button) press(modifiers); else release(modifiers);
    }
    if ((buttons & MOUSE_RIGHT) != right_button) {
        right_button = buttons & MOUSE_RIGHT;
        if (right_button) press_right(modifiers);
    }
    window_t *under = wheel ? window_at(mouse_x, mouse_y) : 0;
    if (under && under->terminal) terminal_scroll(under->terminal, -wheel * SCROLL_LINES);
    else if (under) send_mouse(under, EVENT_SCROLL, wheel, 0);
}

/* --------------------------------------------------------------------------
 * Input queue, filled by interrupts
 * -------------------------------------------------------------------------- */
typedef struct {
    int is_key;
    int key, modifiers;
    int dx, dy, wheel, buttons;
    int button_changed;                  /* after the movement */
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
        input_t i = {1, key, modifiers, 0, 0, 0, 0, 0};
        add_input(&i);
    } else if (!(modifiers & MOD_ALT)) {
        terminal_key(&boot_terminal, key, modifiers);
    }
}

void desktop_mouse(int dx, int dy, int wheel, int buttons) {
    if (!running) {
        if (wheel) terminal_scroll(&boot_terminal, -wheel * SCROLL_LINES);
        return;
    }
    static int last_buttons = 0;
    int button_changed = buttons != last_buttons;
    last_buttons = buttons;

    /* Movements in a row become one, but not those before and after a click:
     * it has to stay where it was made */
    input_t *last = &input[(input_head - 1) % INPUT_QUEUE];
    if (input_head != input_tail && !last->is_key && !last->button_changed && !button_changed) {
        last->dx    += dx;
        last->dy    += dy;
        last->wheel += wheel;
        return;
    }
    input_t i = {0, 0, keyboard_modifiers(), dx, dy, wheel, buttons, button_changed};
    add_input(&i);
}

/* Returns 1 if there was any */
static int handle_input(void) {
    int any = 0;
    for (;;) {
        uint32_t flags = interrupts_off();
        input_t  i = {0};
        int found = input_head != input_tail;
        if (found) i = input[input_tail++ % INPUT_QUEUE];
        interrupts_restore(flags);
        if (!found) return any;
        any = 1;
        if (i.is_key) handle_key((char)i.key, i.modifiers);
        else handle_mouse(i.dx, i.dy, i.wheel, i.buttons, i.modifiers);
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

    if (fs_size(WALLPAPER_FILE) > 0) program_start_builtin("wallpaper");

    uint32_t last_frame = 0, last_second = 0;
    while (running) {
        int input_handled = handle_input();
        if (drag_wanted) start_wanted_drag();
        update_copying();
        collect_tasks();
        look_after_terminals();
        release_wallpaper();
        if (icons_update(icon_area())) desktop_redraw(icon_area());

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
            task_wait_until(&wake_up, idle ? now + TIMER_HZ / (carrying ? 20 : 4) : last_frame + FRAME_TICKS);
            idle = 0;
        }
        interrupts_restore(flags);
    }
}
