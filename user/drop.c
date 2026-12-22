/* drop [-copy] [directory] — move or copy the files that were dragged with the
 * mouse. The desktop starts this when they are dropped there or on an icon. If a
 * name is taken, a small window asks what to do. */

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

static transfer_t transfer;

static rect_t button(int index) {
    int x = 16;
    for (int i = 0; i < index; i++) x += (int)strlen(answers[i].label) * FONT_WIDTH + 34;
    return rect(x, HEIGHT - 42, (int)strlen(answers[index].label) * FONT_WIDTH + 24, 28);
}

/* Returns the key for an answer */
static int ask(window_t *window) {
    char parent[PATH_MAX], text[PATH_MAX];
    const surface_t *s = &window->surface;
    strcpy(text, path_split(transfer.path, parent));
    if (strlen(text) > 56) strcpy(text + 54, "..");
    draw_rect(s, s->clip, 0x2A333F);
    draw_text(s, 16, 14, text, 0xFFFFFF);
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
    int copy = argc > 1 && strcmp(argv[1], "-copy") == 0, is_open = 0;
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
    while (transfer_run(&transfer)) {
        if (!is_open && window_open(&window, "Replace?", WIDTH, HEIGHT) < 0) {
            notice("This name is taken.");
            return 1;
        }
        is_open = 1;
        transfer_answer(&transfer, ask(&window));
    }
    if (transfer.result < 0) notice(transfer.message);
    return transfer.result < 0;
}
