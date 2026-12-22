/* pictures [file] — shows PNG, JPEG and BMP pictures in a window
 *
 * Without a file, it starts with the first picture in the current directory.
 *
 *     left, right     the picture before or after this one
 *     + and -, wheel  larger, smaller
 *     0, 1            the whole picture, its real size
 *     R               turn it
 *     D               show it behind the windows, on the desktop
 *     P               open it in Paint
 *     mouse           drag the picture to move it */

#include "window.h"
#include "picture.h"

#define WIDTH       window.surface.width
#define HEIGHT      window.surface.height
#define TOOLBAR     36
#define STATUS      26
#define VIEW_HEIGHT (HEIGHT - TOOLBAR - STATUS)

#define BACKGROUND  0x15191F
#define BAR         0x2A333F
#define FAINT       0x9AA6B4

/* The scale is times ONE. Positions in the scaled picture have to fit in 32
 * bits after multiplying with ONE. */
#define ONE         1024
#define LARGEST     (16 * ONE)
#define SCALED_MAX  2000000

static window_t     window;
static file_info_t *files = NULL;                /* the pictures in this directory */
static int          count = 0, current = -1;
static image_t      image;                       /* pixels = NULL: none */
static const char  *problem = "";
static char         message[80] = "";             /* until the next key or click */

static int scale, fits;                          /* fits = follow the window's size */
static int left, top;                            /* of the view, in the scaled picture */
static int dragging = 0, drag_x, drag_y;

enum { PREVIOUS, NEXT, SMALLER, LARGER, FIT, REAL, TURN, DESKTOP, PAINT, BUTTONS };
static const char *const labels[BUTTONS] = {"<", ">", "-", "+", "Fit", "100%", "Turn", "Desktop", "Paint"};

static rect_t button(int index) {
    int x = 8;
    for (int i = 0; i < index; i++) x += (int)strlen(labels[i]) * FONT_WIDTH + 28;
    return rect(x, 6, (int)strlen(labels[index]) * FONT_WIDTH + 20, TOOLBAR - 12);
}

/* --------------------------------------------------------------------------
 * Scale and position
 * -------------------------------------------------------------------------- */
static int smaller_of(int a, int b) { return a < b ? a : b; }

static int fitting_scale(void) {
    int s = smaller_of(WIDTH * ONE / image.width, VIEW_HEIGHT * ONE / image.height);
    return s < 1 ? 1 : s > ONE ? ONE : s;
}

/* A large picture has fewer pixels in memory than in its file */
static int real_scale(void) {
    return ONE * (image.full_width / image.width);
}

static int scaled(int size) {
    int result = size * scale / ONE;
    return result ? result : 1;
}

static int within(int position, int size, int view) {
    if (size <= view) return -(view - size) / 2;           /* in the middle */
    return position < 0 ? 0 : position > size - view ? size - view : position;
}

static void keep_in_view(void) {
    if (!image.pixels) return;
    if (fits) scale = fitting_scale();
    left = within(left, scaled(image.width), WIDTH);
    top  = within(top, scaled(image.height), VIEW_HEIGHT);
}

/* The point of the picture at (x, y) of the view stays where it is */
static void set_scale(int wanted, int x, int y) {
    if (!image.pixels) return;
    int most = SCALED_MAX / (image.width > image.height ? image.width : image.height) * ONE;
    if (most > LARGEST) most = LARGEST;
    int least = smaller_of(fitting_scale(), ONE / 8);
    wanted = wanted > most ? most : wanted < least ? least : wanted;
    int from_x = (left + x) * ONE / scale, from_y = (top + y) * ONE / scale;
    scale = wanted;
    fits  = 0;
    left  = from_x * scale / ONE - x;
    top   = from_y * scale / ONE - y;
    keep_in_view();
}

static void zoom(int steps, int x, int y) {
    int wanted = scale;
    for (; steps > 0; steps--) wanted += wanted / 4 + 1;
    for (; steps < 0; steps++) wanted -= wanted / 5 + (wanted > 1);
    set_scale(wanted, x, y);
}

static void fit(void) {
    fits = 1;
    keep_in_view();
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

/* Which pixels of the picture belong to this one of the scaled picture? */
static void source(int at, int size, int *from, int *to) {
    *from = at * ONE / scale;
    *to   = (at + 1) * ONE / scale;
    if (*from >= size) *from = size - 1;
    if (*to > size) *to = size;
    if (*to <= *from) *to = *from + 1;
}

static void draw_picture(const surface_t *s) {
    static int from[2048], to[2048];             /* wider than any screen here */
    int first = left < 0 ? -left : 0, last = smaller_of(scaled(image.width) - left, WIDTH);
    if (last > 2048) last = 2048;
    for (int x = first; x < last; x++) source(left + x, image.width, &from[x], &to[x]);

    int end = smaller_of(scaled(image.height) - top, VIEW_HEIGHT), drawn = -1;
    for (int y = top < 0 ? -top : 0; y < end; y++) {
        uint32_t *row = s->pixels + (TOOLBAR + y) * WIDTH;
        int y1, y2;
        source(top + y, image.height, &y1, &y2);
        if (scale >= ONE) {
            if (y1 == drawn) {                   /* the same as the row above */
                memcpy(row + first, row - WIDTH + first, (size_t)(last - first) * sizeof(uint32_t));
                continue;
            }
            drawn = y1;
            const uint32_t *pixels = image.pixels + y1 * image.width;
            for (int x = first; x < last; x++) row[x] = pixels[from[x]];
        } else {
            for (int x = first; x < last; x++) row[x] = image_average(&image, from[x], to[x], y1, y2);
        }
    }
}

static void add_number(char *text, int number, const char *after) {
    itoa(number, text + strlen(text), 10);
    strcat(text, after);
}

static void draw_status(const char *text) {
    rect_t line = rect(0, HEIGHT - STATUS, WIDTH, STATUS);
    draw_rect(&window.surface, line, BAR);
    draw_text(&window.surface, 10, line.y + 5, text, 0xFFFFFF);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, BACKGROUND);
    draw_rect(s, rect(0, 0, WIDTH, TOOLBAR), BAR);
    for (int i = 0; i < BUTTONS; i++) draw_button(s, button(i), labels[i], 0);

    if (image.pixels) draw_picture(s);
    else draw_centered(s, rect(0, TOOLBAR, WIDTH, VIEW_HEIGHT), problem, FAINT);

    char text[PATH_MAX + 80] = "";
    if (current >= 0) strcpy(text, files[current].name);
    if (image.pixels) {
        strcat(text, "   ");
        add_number(text, image.full_width, " x ");
        add_number(text, image.full_height, "   ");
        add_number(text, scale * 100 / real_scale(), "%");
    }
    if (count > 1 && current >= 0) {
        strcat(text, "   ");
        add_number(text, current + 1, " of ");
        add_number(text, count, "");
    }
    draw_status(message[0] ? message : text);
    window_show(&window);
}

/* --------------------------------------------------------------------------
 * Files
 * -------------------------------------------------------------------------- */
static void load(void) {
    free(image.pixels);
    image.pixels = NULL;
    dragging = left = top = 0;
    problem = "There is no picture in this directory.";
    if (current < 0) return;

    /* This can take a moment. The last picture stays on the screen. */
    char text[PATH_MAX + 16] = "Loading ";
    strcat(text, files[current].name);
    draw_status(text);
    window_show_part(&window, rect(0, HEIGHT - STATUS, WIDTH, STATUS));

    problem = picture_load(files[current].name, &image);
    fit();
}

/* Find the pictures around `name`. It counts as one whatever it is called. */
static int find_pictures(const char *name) {
    int all = read_directory(".", &files);
    if (all < 0) return all;
    for (int i = 0; i < all; i++) {
        int wanted = strcmp(files[i].name, name) == 0;
        if (files[i].is_dir || (!wanted && !is_picture(files[i].name))) continue;
        if (wanted) current = count;
        files[count++] = files[i];
    }
    if (name[0] && current < 0) return ERR_NOT_FOUND;
    if (!name[0] && count) current = 0;
    return 0;
}

static void go(int step) {
    if (count < 2) return;
    current = (current + step + count) % count;
    load();
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */
static void use_on_desktop(void) {
    int result = wallpaper_use(&image, 1);
    strcpy(message, result < 0 ? "Not kept: " : "This is on the desktop now. Settings can remove it.");
    if (result < 0) strcat(message, error_text(result));
}

static void open_in_paint(void) {
    char command[PATH_MAX + 8] = "paint ";
    strcat(command, files[current].name);
    int result = start_program("/bin/paint", command);
    if (result >= 0) return;
    strcpy(message, "Paint: ");
    strcat(message, error_text(result));
}

static void press_button(int index) {
    int x = WIDTH / 2, y = VIEW_HEIGHT / 2;
    if (index == PREVIOUS) go(-1);
    if (index == NEXT)     go(1);
    if (index == SMALLER)  zoom(-1, x, y);
    if (index == LARGER)   zoom(1, x, y);
    if (index == REAL && image.pixels) set_scale(real_scale(), x, y);
    if (index == FIT)      fit();
    if (index == TURN && image.pixels) {
        if (image_rotate(&image) == 0) fit();
    }
    if (index == DESKTOP && image.pixels) use_on_desktop();
    if (index == PAINT && image.pixels) open_in_paint();
}

static void press_key(int key) {
    if (key == KEY_LEFT_ARROW  || key == KEY_PAGE_UP)   press_button(PREVIOUS);
    if (key == KEY_RIGHT_ARROW || key == KEY_PAGE_DOWN) press_button(NEXT);
    if (key == '+' || key == '=') press_button(LARGER);
    if (key == '-') press_button(SMALLER);
    if (key == '0') press_button(FIT);
    if (key == '1') press_button(REAL);
    if (key == 'r' || key == 'R') press_button(TURN);
    if (key == 'd' || key == 'D') press_button(DESKTOP);
    if (key == 'p' || key == 'P') press_button(PAINT);
}

static void handle(const event_t *e) {
    if (e->type == EVENT_KEY || e->type == EVENT_MOUSE_DOWN) message[0] = '\0';
    switch (e->type) {
        case EVENT_CLOSE:
            exit(0);
        case EVENT_RESIZE:
            window_resized(&window, e);
            keep_in_view();
            break;
        case EVENT_KEY:
            if (!(e->modifiers & MOD_CTRL)) press_key(e->key);
            break;
        case EVENT_SCROLL:
            zoom(-e->key, e->x, e->y - TOOLBAR);
            break;
        case EVENT_MOUSE_DOWN:
            for (int i = 0; i < BUTTONS; i++) {
                if (rect_has(button(i), e->x, e->y)) press_button(i);
            }
            dragging = e->y >= TOOLBAR && e->y < HEIGHT - STATUS;
            drag_x   = left + e->x;
            drag_y   = top + e->y;
            break;
        case EVENT_MOUSE_MOVE:
            if (!dragging) break;
            left = drag_x - e->x;
            top  = drag_y - e->y;
            keep_in_view();
            break;
        case EVENT_MOUSE_UP:
            dragging = 0;
            break;
    }
}

int main(int argc, char **argv) {
    /* File names may contain spaces: put the arguments together again */
    char path[256] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(path) + strlen(argv[i]) + 2 > sizeof(path)) break;
        if (i > 1) strcat(path, " ");
        strcat(path, argv[i]);
    }
    char *name = strrchr(path, '/');
    int   result = 0;
    if (name) {
        *name++ = '\0';
        result  = go_to_directory(path[0] ? path : "/");
    } else {
        name = path;
    }
    if (result >= 0) result = find_pictures(name);
    if (result < 0) {
        printf("pictures: %s.\n", error_text(result));
        return 1;
    }
    result = window_open(&window, "Pictures", 640, 480);
    if (result < 0) {
        printf("pictures: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&window, 540, 200);
    draw();                                      /* loading can take a moment */
    load();

    for (;;) {
        event_t event;
        draw();
        /* Drawing can take a while, so handle everything that has happened first */
        result = next_event(&event, -1);
        while (result > 0) {
            handle(&event);
            result = next_event(&event, 0);
        }
    }
}
