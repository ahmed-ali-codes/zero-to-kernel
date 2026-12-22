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

typedef struct {
    change_t changes[UNDO_MAX];          /* the last one is the newest */
    int      count;
} change_list_t;

static change_list_t done, undone;

int undo_count(int redo) { return redo ? undone.count : done.count; }

/* Returns what the caller has to free */
static char *forget_oldest(change_list_t *list) {
    char *text = list->changes[0].text;
    list->count--;
    for (int i = 0; i < list->count; i++) list->changes[i] = list->changes[i + 1];
    return text;
}

int undo_push(const char *text, uint32_t length, int kind) {
    if (length == 0 || length > CLIPBOARD_MAX) return ERR_NO_SPACE;
    change_list_t *list = kind == CHANGE_UNDONE ? &undone : &done;
    char *copy = kmalloc(length), *oldest = 0;
    if (!copy) return ERR_NO_MEMORY;
    memcpy(copy, text, length);

    /* Another task could run at any moment */
    uint32_t flags = interrupts_off();
    if (list->count == UNDO_MAX) oldest = forget_oldest(list);
    list->changes[list->count].text   = copy;
    list->changes[list->count].length = length;
    list->count++;
    interrupts_restore(flags);
    kfree(oldest);

    while (kind == CHANGE_NEW) {
        flags  = interrupts_off();
        oldest = undone.count ? forget_oldest(&undone) : 0;
        interrupts_restore(flags);
        if (!oldest) break;
        kfree(oldest);
    }
    return 0;
}

int undo_pop(char *buffer, uint32_t size, int redo) {
    change_list_t *list = redo ? &undone : &done;
    char    *text   = 0;
    int      result = ERR_NOT_FOUND;
    uint32_t flags  = interrupts_off();
    if (list->count > 0) {
        const change_t *last = &list->changes[list->count - 1];
        result = (int)last->length;
        if (last->length <= size) {
            memcpy(buffer, last->text, last->length);
            text = last->text;
            list->count--;
        }
    }
    interrupts_restore(flags);
    kfree(text);
    return result;
}
