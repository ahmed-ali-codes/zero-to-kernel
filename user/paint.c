/* ============================================================================
 * paint [file] — draw pictures
 *
 * Every change is drawn at once. When the mouse button is released, keep()
 * stores the pixels that were there before, so that it can be undone.
 *
 * Keys: Ctrl+N new, O open, S save, Z undo, Y redo. A letter chooses a tool
 * (see `tools`), + and - the size. The arrow keys move a large picture.
 * ============================================================================ */

#include "window.h"
#include "picture.h"

#define WIDTH        window.surface.width
#define HEIGHT       window.surface.height
#define TOOLBAR      32
#define STATUS       24
#define PANEL        88                       /* on the left, with the tools */
#define MARGIN       6                        /* around the picture */
#define SIDE_MAX     8000                     /* longer pictures are refused */
#define SCROLL_STEP  48
#define UNDO_MAX     100
#define UNDO_PIXELS  4000000                  /* in all of them together */

#define PAPER        0xFFFFFF
#define BAR          0x2A333F
#define PANEL_COLOR  0x222A34
#define DESK         0x56616F
#define QUESTION     0x8A3B12
#define WHITE        0xFFFFFF

static window_t  window;
static surface_t canvas;                      /* the picture; its clip is all of it */
static uint32_t *before = NULL;               /* the same without the current change */
static int       left = 0, top = 0;           /* first pixel that can be seen */

static char name[PATH_MAX] = "";              /* "" = not saved yet */
static char suggestion[PATH_MAX] = "";        /* a name for it */
static char message[160] = "";

/* --------------------------------------------------------------------------
 * Tools and colours
 * -------------------------------------------------------------------------- */
enum { PENCIL, LINE, BOX, OVAL, FILL, ERASER, PICK, TOOLS };
static const struct { const char *label; char key; } tools[TOOLS] = {
    {"Pencil", 'p'}, {"Line", 'l'}, {"Box", 'b'}, {"Oval", 'o'},
    {"Fill", 'f'}, {"Eraser", 'e'}, {"Pick", 'i'},
};
static int tool = PENCIL;
static int solid = 0;                         /* boxes and ovals */

static const int sizes[] = {1, 3, 6, 12, 24};
#define SIZES ((int)(sizeof(sizes) / sizeof(sizes[0])))
static int size_index = 1;

static const uint32_t colors[] = {
    0x000000, 0x4A4A4A, 0x9A9A9A, 0xFFFFFF, 0x8B1A1A, 0xE03131, 0xF08C00, 0xFFD43B,
    0x5C3A1E, 0xA9744F, 0x2B8A3E, 0x8CE99A, 0x0B7285, 0x3BC9DB, 0x1C4FA0, 0x4DABF7,
    0x5F3DC4, 0xB197FC, 0xC2255C, 0xFAA2C1,
};
#define COLORS ((int)(sizeof(colors) / sizeof(colors[0])))
static uint32_t color = 0x000000;

/* --------------------------------------------------------------------------
 * Places in the window
 * -------------------------------------------------------------------------- */
enum { NEW, OPEN, SAVE, SAVE_AS, UNDO, REDO, BUTTONS, QUIT };
static const char *const labels[BUTTONS] = {"New", "Open", "Save", "Save as", "Undo", "Redo"};

static rect_t button(int index) {
    int x = 6;
    for (int i = 0; i < index; i++) x += (int)strlen(labels[i]) * FONT_WIDTH + 18;
    return rect(x, 5, (int)strlen(labels[index]) * FONT_WIDTH + 14, TOOLBAR - 10);
}

static rect_t tool_button(int index)  { return rect(6, TOOLBAR + 6 + index * 26, PANEL - 12, 23); }
static rect_t solid_button(void)      { return tool_button(TOOLS); }
static rect_t size_button(int index)  { return rect(6 + index * 16, TOOLBAR + 220, 14, 26); }
static rect_t color_button(int index) {
    return rect(6 + index % 4 * 20, TOOLBAR + 256 + index / 4 * 20, 17, 17);
}
static rect_t color_shown(void)       { return rect(6, TOOLBAR + 362, 77, 18); }
static rect_t view(void)              { return rect(PANEL, TOOLBAR, WIDTH - PANEL, HEIGHT - TOOLBAR - STATUS); }

/* Where pixel (0, 0) of the picture is in the window */
static int canvas_x(void) { return PANEL + MARGIN - left; }
static int canvas_y(void) { return TOOLBAR + MARGIN - top; }

static int within(int position, int size, int room) {
    int most = size + 2 * MARGIN - room;
    if (position > most) position = most;
    return position < 0 ? 0 : position;
}

static void scroll(int x, int y) {
    left = within(x, canvas.width, view().width);
    top  = within(y, canvas.height, view().height);
}

/* --------------------------------------------------------------------------
 * What has changed
 * -------------------------------------------------------------------------- */
static rect_t change;                         /* by the current action, so far */
static rect_t outdated;                       /* on the screen */

static void touch(rect_t r) {
    r = rect_overlap(r, canvas.clip);
    if (rect_is_empty(r)) return;
    change   = rect_is_empty(change) ? r : rect_around(change, r);
    outdated = rect_is_empty(outdated) ? r : rect_around(outdated, r);
}

static void copy_part(uint32_t *to, const uint32_t *from, rect_t r) {
    for (int y = r.y; y < r.y + r.height; y++) {
        int start = y * canvas.width + r.x;
        memcpy(to + start, from + start, (size_t)r.width * sizeof(uint32_t));
    }
}

/* Take back what the current action has done */
static void restore(void) {
    if (rect_is_empty(change)) return;
    copy_part(canvas.pixels, before, change);
    touch(change);
    change = rect(0, 0, 0, 0);
}

/* A rectangle of pixels that is not in the picture at the moment. The first
 * `done` steps can be undone, the others were undone and can come back. */
typedef struct {
    rect_t    area;
    uint32_t *pixels;
} step_t;

static step_t steps[UNDO_MAX];
static int    step_count = 0, done = 0;
static int    kept_pixels = 0;
static int    saved_at = 0;                   /* `done` when saved, or -1 */

static int modified(void) { return done != saved_at; }

static void forget_step(int index) {
    kept_pixels -= steps[index].area.width * steps[index].area.height;
    free(steps[index].pixels);
    for (int i = index; i < step_count - 1; i++) steps[i] = steps[i + 1];
    step_count--;
    if (index < done) done--;
    if (saved_at > index) saved_at--;
    else if (saved_at == index) saved_at = -1;     /* out of reach */
}

static void forget_steps(void) {
    while (step_count) forget_step(step_count - 1);
    saved_at = 0;
}

/* The current action is complete */
static void keep(void) {
    rect_t area = change;
    int    count = area.width * area.height;
    change = rect(0, 0, 0, 0);
    if (rect_is_empty(area)) return;

    if (saved_at > done) saved_at = -1;            /* undone, now out of reach */
    while (step_count > done) forget_step(step_count - 1);
    while (step_count && (step_count == UNDO_MAX || kept_pixels + count > UNDO_PIXELS)) forget_step(0);

    uint32_t *pixels = malloc((size_t)count * sizeof(uint32_t));
    while (!pixels && step_count) {
        forget_step(0);
        pixels = malloc((size_t)count * sizeof(uint32_t));
    }
    if (pixels) {
        for (int y = 0; y < area.height; y++) {
            memcpy(pixels + y * area.width, before + (area.y + y) * canvas.width + area.x,
                   (size_t)area.width * sizeof(uint32_t));
        }
        steps[step_count++] = (step_t){area, pixels};
        done = step_count;
        kept_pixels += count;
    } else {
        saved_at = -1;
        strcpy(message, "Not enough memory to undo this");
    }
    copy_part(before, canvas.pixels, area);
}

/* Undo and redo are the same: swap the pixels with those in the picture */
static void swap_step(const step_t *step) {
    rect_t r = step->area;
    for (int y = 0; y < r.height; y++) {
        uint32_t *here = canvas.pixels + (r.y + y) * canvas.width + r.x;
        uint32_t *kept = step->pixels + y * r.width;
        for (int x = 0; x < r.width; x++) {
            uint32_t pixel = here[x];
            here[x] = kept[x];
            kept[x] = pixel;
        }
    }
    copy_part(before, canvas.pixels, r);
}

/* --------------------------------------------------------------------------
 * Drawing in the picture
 * -------------------------------------------------------------------------- */
static uint32_t root(uint32_t value) {
    uint32_t result = 0;
    for (uint32_t bit = 1u << 15; bit; bit >>= 1) {
        if ((result + bit) * (result + bit) <= value) result += bit;
    }
    return result;
}

/* Half of an oval's width, times 2, in row `y` of `height` */
static int oval_width(int width, int height, int y) {
    int from_middle = 2 * y + 1 - height;
    int shift = height < 2000 ? 4 : 0;             /* more precise, if it fits */
    uint32_t r = root((uint32_t)(height * height - from_middle * from_middle) << (2 * shift));
    return (int)((uint32_t)width * r / ((uint32_t)height << shift));
}

/* From x1 to x2, which are times 2 and seen from the middle of `r` */
static void oval_span(rect_t r, int y, int x1, int x2, uint32_t with) {
    int from = (r.width + x1 + 1) / 2, to = (r.width + x2 + 1) / 2;
    draw_rect(&canvas, rect(r.x + from, r.y + y, to - from, 1), with);
}

static void draw_oval(rect_t r, int thickness, uint32_t with) {
    int inner_width = r.width - 2 * thickness, inner_height = r.height - 2 * thickness;
    for (int y = 0; y < r.height; y++) {
        int outer = oval_width(r.width, r.height, y), in = y - thickness;
        if (inner_width <= 0 || in < 0 || in >= inner_height) {
            oval_span(r, y, -outer, outer, with);
        } else {
            int inner = oval_width(inner_width, inner_height, in);
            /* Reach the row further out, or flat ovals would have gaps */
            int next = 2 * y < r.height ? y - 1 : y + 1;
            int reach = next < 0 || next >= r.height ? 0 : oval_width(r.width, r.height, next);
            if (inner > reach) inner = reach;
            oval_span(r, y, -outer, -inner, with);
            oval_span(r, y, inner, outer, with);
        }
    }
    touch(r);
}

static void draw_box(rect_t r, int thickness, uint32_t with) {
    if (2 * thickness >= r.width || 2 * thickness >= r.height) {
        draw_rect(&canvas, r, with);
    } else {
        int inner = r.height - 2 * thickness;
        draw_rect(&canvas, rect(r.x, r.y, r.width, thickness), with);
        draw_rect(&canvas, rect(r.x, r.y + r.height - thickness, r.width, thickness), with);
        draw_rect(&canvas, rect(r.x, r.y + thickness, thickness, inner), with);
        draw_rect(&canvas, rect(r.x + r.width - thickness, r.y + thickness, thickness, inner), with);
    }
    touch(r);
}

static void draw_dot(int x, int y, int size, uint32_t with) {
    rect_t r = rect(x - size / 2, y - size / 2, size, size);
    if (size < 3) draw_box(r, size, with);
    else draw_oval(r, size, with);
}

static int distance(int a, int b) { return a < b ? b - a : a - b; }

static void draw_stroke(int x1, int y1, int x2, int y2, int size, uint32_t with) {
    int dx = distance(x1, x2), dy = distance(y1, y2);
    int count = dx > dy ? dx : dy;
    if (!count) count = 1;
    for (int i = 0; i <= count; i++) {
        draw_dot(x1 + ((x2 - x1) * i * 2 + (x2 < x1 ? -count : count)) / (2 * count),
                 y1 + ((y2 - y1) * i * 2 + (y2 < y1 ? -count : count)) / (2 * count), size, with);
    }
}

/* Fill the area around (x, y) that has the same colour. `todo` has places
 * where it may go on; each is filled to the left and right at once. */
static void fill(int x, int y, uint32_t with) {
    uint32_t old = canvas.pixels[y * canvas.width + x];
    int      count = 0, room = 1024;
    int     *todo = malloc((size_t)room * sizeof(int));
    if (old == with || !todo) {
        free(todo);
        return;
    }
    todo[count++] = y * canvas.width + x;
    while (count) {
        int at = todo[--count], row = at / canvas.width, start = row * canvas.width;
        if (canvas.pixels[at] != old) continue;
        int from = at, to = at;
        while (from > start && canvas.pixels[from - 1] == old) from--;
        while (to < start + canvas.width - 1 && canvas.pixels[to + 1] == old) to++;
        for (int i = from; i <= to; i++) canvas.pixels[i] = with;
        touch(rect(from - start, row, to - from + 1, 1));

        /* One place for every stretch of the old colour above and below */
        for (int side = -1; side <= 1; side += 2) {
            if (row + side < 0 || row + side >= canvas.height) continue;
            const uint32_t *next = canvas.pixels + side * canvas.width;
            for (int i = from; i <= to; i++) {
                if (next[i] != old || (i > from && next[i - 1] == old)) continue;
                if (count == room) {
                    int *more = malloc((size_t)room * 2 * sizeof(int));
                    if (!more) {
                        free(todo);
                        restore();
                        strcpy(message, "Not enough memory to fill this");
                        return;
                    }
                    memcpy(more, todo, (size_t)count * sizeof(int));
                    free(todo);
                    todo  = more;
                    room *= 2;
                }
                todo[count++] = i + side * canvas.width;
            }
        }
    }
    free(todo);
}

/* --------------------------------------------------------------------------
 * Files, and the questions about them in the bottom line
 * -------------------------------------------------------------------------- */
static enum { DRAWING, NAMING, UNSAVED, EXISTS } mode = DRAWING;
static int  next_action;                      /* what to do after the question */
static int  after_saving = -1;                /* what the user wanted before */
static char typed[PATH_MAX];

static void say(const char *what, const char *why) {
    strcpy(message, "");
    strncat(message, what, 60);
    strcat(message, ": ");
    strncat(message, why, 90);
}

/* Use these pixels as the picture. Returns 0, or -1 if there is no memory. */
static int set_canvas(uint32_t *pixels, int width, int height) {
    size_t    bytes = (size_t)width * (size_t)height * sizeof(uint32_t);
    uint32_t *copy = pixels ? malloc(bytes) : NULL;
    if (!copy) {
        free(pixels);
        return -1;
    }
    memcpy(copy, pixels, bytes);
    free(canvas.pixels);
    free(before);
    canvas = surface(pixels, width, height);
    before = copy;
    change = rect(0, 0, 0, 0);
    forget_steps();
    left = top = 0;
    name[0] = suggestion[0] = '\0';
    return 0;
}

/* An empty picture that fills the window */
static int new_picture(void) {
    int       width = view().width - 2 * MARGIN, height = view().height - 2 * MARGIN;
    uint32_t *pixels = malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (pixels) for (int i = 0; i < width * height; i++) pixels[i] = PAPER;
    return set_canvas(pixels, width, height);
}

/* Pictures are always saved as BMP files */
static void make_bmp_name(char *path) {
    if (has_ending(path, ".bmp")) return;
    if (is_picture(path)) *strrchr(path, '.') = '\0';
    if (strlen(path) + 5 > PATH_MAX) path[PATH_MAX - 5] = '\0';
    strcat(path, ".bmp");
}

static void open_file(const char *path) {
    image_t     image;
    char        wanted[PATH_MAX];
    const char *problem = picture_load(path, &image);
    strcpy(wanted, path);
    if (!problem && (image.width > SIDE_MAX || image.height > SIDE_MAX)) {
        free(image.pixels);
        problem = "This picture is too long.";
    } else if (!problem && set_canvas(image.pixels, image.width, image.height) < 0) {
        problem = "Not enough memory.";
    }
    if (problem) {
        say(wanted, problem);
        return;
    }
    /* Saving under the same name must not make the original worse */
    int smaller = image.full_width != image.width || image.full_height != image.height;
    if (smaller) strcpy(message, "This picture was too large, so it was made smaller.");
    if (!smaller && has_ending(wanted, ".bmp")) {
        strcpy(name, wanted);
        return;
    }
    if (smaller && has_ending(wanted, ".bmp") && strlen(wanted) + 6 < sizeof(wanted)) {
        *strrchr(wanted, '.') = '\0';
        strcat(wanted, "-small.bmp");
    }
    make_bmp_name(wanted);
    strcpy(suggestion, wanted);
}

static void ask_name(int action) {
    mode = NAMING;
    next_action = action;
    strcpy(typed, action == OPEN ? "" : name[0] ? name : suggestion);
}

/* Returns 1 if the picture is on the disk now */
static int save(const char *path) {
    int result = picture_save(path, canvas.pixels, canvas.width, canvas.height);
    if (result < 0) {
        say("Not saved", error_text(result));
        return 0;
    }
    if (path != name) strcpy(name, path);
    saved_at = done;
    strcpy(message, "Saved");
    return 1;
}

static void do_action(int action) {
    if (modified() && (action == NEW || action == OPEN || action == QUIT)) {
        mode = UNSAVED;
        next_action = action;
        return;
    }
    switch (action) {
        case NEW:
            if (new_picture() < 0) strcpy(message, "Not enough memory");
            break;
        case OPEN:    ask_name(OPEN);     break;
        case SAVE:    if (name[0]) save(name); else ask_name(SAVE_AS);  break;
        case SAVE_AS: ask_name(SAVE_AS);  break;
        case UNDO:    if (done) swap_step(&steps[--done]);               break;
        case REDO:    if (done < step_count) swap_step(&steps[done++]);  break;
        case QUIT:    exit(0);
    }
}

static void stop_asking(void) {
    mode = DRAWING;
    after_saving = -1;
}

static void save_as_typed(void) {
    int then = after_saving;
    stop_asking();
    if (save(typed) && then >= 0) do_action(then);
}

static void name_key(int key) {
    int size = (int)strlen(typed);
    if (key == KEY_ESC) {
        stop_asking();
    } else if (key == KEY_BACKSPACE && size) {
        typed[size - 1] = '\0';
    } else if (key == KEY_ENTER && size && next_action == OPEN) {
        stop_asking();
        open_file(typed);
    } else if (key == KEY_ENTER && size) {
        make_bmp_name(typed);
        if (strcmp(typed, name) != 0 && file_size(typed) >= 0) mode = EXISTS;
        else save_as_typed();
    } else if (key >= 32 && key < 127 && size < (int)sizeof(typed) - 1) {
        typed[size]     = (char)key;
        typed[size + 1] = '\0';
    }
}

static void question_key(int key) {
    int yes = key == 'y' || key == 'Y', no = key == 'n' || key == 'N';
    if (mode == EXISTS) {
        if (yes) save_as_typed();
        else mode = NAMING;                   /* another name */
        return;
    }
    int action = next_action;
    mode = DRAWING;
    if (no) {
        saved_at = done;                      /* as if it were */
        do_action(action);
    } else if (yes && !name[0]) {
        after_saving = action;
        ask_name(SAVE_AS);
    } else if (yes && save(name)) {
        do_action(action);
    }
}

/* --------------------------------------------------------------------------
 * Showing it
 * -------------------------------------------------------------------------- */
static void draw_status(void) {
    const surface_t *s = &window.surface;
    rect_t line = rect(0, HEIGHT - STATUS, WIDTH, STATUS);
    char   shown[PATH_MAX + 200] = "", number[12];
    if (mode == NAMING) {
        strcat(shown, next_action == OPEN ? "Open file: " : "Save as: ");
        strcat(shown, typed);
        strcat(shown, "_");
    } else if (mode == UNSAVED) {
        strcat(shown, "Save the changes?  Y: yes   N: no   any other key: go back");
    } else if (mode == EXISTS) {
        strcat(shown, "This file exists. Replace it?  Y: yes   any other key: go back");
    } else {
        strcat(shown, name[0] ? name : "(no name)");
        if (modified()) strcat(shown, " *");
        strcat(shown, "   ");
        itoa(canvas.width, number, 10);
        strcat(shown, number);
        strcat(shown, " x ");
        itoa(canvas.height, number, 10);
        strcat(shown, number);
        strcat(shown, "   ");
        strcat(shown, message);
    }
    draw_rect(s, line, mode == DRAWING ? BAR : QUESTION);
    draw_text(s, 10, line.y + 4, shown, WHITE);
}

static void draw_canvas(rect_t part) {
    surface_t s = window.surface;
    s.clip = rect_overlap(part, view());
    draw_surface(&s, canvas_x(), canvas_y(), &canvas);
}

static void draw_panel(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, rect(0, TOOLBAR, PANEL, HEIGHT - TOOLBAR - STATUS), PANEL_COLOR);
    for (int i = 0; i < TOOLS; i++) draw_button(s, tool_button(i), tools[i].label, i == tool);
    draw_button(s, solid_button(), "Solid", solid);
    for (int i = 0; i < SIZES; i++) {
        rect_t r = size_button(i);
        int    height = 2 + i * 4;
        draw_button(s, r, "", i == size_index);
        draw_rect(s, rect(r.x + 3, r.y + (r.height - height) / 2, r.width - 6, height), WHITE);
    }
    for (int i = 0; i < COLORS; i++) {
        rect_t r = color_button(i);
        if (colors[i] == color) draw_rect(s, rect(r.x - 2, r.y - 2, r.width + 4, r.height + 4), WHITE);
        draw_rect(s, r, colors[i]);
    }
    draw_rect(s, color_shown(), WHITE);
    draw_rect(s, rect(color_shown().x + 1, color_shown().y + 1, color_shown().width - 2,
                      color_shown().height - 2), color);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, view(), DESK);
    draw_canvas(view());
    draw_rect(s, rect(0, 0, WIDTH, TOOLBAR), BAR);
    for (int i = 0; i < BUTTONS; i++) draw_button(s, button(i), labels[i], 0);
    draw_panel();
    draw_status();
    window_show(&window);
    outdated = rect(0, 0, 0, 0);
}

/* While drawing, only this part is new */
static void draw_outdated(void) {
    if (rect_is_empty(outdated)) return;
    rect_t part = rect(outdated.x + canvas_x(), outdated.y + canvas_y(), outdated.width, outdated.height);
    part = rect_overlap(part, view());
    draw_canvas(part);
    if (!rect_is_empty(part)) window_show_part(&window, part);
    outdated = rect(0, 0, 0, 0);
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
static int drawing = 0;                       /* the mouse button is held */
static int start_x, start_y, last_x, last_y;  /* in the picture */

/* The rectangle with both corners, whatever their order */
static rect_t corners(int x1, int y1, int x2, int y2) {
    return rect(x1 < x2 ? x1 : x2, y1 < y2 ? y1 : y2, distance(x1, x2) + 1, distance(y1, y2) + 1);
}

/* Not much further than the picture: that keeps the numbers small */
static int limited(int position, int size) {
    return position < -100 ? -100 : position > size + 100 ? size + 100 : position;
}

static void draw_to(int x, int y) {
    int size = sizes[size_index];
    x = limited(x, canvas.width);
    y = limited(y, canvas.height);
    if (tool == PENCIL || tool == ERASER) {
        draw_stroke(last_x, last_y, x, y, size, tool == ERASER ? PAPER : color);
    } else {
        restore();
        rect_t r = corners(start_x, start_y, x, y);
        int    thickness = solid ? r.width + r.height : size;
        if (tool == LINE) draw_stroke(start_x, start_y, x, y, size, color);
        if (tool == BOX)  draw_box(r, thickness, color);
        if (tool == OVAL) draw_oval(r, thickness, color);
    }
    last_x = x;
    last_y = y;
}

static void press_canvas(int x, int y) {
    int inside = rect_has(canvas.clip, x, y);
    if (tool == PICK) {
        if (inside) color = canvas.pixels[y * canvas.width + x];
    } else if (tool == FILL) {
        if (inside) fill(x, y, color);
        keep();
    } else {
        drawing = 1;
        start_x = last_x = limited(x, canvas.width);
        start_y = last_y = limited(y, canvas.height);
        draw_to(x, y);
    }
}

static void press(int x, int y) {
    if (rect_has(view(), x, y)) {
        if (mode == DRAWING) press_canvas(x - canvas_x(), y - canvas_y());
        return;
    }
    for (int i = 0; i < BUTTONS; i++) {
        if (!rect_has(button(i), x, y)) continue;
        stop_asking();
        do_action(i);
        return;
    }
    for (int i = 0; i < TOOLS; i++) if (rect_has(tool_button(i), x, y)) tool = i;
    for (int i = 0; i < SIZES; i++) if (rect_has(size_button(i), x, y)) size_index = i;
    for (int i = 0; i < COLORS; i++) if (rect_has(color_button(i), x, y)) color = colors[i];
    if (rect_has(solid_button(), x, y)) solid = !solid;
}

static void press_key(int key, int modifiers) {
    if (modifiers & MOD_CTRL) {
        static const char keys[] = "nos\1zy";      /* in the order of the buttons */
        for (int i = 0; i < BUTTONS; i++) {
            if (keys[i] == key) do_action(i);
        }
        return;
    }
    if (key == KEY_LEFT_ARROW)  scroll(left - SCROLL_STEP, top);
    if (key == KEY_RIGHT_ARROW) scroll(left + SCROLL_STEP, top);
    if (key == KEY_UP_ARROW)    scroll(left, top - SCROLL_STEP);
    if (key == KEY_DOWN_ARROW)  scroll(left, top + SCROLL_STEP);
    if ((key == '+' || key == '=') && size_index < SIZES - 1) size_index++;
    if (key == '-' && size_index > 0) size_index--;
    if (key == 's') solid = !solid;
    for (int i = 0; i < TOOLS; i++) if (key == tools[i].key) tool = i;
}

/* Returns 1 if everything has to be drawn again */
static int handle(const event_t *e) {
    if (drawing) {                            /* nothing else until the button is released */
        if (e->type == EVENT_MOUSE_MOVE || e->type == EVENT_MOUSE_UP) {
            draw_to(e->x - canvas_x(), e->y - canvas_y());
        }
        if (e->type == EVENT_MOUSE_UP) {
            drawing = 0;
            keep();
            return 1;
        }
        if (e->type != EVENT_RESIZE && e->type != EVENT_CLOSE) return 0;
        drawing = 0;
        keep();
    }
    if (e->type == EVENT_KEY || e->type == EVENT_MOUSE_DOWN) message[0] = '\0';
    switch (e->type) {
        case EVENT_KEY:
            if (mode == DRAWING) press_key(e->key, e->modifiers);
            else if (e->modifiers & MOD_CTRL) break;
            else if (mode == NAMING) name_key(e->key);
            else question_key(e->key);
            return 1;
        case EVENT_MOUSE_DOWN:
            press(e->x, e->y);
            return 1;
        case EVENT_SCROLL:
            scroll(left, top + e->key * SCROLL_STEP);
            return 1;
        case EVENT_RESIZE:
            window_resized(&window, e);
            scroll(left, top);
            return 1;
        case EVENT_CLOSE:
            do_action(QUIT);
            return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    /* File names may contain spaces: put the arguments together again */
    char path[PATH_MAX] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(path) + strlen(argv[i]) + 2 > sizeof(path)) break;
        if (i > 1) strcat(path, " ");
        strcat(path, argv[i]);
    }

    int result = window_open(&window, "Paint", PANEL + 640 + 2 * MARGIN, TOOLBAR + 400 + 2 * MARGIN + STATUS);
    if (result == 0 && new_picture() < 0) result = ERR_NO_MEMORY;
    if (result < 0) {
        printf("paint: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&window, 420, TOOLBAR + 386 + STATUS);
    if (path[0]) open_file(path);

    draw();
    for (;;) {
        event_t event;
        int all = 0;
        if (next_event(&event, -1) < 0) return 0;
        /* Draw only once for everything that has happened meanwhile */
        do {
            all |= handle(&event);
        } while (next_event(&event, 0) > 0);
        if (all) draw(); else draw_outdated();
    }
}
