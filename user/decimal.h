/* ============================================================================
 * user/decimal.h — Decimal Numbers
 *
 * MiniOS has no floating point. These numbers are kept as decimal digits, 12
 * before the point and 16 after it, so 0.1 + 0.2 is exactly 0.3.
 * ============================================================================ */

#ifndef DECIMAL_H
#define DECIMAL_H

#include <stdint.h>

#define DECIMAL_WHOLE   12
#define DECIMAL_PLACES  16
#define DECIMAL_DIGITS  (DECIMAL_WHOLE + DECIMAL_PLACES)
#define DECIMAL_SHOWN   12                    /* digits in decimal_text() */
#define DECIMAL_TEXT    (DECIMAL_SHOWN + 4)   /* size of its buffer */

typedef struct {
    int     negative;
    uint8_t digit[DECIMAL_DIGITS];            /* the smallest one first */
} decimal_t;

/* These return 0, or one of these errors and leave *out alone. `out` may be
 * one of the inputs. */
#define DECIMAL_TOO_LARGE  (-1)
#define DECIMAL_BY_ZERO    (-2)
#define DECIMAL_NO_NUMBER  (-3)

int decimal_add(const decimal_t *a, const decimal_t *b, decimal_t *out);
int decimal_subtract(const decimal_t *a, const decimal_t *b, decimal_t *out);
int decimal_multiply(const decimal_t *a, const decimal_t *b, decimal_t *out);
int decimal_divide(const decimal_t *a, const decimal_t *b, decimal_t *out);

/* From text such as "-12.5"; spaces around it are fine */
int  decimal_read(const char *text, decimal_t *out);

/* To text, rounded to DECIMAL_SHOWN digits */
void decimal_text(const decimal_t *number, char *text);

#endif /* DECIMAL_H */
