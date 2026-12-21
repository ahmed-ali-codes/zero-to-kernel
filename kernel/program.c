/* ============================================================================
 * kernel/program.c — Program Loader
 *
 * Purpose : Reads an ELF executable from disk, copies its parts to the
 *           addresses it asks for in a new address space, and starts it.
 *           The file is not trusted: every field is checked before use.
 * ============================================================================ */

#include "../include/program.h"
#include "../include/filesystem.h"
#include "../include/memory.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/screen.h"
#include "../include/task.h"

typedef struct __attribute__((packed)) {
    uint8_t  magic[4];        /* 0x7F "ELF" */
    uint8_t  bits;            /* 1 = 32-bit */
    uint8_t  byte_order;      /* 1 = little-endian */
    uint8_t  ident[10];
    uint16_t type;            /* 2 = executable */
    uint16_t machine;         /* 3 = x86 */
    uint32_t version;
    uint32_t entry;
    uint32_t segments_offset;
    uint32_t sections_offset;
    uint32_t flags;
    uint16_t header_size;
    uint16_t segment_entry_size;
    uint16_t segment_count;
} elf_header_t;

typedef struct __attribute__((packed)) {
    uint32_t type;            /* 1 = load this segment */
    uint32_t offset;          /* in the file */
    uint32_t address;         /* in memory */
    uint32_t physical;
    uint32_t file_size;
    uint32_t memory_size;     /* the part beyond file_size is zero */
    uint32_t flags;
    uint32_t align;
} elf_segment_t;

#define SEGMENT_LOAD       1
#define SEGMENT_WRITABLE   2

#define USER_STACK_SIZE    (64 * 1024)
#define PROGRAM_LIMIT      (USER_END - 0x1000000u)  /* leave room for heap, stack */
#define ARGS_MAX           16
#define LINE_MAX           256

/* Load all segments. Returns NULL on success or the reason for failure. */
static const char *load_segments(uint32_t *space, const uint8_t *file, uint32_t size,
                                 uint32_t *entry, uint32_t *end) {
    const elf_header_t *h = (const elf_header_t *)file;
    if (size < sizeof(*h) || memcmp(h->magic, "\x7F" "ELF", 4) != 0) return "not a program";
    if (h->bits != 1 || h->byte_order != 1 || h->type != 2 || h->machine != 3 ||
        h->segment_entry_size != sizeof(elf_segment_t)) return "built for another system";
    if (h->segments_offset > size ||
        h->segment_count > (size - h->segments_offset) / sizeof(elf_segment_t)) return "damaged file";

    const elf_segment_t *s = (const elf_segment_t *)(file + h->segments_offset);
    *entry = h->entry;
    *end   = USER_START;
    for (int i = 0; i < h->segment_count; i++, s++) {
        if (s->type != SEGMENT_LOAD || s->memory_size == 0) continue;
        if (s->file_size > s->memory_size || s->offset > size ||
            s->file_size > size - s->offset) return "damaged file";
        if (s->address < USER_START || s->address >= PROGRAM_LIMIT ||
            s->memory_size > PROGRAM_LIMIT - s->address) return "wrong load address";

        uint32_t segment_end = s->address + s->memory_size;
        for (uint32_t page = s->address & ~(PAGE_SIZE - 1); page < segment_end; page += PAGE_SIZE) {
            if (paging_map(space, page, s->flags & SEGMENT_WRITABLE) < 0) return "out of memory";
        }
        paging_copy_to(space, s->address, file + s->offset, s->file_size);
        if (segment_end > *end) *end = segment_end;
    }
    *end = (*end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    return 0;
}

/* Create the stack, with the arguments at the top:
 *   argc | pointer to argv | ... | argv[0], argv[1], ..., NULL | strings
 * Returns 0 on success, -1 if there is no memory left. */
static int build_stack(uint32_t *space, const char *line, uint32_t *stack) {
    char     text[LINE_MAX];
    uint32_t argv[ARGS_MAX + 1];
    uint32_t argc = 0;

    for (uint32_t page = USER_END - USER_STACK_SIZE; page < USER_END; page += PAGE_SIZE) {
        if (paging_map(space, page, 1) < 0) return -1;
    }

    strncpy(text, line, LINE_MAX - 1);
    text[LINE_MAX - 1] = '\0';
    uint32_t strings = USER_END - LINE_MAX;
    for (char *p = text; *p && argc < ARGS_MAX; ) {
        while (*p == ' ') *p++ = '\0';
        if (!*p) break;
        argv[argc++] = strings + (uint32_t)(p - text);
        while (*p && *p != ' ') p++;
    }
    for (int i = 0; i < LINE_MAX; i++) {
        if (text[i] == ' ') text[i] = '\0';
    }
    argv[argc] = 0;
    paging_copy_to(space, strings, text, LINE_MAX);

    uint32_t argv_at = strings - sizeof(argv);
    paging_copy_to(space, argv_at, argv, sizeof(argv));

    uint32_t start[2] = {argc, argv_at};
    *stack = (argv_at - sizeof(start)) & ~15u;     /* the compiler expects this */
    paging_copy_to(space, *stack, start, sizeof(start));
    return 0;
}

int program_start(const char *path, const char *line, const char *cwd) {
    int size, id = -1;
    uint32_t entry, end, stack;
    const char *problem = "could not read the file";

    char *file = fs_load(path, &size);
    if (file) {
        uint32_t *space = paging_create();
        problem = "out of memory";
        if (space) {
            problem = load_segments(space, (const uint8_t *)file, (uint32_t)size, &entry, &end);
            if (!problem && build_stack(space, line, &stack) < 0) problem = "out of memory";
            if (!problem) {
                id = task_create(strrchr(path, '/') + 1, cwd, space, entry, stack, end);
                if (id < 0) problem = "too many programs are running";
            }
            if (id < 0) paging_destroy(space);
        }
        kfree(file);
    }
    if (id < 0) terminal_printf("Error: cannot run '%s': %s.\n", path, problem);
    return id;
}
