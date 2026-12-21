/* ============================================================================
 * include/format.h — Formatted Text (lib/format.c)
 * ============================================================================ */

#ifndef FORMAT_H
#define FORMAT_H

#include <stdarg.h>

/* The core of every printf: passes the finished text to `put`, one character
 * at a time. Supports %s %d %u %x %c %%, a width, "-" (left) and "0" (zeros). */
typedef void (*format_put_t)(char c, void *ctx);
void format_text(format_put_t put, void *ctx, const char *fmt, va_list args);

#endif /* FORMAT_H */
