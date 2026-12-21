/* ============================================================================
 * user/lib.h — Functions for MiniOS programs
 * ============================================================================ */

#ifndef LIB_H
#define LIB_H

#include <stddef.h>
#include <stdint.h>
#include "../include/string.h"

/* System calls (described in include/syscall.h) */
void     exit(int code) __attribute__((noreturn));
int      write(const char *text, size_t length);
int      read_key(void);
void     sleep_ms(uint32_t milliseconds);
uint32_t uptime_ms(void);
int      my_id(void);
int      file_size(const char *path);
int      read_file(const char *path, uint32_t offset, void *buffer, size_t size);
int      write_file(const char *path, const void *data, size_t size);
void    *more_memory(size_t bytes);      /* zeroed; NULL if there is none left */

/* Helpers */
void     print(const char *text);
void     print_number(int number);
int      to_number(const char *text);

#endif /* LIB_H */
