/* ============================================================================
 * include/string.h — Memory, String and Number Functions (lib/string.c)
 * ============================================================================ */

#ifndef STRING_H
#define STRING_H

#include <stddef.h>
#include <stdint.h>

/* --------------------------------------------------------------------------
 * Pseudo-random numbers
 * -------------------------------------------------------------------------- */
void srand(uint32_t seed);
uint32_t rand(void);

/* --------------------------------------------------------------------------
 * Memory and strings
 * -------------------------------------------------------------------------- */
void  *memset(void *dest, int val, size_t n);
void  *memcpy(void *dest, const void *src, size_t n);
int    memcmp(const void *a, const void *b, size_t n);

size_t strlen(const char *s);
int    strcmp(const char *s1, const char *s2);
int    strncmp(const char *s1, const char *s2, size_t n);
int    atoi(const char *str);
char  *strcpy(char *dest, const char *src);
char  *strncpy(char *dest, const char *src, size_t n);
char  *strcat(char *dest, const char *src);
char  *strncat(char *dest, const char *src, size_t n);
char  *strrchr(const char *s, int c);
char  *strchr(const char *s, int c);

/* Simple integer-to-string helpers */
void  itoa(int value, char *buf, int base);
void  utoa(unsigned int value, char *buf, int base);

#endif /* STRING_H */
