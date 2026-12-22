/* user/decimal.c — decimal numbers, calculated digit by digit as on paper */

#include "decimal.h"
#include "../include/string.h"

#define DIGITS  DECIMAL_DIGITS
#define PLACES  DECIMAL_PLACES

static int is_zero(const uint8_t *digit, int count) {
    for (int i = 0; i < count; i++) {
        if (digit[i]) return 0;
    }
    return 1;
}

/* Is a larger (1), smaller (-1) or the same (0)? Without the signs. */
static int compare(const uint8_t *a, const uint8_t *b, int count) {
    for (int i = count - 1; i >= 0; i--) {
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    }
    return 0;
}

/* a -= b, for a >= b */
static void take_away(uint8_t *a, const uint8_t *b, int count) {
    int borrow = 0;
    for (int i = 0; i < count; i++) {
        int digit = a[i] - b[i] - borrow;
        borrow = digit < 0;
        a[i]   = (uint8_t)(borrow ? digit + 10 : digit);
    }
}

/* Add 1 to the digits from `at` on. Returns what is left over at the end. */
static int count_up(uint8_t *digit, int at, int count) {
    for (; at < count; at++) {
        if (digit[at] < 9) {
            digit[at]++;
            return 0;
        }
        digit[at] = 0;
    }
    return 1;
}

static int finish(decimal_t *result, decimal_t *out) {
    if (is_zero(result->digit, DIGITS)) result->negative = 0;
    *out = *result;
    return 0;
}

int decimal_add(const decimal_t *a, const decimal_t *b, decimal_t *out) {
    decimal_t result;
    if (a->negative != b->negative) {
        int larger = compare(a->digit, b->digit, DIGITS) >= 0;
        result = larger ? *a : *b;
        take_away(result.digit, larger ? b->digit : a->digit, DIGITS);
        return finish(&result, out);
    }
    int carry = 0;
    result.negative = a->negative;
    for (int i = 0; i < DIGITS; i++) {
        int sum = a->digit[i] + b->digit[i] + carry;
        carry = sum / 10;
        result.digit[i] = (uint8_t)(sum % 10);
    }
    return carry ? DECIMAL_TOO_LARGE : finish(&result, out);
}

int decimal_subtract(const decimal_t *a, const decimal_t *b, decimal_t *out) {
    decimal_t minus = *b;
    minus.negative = !b->negative;
    return decimal_add(a, &minus, out);
}

int decimal_multiply(const decimal_t *a, const decimal_t *b, decimal_t *out) {
    decimal_t result;
    uint8_t   product[2 * DIGITS] = {0};      /* with twice as many places */
    for (int i = 0; i < DIGITS; i++) {
        int carry = 0;
        for (int k = 0; k < DIGITS; k++) {
            int sum = product[i + k] + a->digit[i] * b->digit[k] + carry;
            product[i + k] = (uint8_t)(sum % 10);
            carry = sum / 10;
        }
        product[i + DIGITS] = (uint8_t)carry;
    }
    if (product[PLACES - 1] >= 5) count_up(product, PLACES, 2 * DIGITS);
    if (!is_zero(product + PLACES + DIGITS, DIGITS - PLACES)) return DECIMAL_TOO_LARGE;
    memcpy(result.digit, product + PLACES, DIGITS);
    result.negative = a->negative != b->negative;
    return finish(&result, out);
}

int decimal_divide(const decimal_t *a, const decimal_t *b, decimal_t *out) {
    decimal_t result;
    uint8_t   rest[DIGITS + 1] = {0}, divisor[DIGITS + 1] = {0};
    if (is_zero(b->digit, DIGITS)) return DECIMAL_BY_ZERO;
    memcpy(divisor, b->digit, DIGITS);

    /* Take down one digit of a after the other, then PLACES zeros, and one
     * more to know how to round */
    for (int i = DIGITS - 1; i >= -PLACES - 1; i--) {
        int times = 0;
        for (int k = DIGITS; k > 0; k--) rest[k] = rest[k - 1];
        rest[0] = i >= 0 ? a->digit[i] : 0;
        while (compare(rest, divisor, DIGITS + 1) >= 0) {
            take_away(rest, divisor, DIGITS + 1);
            times++;
        }
        int at = i + PLACES;
        if (at >= DIGITS && times) return DECIMAL_TOO_LARGE;
        if (at >= 0 && at < DIGITS) result.digit[at] = (uint8_t)times;
        if (at < 0 && times >= 5 && count_up(result.digit, 0, DIGITS)) return DECIMAL_TOO_LARGE;
    }
    result.negative = a->negative != b->negative;
    return finish(&result, out);
}

int decimal_read(const char *text, decimal_t *out) {
    decimal_t result;
    int whole = 0, found = 0;
    memset(&result, 0, sizeof(result));
    while (*text == ' ' || *text == '\n') text++;
    if (*text == '-') {
        result.negative = 1;
        text++;
    }
    while (*text == '0') {
        found = 1;
        text++;
    }
    while (text[whole] >= '0' && text[whole] <= '9') whole++;
    if (whole > DECIMAL_WHOLE) return DECIMAL_TOO_LARGE;
    for (int i = 0; i < whole; i++) result.digit[PLACES + whole - 1 - i] = (uint8_t)(text[i] - '0');
    text += whole;
    if (*text == '.') {
        text++;
        for (int at = PLACES - 1; *text >= '0' && *text <= '9'; at--, text++) {
            found = 1;
            if (at >= 0) result.digit[at] = (uint8_t)(*text - '0');
        }
    }
    while (*text == ' ' || *text == '\n') text++;
    if (*text || !(whole || found)) return DECIMAL_NO_NUMBER;
    return finish(&result, out);
}

void decimal_text(const decimal_t *number, char *text) {
    uint8_t digit[DIGITS + 1];
    int top = DIGITS - 1;
    memcpy(digit, number->digit, DIGITS);
    digit[DIGITS] = 0;
    while (top > PLACES && !digit[top]) top--;

    int last = top - DECIMAL_SHOWN + 1;               /* the last digit to show */
    if (last > 0 && digit[last - 1] >= 5) count_up(digit, last, DIGITS + 1);
    if (digit[top + 1]) top++;                        /* 9.99... became 10 */
    while (last < PLACES && !digit[last]) last++;     /* no zeros at the end */

    if (number->negative && !is_zero(digit + last, top - last + 1)) *text++ = '-';
    for (int i = top; i >= last; i--) {
        if (i == PLACES - 1) *text++ = '.';
        *text++ = (char)('0' + digit[i]);
    }
    *text = '\0';
}
