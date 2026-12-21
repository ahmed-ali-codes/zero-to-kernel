/* ============================================================================
 * lib/format.c — Formatted Text
 * ============================================================================ */

#include "../include/format.h"
#include "../include/string.h"

static void repeat(format_put_t put, void *ctx, char c, int count) {
    while (count-- > 0) put(c, ctx);
}

void format_text(format_put_t put, void *ctx, const char *fmt, va_list args) {
    char digits[32];

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(*fmt, ctx);
            continue;
        }
        fmt++;

        int left = 0, zeros = 0, width = 0;
        if (*fmt == '-') { left = 1; fmt++; }
        if (*fmt == '0') { zeros = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');

        const char *text = digits;
        switch (*fmt) {
            case 's':
                text  = va_arg(args, const char *);
                zeros = 0;
                if (!text) text = "(null)";
                break;
            case 'd': {
                int value = va_arg(args, int);
                itoa(value, digits, 10);
                if (value < 0) zeros = 0;
                break;
            }
            case 'u':
                utoa(va_arg(args, unsigned int), digits, 10);
                break;
            case 'x':
                utoa(va_arg(args, unsigned int), digits, 16);
                break;
            case 'c':
                put((char)va_arg(args, int), ctx);
                continue;
            case '%':
                put('%', ctx);
                continue;
            case '\0':
                put('%', ctx);
                return;
            default:
                put('%', ctx);
                put(*fmt, ctx);
                continue;
        }
        int padding = width - (int)strlen(text);
        if (!left) repeat(put, ctx, zeros ? '0' : ' ', padding);
        while (*text) put(*text++, ctx);
        if (left) repeat(put, ctx, ' ', padding);
    }
}
