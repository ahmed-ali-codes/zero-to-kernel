/* ============================================================================
 * lib/string.c — Memory, String and Number Functions
 *
 * Purpose : What a C library would normally provide. Everything in lib/ is
 *           linked into the kernel and into the programs in user/.
 * ============================================================================ */

#include "../include/string.h"

/* --------------------------------------------------------------------------
 * Memory and strings
 * -------------------------------------------------------------------------- */

void *memset(void *dest, int val, size_t n) {
    void *d = dest;
    __asm__ volatile ("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(val) : "memory");
    return dest;
}

void *memcpy(void *dest, const void *src, size_t n) {
    void  *d = dest;
    size_t words = n / 4, rest = n % 4;
    __asm__ volatile ("cld; rep movsl" : "+D"(d), "+S"(src), "+c"(words) : : "memory");
    __asm__ volatile ("rep movsb" : "+D"(d), "+S"(src), "+c"(rest) : : "memory");
    return dest;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *p = (const uint8_t *)a;
    const uint8_t *q = (const uint8_t *)b;
    while (n--) {
        if (*p != *q) return (int)*p - (int)*q;
        p++; q++;
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t len = 0;
    while (s[len]) len++;
    return len;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    if (n == 0) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}

char *strcpy(char *dest, const char *src) {
    char *d = dest;
    while ((*d++ = *src++));
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i]; i++) dest[i] = src[i];
    for (; i < n; i++) dest[i] = '\0';
    return dest;
}

char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return 0;
}

char *strcat(char *dest, const char *src) {
    char *d = dest;
    while (*d) d++;
    while (*src) *d++ = *src++;
    *d = '\0';
    return dest;
}

char *strncat(char *dest, const char *src, size_t n) {
    char *d = dest;
    while (*d) d++;
    while (n-- && *src) *d++ = *src++;
    *d = '\0';
    return dest;
}

char *strrchr(const char *s, int c) {
    const char *last = 0;
    do {
        if (*s == (char)c) last = s;
    } while (*s++);
    return (char *)last;
}

/* Integer to ASCII string (supports base 10 and 16) */
void itoa(int value, char *buf, int base) {
    char tmp[32];
    int  i = 0;
    int  negative = 0;
    unsigned int uval;

    if (value < 0 && base == 10) {
        negative = 1;
        uval = (unsigned int)(-value);
    } else {
        uval = (unsigned int)value;
    }

    if (uval == 0) {
        buf[0] = '0'; buf[1] = '\0';
        return;
    }

    while (uval > 0) {
        int rem = uval % base;
        tmp[i++] = (rem < 10) ? ('0' + rem) : ('a' + rem - 10);
        uval /= base;
    }
    if (negative) tmp[i++] = '-';

    int j = 0;
    while (i-- > 0) buf[j++] = tmp[i];
    buf[j] = '\0';
}

void utoa(unsigned int value, char *buf, int base) {
    char tmp[32];
    int  i = 0;

    if (value == 0) {
        buf[0] = '0'; buf[1] = '\0';
        return;
    }

    while (value > 0) {
        int rem = value % base;
        tmp[i++] = (rem < 10) ? ('0' + rem) : ('a' + rem - 10);
        value /= base;
    }

    int j = 0;
    while (i-- > 0) buf[j++] = tmp[i];
    buf[j] = '\0';
}

int atoi(const char *str) {
    int res = 0;
    int sign = 1;
    int i = 0;

    if (str[0] == '-') {
        sign = -1;
        i++;
    } else if (str[0] == '+') {
        i++;
    }

    for (; str[i] != '\0'; ++i) {
        if (str[i] >= '0' && str[i] <= '9') {
            res = res * 10 + str[i] - '0';
        } else {
            break;
        }
    }
    return sign * res;
}

/* --------------------------------------------------------------------------
 * PRNG Utilities (LCG Algorithm)
 * -------------------------------------------------------------------------- */

static uint32_t rand_seed = 1;

void srand(uint32_t seed) {
    rand_seed = seed;
}

uint32_t rand(void) {
    /* POSIX.1-2001 standard LCG values */
    rand_seed = rand_seed * 1103515245 + 12345;
    return (uint32_t)((rand_seed / 65536) % 32768);
}
