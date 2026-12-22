/* info [path] | info -dragged — show the properties of files in a small window
 *
 * The desktop starts this for its icons. It hands over the paths like files that
 * are dragged. A path has to start with '/'. */

#include "dropped.h"
#include "properties.h"
#include "../include/keys.h"

#define SHOW_COUNTING_MS 300        /* no window before that */

static window_t     window;
static int          window_is_open = 0;
static properties_t properties;

static int show(void) {
    int result = window_is_open ? 0 : window_open(&window, "Properties", PROPERTIES_WIDTH,
                                                  properties_height(&properties));
    if (result < 0) return result;
    window_is_open = 1;
    properties_text(&window.surface, 0, 0, &properties);
    window_show(&window);
    return 0;
}

static int counting(void) {
    static uint32_t last = 0;
    uint32_t now = uptime_ms();
    event_t  e;
    if (!last) last = now;
    if (now - last < SHOW_COUNTING_MS) return 0;
    last = now;
    while (window_is_open && next_event(&e, 0) > 0) {
        if (e.type == EVENT_CLOSE || (e.type == EVENT_KEY && e.key == KEY_ESC)) exit(0);
    }
    show();
    return 0;
}

int main(int argc, char **argv) {
    char  path[PATH_MAX], *paths, *rest;
    int   items = 0;
    join_arguments(argc, argv, 1, path);
    if (strcmp(path, "-dragged") == 0) {
        int result = dropped_paths(&paths);
        if (result < 0) {
            notice(error_text(result));
            return 1;
        }
    } else if (path[0] == '/') {
        paths = path;
    } else {
        print("Usage: info [path]\nShows the properties of a file or directory. "
              "The path starts with '/'.\n");
        return 1;
    }

    if (paths[0]) items = 1;
    for (const char *p = paths; *p; p++) items += *p == PATH_SEPARATOR;
    if (!items) return 1;
    properties_start(&properties, items);
    char next[PATH_MAX];
    for (rest = paths; next_path(&rest, next); ) properties_add(&properties, next, counting);
    properties.counting = 0;
    if (items == 1 && properties.result == ERR_NOT_FOUND && !properties.is_dir) {
        notice(error_text(properties.result));
        return 1;
    }
    int result = show();
    if (result < 0) {
        notice(error_text(result));
        return 1;
    }
    for (;;) {
        event_t e;
        if (next_event(&e, -1) < 0) return 0;
        if (e.type == EVENT_CLOSE || e.type == EVENT_KEY || e.type == EVENT_MOUSE_DOWN) return 0;
    }
}
