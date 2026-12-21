/* ============================================================================
 * kernel/clipboard.c — Text to Copy and Paste
 * ============================================================================ */

#include "../include/clipboard.h"
#include "../include/memory.h"
#include "../include/syscall.h"

static char    *text    = 0;
static uint32_t length  = 0;
static uint32_t version = 0;

int clipboard_set(const char *new_text, uint32_t new_length) {
    if (new_length > CLIPBOARD_MAX) return ERR_NO_SPACE;
    char *copy = kmalloc(new_length + 1);
    if (!copy) return ERR_NO_MEMORY;
    memcpy(copy, new_text, new_length);
    kfree(text);
    text   = copy;
    length = new_length;
    version++;
    return 0;
}

const char *clipboard_text(void)    { return text; }
uint32_t    clipboard_length(void)  { return length; }
uint32_t    clipboard_version(void) { return version; }
