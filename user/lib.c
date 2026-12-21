/* user/lib.c — Functions for MiniOS programs, linked into each of them */

#include "lib.h"
#include "../include/syscall.h"

static int call(int number, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    int result;
    __asm__ volatile ("int $0x80" : "=a"(result)
                      : "a"(number), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return result;
}

void exit(int code) {
    call(SYS_EXIT, (uint32_t)code, 0, 0, 0);
    for (;;) { }
}

int      write(const char *text, size_t n) { return call(SYS_WRITE, (uint32_t)text, n, 0, 0); }
int      read_key(void)                    { return call(SYS_READ_KEY, 0, 0, 0, 0); }
void     sleep_ms(uint32_t ms)             { call(SYS_SLEEP, ms, 0, 0, 0); }
uint32_t uptime_ms(void)                   { return (uint32_t)call(SYS_UPTIME, 0, 0, 0, 0); }
int      my_id(void)                       { return call(SYS_ID, 0, 0, 0, 0); }
int      file_size(const char *path)       { return call(SYS_FILE_SIZE, (uint32_t)path, 0, 0, 0); }
void    *more_memory(size_t bytes)         { return (void *)call(SYS_GROW, bytes, 0, 0, 0); }

int read_file(const char *path, uint32_t offset, void *buffer, size_t size) {
    return call(SYS_READ_FILE, (uint32_t)path, offset, (uint32_t)buffer, size);
}

int write_file(const char *path, const void *data, size_t size) {
    return call(SYS_WRITE_FILE, (uint32_t)path, (uint32_t)data, size, 0);
}

void print(const char *text) { write(text, strlen(text)); }

void print_number(int number) {
    char     digits[12];
    int      at = sizeof(digits);
    uint32_t left = number < 0 ? 0u - (uint32_t)number : (uint32_t)number;
    do {
        digits[--at] = (char)('0' + left % 10);
        left /= 10;
    } while (left);
    if (number < 0) digits[--at] = '-';
    write(digits + at, sizeof(digits) - (size_t)at);
}

int to_number(const char *text) {
    int number = 0;
    while (*text >= '0' && *text <= '9' && number < 100000000) {
        number = number * 10 + (*text++ - '0');
    }
    return number;
}

size_t strlen(const char *text) {
    size_t n = 0;
    while (text[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

void *memcpy(void *to, const void *from, size_t size) {
    void *d = to;
    __asm__ volatile ("rep movsb" : "+D"(d), "+S"(from), "+c"(size) : : "memory");
    return to;
}

void *memset(void *to, int value, size_t size) {
    void *d = to;
    __asm__ volatile ("rep stosb" : "+D"(d), "+c"(size) : "a"(value) : "memory");
    return to;
}
