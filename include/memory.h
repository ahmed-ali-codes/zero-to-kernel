/* ============================================================================
 * include/memory.h — Kernel Heap Memory Manager Interface
 *
 * Purpose : kmalloc/kfree for the kernel. The heap grows as needed until the
 *           RAM is used up.
 * ============================================================================ */

#ifndef MEMORY_H
#define MEMORY_H

#include <stddef.h>
#include <stdint.h>
#include "string.h"

/* --------------------------------------------------------------------------
 * Heap allocator
 * -------------------------------------------------------------------------- */

/* Allocate `size` bytes from the heap. Returns NULL if out of memory. */
void *kmalloc(size_t size);

/* Free a previously allocated block. */
void kfree(void *ptr);

/* Print RAM and heap usage statistics to the terminal */
void memory_print_stats(void);

#endif /* MEMORY_H */
