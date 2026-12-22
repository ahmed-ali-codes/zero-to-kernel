/* ============================================================================
 * kernel/undo.c — What Can Be Undone
 * ============================================================================ */

#include "../include/undo.h"
#include "../include/clipboard.h"
#include "../include/idt.h"
#include "../include/memory.h"
#include "../include/syscall.h"

typedef struct {
    char    *text;
    uint32_t length;
} change_t;

static change_t changes[UNDO_MAX];       /* the last one is the newest */
static int      count = 0;

int undo_count(void) { return count; }

int undo_push(const char *text, uint32_t length) {
    if (length == 0 || length > CLIPBOARD_MAX) return ERR_NO_SPACE;
    char *copy = kmalloc(length), *oldest = 0;
    if (!copy) return ERR_NO_MEMORY;
    memcpy(copy, text, length);

    /* Another task could run at any moment */
    uint32_t flags = interrupts_off();
    if (count == UNDO_MAX) {
        oldest = changes[0].text;
        count--;
        for (int i = 0; i < count; i++) changes[i] = changes[i + 1];
    }
    changes[count].text   = copy;
    changes[count].length = length;
    count++;
    interrupts_restore(flags);
    kfree(oldest);
    return 0;
}

int undo_pop(char *buffer, uint32_t size) {
    char    *text   = 0;
    int      result = ERR_NOT_FOUND;
    uint32_t flags  = interrupts_off();
    if (count > 0) {
        const change_t *last = &changes[count - 1];
        result = (int)last->length;
        if (last->length <= size) {
            memcpy(buffer, last->text, last->length);
            text = last->text;
            count--;
        }
    }
    interrupts_restore(flags);
    kfree(text);
    return result;
}
