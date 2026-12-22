/* ============================================================================
 * kernel/drag.c — Files That Are Dragged With the Mouse
 * ============================================================================ */

#include "../include/drag.h"
#include "../include/clipboard.h"
#include "../include/desktop.h"
#include "../include/idt.h"
#include "../include/memory.h"
#include "../include/syscall.h"
#include "../include/task.h"

typedef struct {
    char    *paths;                      /* ends with '\0'; NULL = nothing */
    uint32_t length;
    char     label[DRAG_LABEL_MAX];
    int      task;
} drag_t;

static drag_t wanted, current;

/* Another task could run at any moment, so replace everything at once */
static void replace(drag_t *old, drag_t new) {
    uint32_t flags  = interrupts_off();
    char    *unused = old->paths;
    *old = new;
    interrupts_restore(flags);
    kfree(unused);
}

static int fill(drag_t *d, const char *paths, uint32_t length, const char *label) {
    if (length > CLIPBOARD_MAX) return ERR_NO_SPACE;
    memset(d, 0, sizeof(*d));
    d->paths = kmalloc(length + 1);
    if (!d->paths) return ERR_NO_MEMORY;
    memcpy(d->paths, paths, length);
    d->paths[length] = '\0';
    d->length = length;
    strncpy(d->label, label, DRAG_LABEL_MAX - 1);
    d->task = task_id();
    return 0;
}

int drag_request(const char *paths, uint32_t length, const char *label) {
    drag_t d;
    if (!desktop_is_on()) return ERR_NO_GRAPHICS;
    int result = fill(&d, paths, length, label);
    if (result < 0) return result;
    replace(&wanted, d);
    desktop_drag_requested();
    return 0;
}

int drag_accept(void) {
    uint32_t flags = interrupts_off();
    drag_t   d     = wanted;
    memset(&wanted, 0, sizeof(wanted));
    interrupts_restore(flags);
    if (!d.paths) return 0;
    replace(&current, d);
    return d.task;
}

int drag_set(const char *paths, const char *label) {
    drag_t d;
    int result = fill(&d, paths, strlen(paths), label);
    if (result == 0) replace(&current, d);
    return result;
}

const char *drag_label(void) { return current.label; }
const char *drag_paths(void) { return current.paths ? current.paths : ""; }

int drag_read(char *buffer, uint32_t size) {
    uint32_t flags  = interrupts_off();
    uint32_t length = current.length;
    if (length) memcpy(buffer, current.paths, size < length ? size : length);
    interrupts_restore(flags);
    return (int)length;
}
