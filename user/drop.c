/* drop [-copy] [directory] — move or copy the files that were dragged with the
 * mouse. The desktop starts this when they are dropped there or on an icon. If a
 * name is taken, a small window asks what to do. If copying takes longer, one shows
 * how far it is. */

#include "dropped.h"
#include "window.h"
#include "../include/keys.h"

#define WIDTH   500
#define HEIGHT  124

static const struct {
    const char *label;
    int         key;
} answers[] = {{"Replace", 'y'}, {"Replace all", 'a'}, {"Skip", 'n'}, {"Stop", KEY_ESC}};
#define ANSWERS ((int)(sizeof(answers) / sizeof(answers[0])))

#define SHOW_COPY_MS 500        /* no window for shorter copies */

static transfer_t transfer;
static window_t   progress;
static int        progress_open = 0;
static uint32_t   copy_start;

static rect_t button(int index) {
    int x = 16;
    for (int i = 0; i < index; i++) x += (int)strlen(answers[i].label) * FONT_WIDTH + 34;
    return rect(x, HEIGHT - 42, (int)strlen(answers[index].label) * FONT_WIDTH + 24, 28);
}

/* An empty window with the name of the current file */
static void draw_name(const surface_t *s) {
    char parent[PATH_MAX], text[PATH_MAX];
    strcpy(text, path_split(transfer.path, parent));
    if (strlen(text) > 56) strcpy(text + 54, "..");
    draw_rect(s, s->clip, 0x2A333F);
    draw_text(s, 16, 14, text, 0xFFFFFF);
}

static void close_progress(void) {
    if (progress_open) window_close(&progress);
    progress_open = 0;
}

/* Called for each piece that is copied. Returns 1 to stop. */
static int show_progress(void) {
    static uint32_t last = 0;
    const surface_t *s = &progress.surface;
    rect_t cancel = rect(WIDTH - 88, HEIGHT - 42, 72, 28), bar = rect(16, 46, WIDTH - 32, 16);
    char   text[16];
    event_t e;
    uint32_t now = uptime_ms();
    if (!progress_open) {
        if (now - copy_start < SHOW_COPY_MS) return 0;
        if (window_open(&progress, "Copying", WIDTH, HEIGHT) < 0) return 0;
        progress_open = 1;
    } else if (now - last < 100) {
        return 0;
    }
    last = now;
    while (next_event(&e, 0) > 0) {
        if (e.type == EVENT_CLOSE || (e.type == EVENT_KEY && e.key == KEY_ESC)) return 1;
        if (e.type == EVENT_MOUSE_DOWN && rect_has(cancel, e.x, e.y)) return 1;
    }
    draw_name(s);
    draw_rect(s, bar, 0xF5F6F8);
    bar.width = bar.width * transfer_percent(&transfer) / 100;
    draw_rect(s, bar, 0x2F6FDE);
    itoa(transfer_percent(&transfer), text, 10);
    strcat(text, "%");
    draw_text(s, 16, HEIGHT - 36, text, 0xFFFFFF);
    draw_button(s, cancel, "Cancel", 0);
    window_show(&progress);
    return 0;
}

/* Returns the key for an answer */
static int ask(window_t *window) {
    const surface_t *s = &window->surface;
    draw_name(s);
    draw_text(s, 16, 34, "This name is taken. Replace the old one?", 0xFFFFFF);
    draw_text(s, 16, 54, "It goes to the trash.", 0xAEB8C4);
    for (int i = 0; i < ANSWERS; i++) draw_button(s, button(i), answers[i].label, i == 0);
    window_show(window);

    for (;;) {
        event_t e;
        if (next_event(&e, -1) < 0 || e.type == EVENT_CLOSE) return KEY_ESC;
        for (int i = 0; i < ANSWERS; i++) {
            if (e.type == EVENT_MOUSE_DOWN && rect_has(button(i), e.x, e.y)) return answers[i].key;
            if (e.type == EVENT_KEY && (e.key | 32) == (answers[i].key | 32)) return answers[i].key;
        }
        if (e.type == EVENT_KEY && e.key == KEY_ENTER) return 'y';
    }
}

int main(int argc, char **argv) {
    char directory[PATH_MAX], *paths;
    window_t window;
    int copy = argc > 1 && strcmp(argv[1], "-copy") == 0;
    join_arguments(argc, argv, copy ? 2 : 1, directory);
    if (directory[0] != '/') {
        print("Usage: drop [-copy] [directory]\nMoves or copies the files that were dragged last.\n");
        return 1;
    }
    int result = dropped_paths(&paths);
    if (result >= 0) result = transfer_start(&transfer, paths, directory, copy ? COPY_ASK : MOVE);
    if (result < 0) {
        notice(error_text(result));
        return 1;
    }
    transfer.progress = show_progress;
    copy_start = uptime_ms();
    while (transfer_run(&transfer)) {
        close_progress();
        if (window_open(&window, "Replace?", WIDTH, HEIGHT) < 0) {
            notice("This name is taken.");
            transfer_end(&transfer);
            return 1;
        }
        transfer_answer(&transfer, ask(&window));
        window_close(&window);
        copy_start = uptime_ms();
    }
    if (transfer.result < 0) notice(transfer.message);
    return transfer.result < 0;
}
