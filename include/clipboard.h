/* ============================================================================
 * include/clipboard.h — Text to Copy and Paste
 *
 * Purpose : One piece of text, shared by all terminals and programs.
 * ============================================================================ */

#ifndef CLIPBOARD_H
#define CLIPBOARD_H

#include <stdint.h>

#define CLIPBOARD_MAX  (1024 * 1024)

/* Replace the text. Returns 0 or an error; then the old text is still there. */
int clipboard_set(const char *text, uint32_t length);

const char *clipboard_text(void);
uint32_t    clipboard_length(void);

/* Changes with every new text */
uint32_t    clipboard_version(void);

#endif /* CLIPBOARD_H */
